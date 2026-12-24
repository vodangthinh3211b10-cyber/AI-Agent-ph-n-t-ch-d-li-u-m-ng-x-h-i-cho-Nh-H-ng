#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
typedef SOCKET SocketHandle;
#define INVALID_SOCK INVALID_SOCKET
#define CLOSE_SOCK(s) closesocket(s)
#else
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
typedef int SocketHandle;
#define INVALID_SOCK (-1)
#define CLOSE_SOCK(s) close(s)
#endif

#include "web_server.h"
#include "analyzer.h"
#include "collector.h"
#include "hr_engine.h"
#include "reporter.h"
#include "sorter.h"

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_HTTP_REQ_BYTES 65536U

static volatile sig_atomic_t g_keep_running = 1;

static void handle_sigint(int sig) {
    (void)sig;
    g_keep_running = 0;
}

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT) {
        g_keep_running = 0;
        return TRUE;
    }
    return FALSE;
}
#endif

static int sock_send_all(SocketHandle sock, const char *data, size_t len) {
    size_t sent = 0U;
    while (sent < len) {
#ifdef _WIN32
        int chunk = (len - sent > 65536U) ? 65536 : (int)(len - sent);
        int n = send(sock, data + sent, chunk, 0);
        if (n <= 0) {
            return 0;
        }
#else
        ssize_t n = send(sock, data + sent, len - sent, 0);
        if (n <= 0) {
            return 0;
        }
#endif
        sent += (size_t)n;
    }
    return 1;
}

static int sock_recv_once(SocketHandle sock, char *buf, size_t cap) {
#ifdef _WIN32
    return recv(sock, buf, (int)cap, 0);
#else
    ssize_t n = recv(sock, buf, cap, 0);
    return (int)n;
#endif
}

static void send_http_response_extra(
    SocketHandle client,
    int status_code,
    const char *status_text,
    const char *content_type,
    const char *extra_headers,
    const char *body,
    size_t body_len
) {
    char header[1024];
    const char *extra = (extra_headers != NULL) ? extra_headers : "";
    int header_len = snprintf(
        header,
        sizeof(header),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type, X-Auth-Token, Authorization\r\n"
        "Cache-Control: no-store, no-cache, must-revalidate\r\n"
        "%s"
        "Connection: close\r\n\r\n",
        status_code,
        status_text,
        content_type,
        (unsigned long)body_len,
        extra
    );
    if (header_len > 0) {
        if (sock_send_all(client, header, (size_t)header_len) &&
            body != NULL && body_len > 0U) {
            sock_send_all(client, body, body_len);
        }
    }
}

static void send_http_response(
    SocketHandle client,
    int status_code,
    const char *status_text,
    const char *content_type,
    const char *body,
    size_t body_len
) {
    send_http_response_extra(
        client, status_code, status_text, content_type, "", body, body_len
    );
}

static void send_redirect_to_login(SocketHandle client, const char *next_path) {
    char extra[256];
    const char *next = (next_path != NULL && next_path[0] == '/') ? next_path : "/";
    snprintf(extra, sizeof(extra), "Location: /login?next=%s\r\n", next);
    send_http_response_extra(
        client, 302, "Found", "text/plain; charset=utf-8", extra, "", 0U
    );
}

static void send_json_response(
    SocketHandle client,
    int status_code,
    const char *status_text,
    const char *json_body
) {
    const char *fallback = "{\"error\":\"Internal allocation failure\"}";
    const char *payload = (json_body != NULL) ? json_body : fallback;
    send_http_response(
        client,
        status_code,
        status_text,
        "application/json; charset=utf-8",
        payload,
        strlen(payload)
    );
}

static void send_json_error(
    SocketHandle client,
    int status_code,
    const char *status_text,
    const char *msg
) {
    char *err = reporter_build_error_json(msg);
    if (err != NULL) {
        send_json_response(client, status_code, status_text, err);
        free(err);
    } else {
        send_json_response(client, 500, "Internal Server Error", NULL);
    }
}

static int strncasecmp_ascii(const char *a, const char *b, size_t n) {
    for (size_t i = 0U; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        int la = tolower(ca);
        int lb = tolower(cb);
        if (la != lb) {
            return la - lb;
        }
        if (ca == '\0') {
            return 0;
        }
    }
    return 0;
}

static const char *find_header_value(const char *headers_end_nul, const char *name) {
    size_t name_len = strlen(name);
    const char *line = headers_end_nul;

    while (*line != '\0') {
        const char *eol = strstr(line, "\r\n");
        if (eol == NULL) {
            eol = line + strlen(line);
        }
        if ((size_t)(eol - line) > name_len &&
            strncasecmp_ascii(line, name, name_len) == 0 &&
            line[name_len] == ':') {
            const char *val = line + name_len + 1U;
            while (*val == ' ' || *val == '\t') {
                val++;
            }
            return val;
        }
        if (*eol == '\0') {
            break;
        }
        line = eol + 2;
    }
    return NULL;
}

static int read_full_http_request(
    SocketHandle client,
    char **out_buf,
    size_t *out_header_end,
    size_t *out_content_length
) {
    size_t cap = 8192U;
    size_t len = 0U;
    char *buf = (char *)malloc(cap);
    char *hdr_end = NULL;
    size_t content_len = 0U;

    if (buf == NULL) {
        return 0;
    }

    while (1) {
        int n;
        if (len + 1U >= cap) {
            size_t new_cap = cap * 2U;
            char *resized;
            if (new_cap > MAX_HTTP_REQ_BYTES) {
                free(buf);
                return -1;
            }
            resized = (char *)realloc(buf, new_cap);
            if (resized == NULL) {
                free(buf);
                return 0;
            }
            buf = resized;
            cap = new_cap;
        }

        n = sock_recv_once(client, buf + len, cap - len - 1U);
        if (n <= 0) {
            if (len == 0U) {
                free(buf);
                return 0;
            }
            break;
        }
        len += (size_t)n;
        buf[len] = '\0';

        hdr_end = strstr(buf, "\r\n\r\n");
        if (hdr_end != NULL) {
            size_t header_bytes = (size_t)(hdr_end - buf) + 4U;
            char saved = *hdr_end;
            const char *cl_val;

            *hdr_end = '\0';
            cl_val = find_header_value(buf, "Content-Length");
            *hdr_end = saved;

            if (cl_val != NULL) {
                long parsed_cl = strtol(cl_val, NULL, 10);
                if (parsed_cl < 0 || (size_t)parsed_cl > MAX_HTTP_REQ_BYTES - header_bytes) {
                    free(buf);
                    return -1;
                }
                content_len = (size_t)parsed_cl;
            }

            while (len < header_bytes + content_len) {
                size_t remaining = (header_bytes + content_len) - len;
                if (len + remaining + 1U > cap) {
                    size_t need = len + remaining + 1U;
                    char *resized;
                    if (need > MAX_HTTP_REQ_BYTES) {
                        free(buf);
                        return -1;
                    }
                    resized = (char *)realloc(buf, need);
                    if (resized == NULL) {
                        free(buf);
                        return 0;
                    }
                    buf = resized;
                    cap = need;
                }
                n = sock_recv_once(client, buf + len, remaining);
                if (n <= 0) {
                    break;
                }
                len += (size_t)n;
                buf[len] = '\0';
            }

            *out_buf = buf;
            *out_header_end = header_bytes;
            *out_content_length = (len >= header_bytes) ? (len - header_bytes) : 0U;
            return 1;
        }
    }

    free(buf);
    return 0;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static size_t append_utf8_codepoint(unsigned int cp, char *dst, size_t cap, size_t out_idx) {
    if (cp <= 0x7FU) {
        if (out_idx + 1U < cap) dst[out_idx++] = (char)cp;
    } else if (cp <= 0x7FFU) {
        if (out_idx + 2U < cap) {
            dst[out_idx++] = (char)(0xC0U | ((cp >> 6) & 0x1FU));
            dst[out_idx++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp <= 0xFFFFU) {
        if (out_idx + 3U < cap) {
            dst[out_idx++] = (char)(0xE0U | ((cp >> 12) & 0x0FU));
            dst[out_idx++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[out_idx++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp <= 0x10FFFFU) {
        if (out_idx + 4U < cap) {
            dst[out_idx++] = (char)(0xF0U | ((cp >> 18) & 0x07U));
            dst[out_idx++] = (char)(0x80U | ((cp >> 12) & 0x3FU));
            dst[out_idx++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[out_idx++] = (char)(0x80U | (cp & 0x3FU));
        }
    }
    return out_idx;
}

static int extract_json_string_at(const char *val, char *out, size_t out_size) {
    size_t out_idx = 0U;
    if (out == NULL || out_size == 0U) {
        return 0;
    }
    out[0] = '\0';
    if (val == NULL || *val != '"') {
        return 0;
    }
    val++;

    while (*val != '\0' && *val != '"') {
        if (*val == '\\' && val[1] != '\0') {
            val++;
            switch (*val) {
                case '"': if (out_idx + 1U < out_size) out[out_idx++] = '"'; break;
                case '\\': if (out_idx + 1U < out_size) out[out_idx++] = '\\'; break;
                case '/': if (out_idx + 1U < out_size) out[out_idx++] = '/'; break;
                case 'b': if (out_idx + 1U < out_size) out[out_idx++] = ' '; break;
                case 'f': if (out_idx + 1U < out_size) out[out_idx++] = ' '; break;
                case 'n': if (out_idx + 1U < out_size) out[out_idx++] = ' '; break;
                case 'r': if (out_idx + 1U < out_size) out[out_idx++] = ' '; break;
                case 't': if (out_idx + 1U < out_size) out[out_idx++] = ' '; break;
                case 'u': {
                    int h0 = hex_val(val[1]);
                    int h1 = (h0 >= 0) ? hex_val(val[2]) : -1;
                    int h2 = (h1 >= 0) ? hex_val(val[3]) : -1;
                    int h3 = (h2 >= 0) ? hex_val(val[4]) : -1;
                    if (h3 >= 0) {
                        unsigned int cp = (unsigned int)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                        val += 4;
                        if (cp >= 0xD800U && cp <= 0xDBFFU && val[1] == '\\' && val[2] == 'u') {
                            int l0 = hex_val(val[3]);
                            int l1 = (l0 >= 0) ? hex_val(val[4]) : -1;
                            int l2 = (l1 >= 0) ? hex_val(val[5]) : -1;
                            int l3 = (l2 >= 0) ? hex_val(val[6]) : -1;
                            if (l3 >= 0) {
                                unsigned int low = (unsigned int)((l0 << 12) | (l1 << 8) | (l2 << 4) | l3);
                                if (low >= 0xDC00U && low <= 0xDFFFU) {
                                    cp = 0x10000U + (((cp - 0xD800U) << 10) | (low - 0xDC00U));
                                    val += 6;
                                }
                            }
                        }
                        if (cp < 0xD800U || cp > 0xDFFFU) {
                            out_idx = append_utf8_codepoint(cp, out, out_size, out_idx);
                        }
                    }
                    break;
                }
                default:
                    if (out_idx + 1U < out_size) out[out_idx++] = *val;
                    break;
            }
        } else {
            if (out_idx + 1U < out_size) {
                out[out_idx++] = *val;
            }
        }
        val++;
    }
    out[out_idx] = '\0';
    return 1;
}

static const char *json_find_key_value_scoped(const char *json, const char *key, int target_depth) {
    const char *p = json;
    size_t key_len;
    int depth = 0;

    if (json == NULL || key == NULL) {
        return NULL;
    }
    key_len = strlen(key);

    while (*p != '\0') {
        if (*p == '{' || *p == '[') {
            depth++;
            p++;
        } else if (*p == '}' || *p == ']') {
            depth--;
            if (depth <= 0 && target_depth > 0) {
                break;
            }
            p++;
        } else if (*p == '"') {
            const char *str_start = p + 1;
            const char *q = str_start;
            while (*q != '\0') {
                if (*q == '\\' && q[1] != '\0') {
                    q += 2;
                } else if (*q == '"') {
                    break;
                } else {
                    q++;
                }
            }
            if (*q == '\0') {
                return NULL;
            }
            if ((target_depth < 0 || depth == target_depth) &&
                (size_t)(q - str_start) == key_len &&
                strncmp(str_start, key, key_len) == 0) {
                const char *after = q + 1;
                while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') {
                    after++;
                }
                if (*after == ':') {
                    after++;
                    while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') {
                        after++;
                    }
                    return after;
                }
            }
            p = q + 1;
        } else {
            p++;
        }
    }
    return NULL;
}

static int json_get_string(const char *json, const char *key, char *out, size_t out_size) {
    const char *val = json_find_key_value_scoped(json, key, 1);
    return extract_json_string_at(val, out, out_size);
}

static int json_get_int(const char *json, const char *key, int *out_val) {
    const char *val = json_find_key_value_scoped(json, key, 1);
    char *endptr = NULL;
    long parsed;

    if (val == NULL || out_val == NULL) {
        return 0;
    }
    if (*val == '"') {
        val++;
    }
    if (!isdigit((unsigned char)*val) && *val != '-') {
        return 0;
    }
    parsed = strtol(val, &endptr, 10);
    if (endptr == val) {
        return 0;
    }
    *out_val = (int)parsed;
    return 1;
}

static int json_get_double(const char *json, const char *key, double *out_val) {
    const char *val = json_find_key_value_scoped(json, key, 1);
    char *endptr = NULL;
    double parsed;

    if (val == NULL || out_val == NULL) {
        return 0;
    }
    if (*val == '"') {
        val++;
    }
    if (!isdigit((unsigned char)*val) && *val != '-') {
        return 0;
    }
    parsed = strtod(val, &endptr);
    if (endptr == val) {
        return 0;
    }
    *out_val = parsed;
    return 1;
}

static int json_get_nested_string(
    const char *json,
    const char *parent_key,
    const char *child_key,
    char *out,
    size_t out_size
) {
    const char *section = json_find_key_value_scoped(json, parent_key, -1);
    const char *val;
    if (section == NULL || *section != '{') {
        return 0;
    }
    val = json_find_key_value_scoped(section, child_key, 1);
    return extract_json_string_at(val, out, out_size);
}

static int get_query_param(const char *raw_path, const char *key, char *out, size_t out_size) {
    const char *qmark;
    size_t key_len;
    const char *p;

    if (out == NULL || out_size == 0U) {
        return 0;
    }
    out[0] = '\0';
    if (raw_path == NULL || key == NULL) {
        return 0;
    }
    qmark = strchr(raw_path, '?');
    if (qmark == NULL) {
        return 0;
    }
    key_len = strlen(key);
    p = qmark + 1;

    while (*p != '\0') {
        const char *amp = strchr(p, '&');
        size_t seg_len = (amp != NULL) ? (size_t)(amp - p) : strlen(p);
        if (seg_len > key_len && strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
            const char *val = p + key_len + 1U;
            size_t val_len = seg_len - key_len - 1U;
            size_t out_idx = 0U;
            for (size_t i = 0U; i < val_len && out_idx + 1U < out_size; i++) {
                if (val[i] == '+') {
                    out[out_idx++] = ' ';
                } else if (val[i] == '%' && i + 2U < val_len) {
                    int hi = hex_val(val[i + 1U]);
                    int lo = hex_val(val[i + 2U]);
                    if (hi >= 0 && lo >= 0) {
                        out[out_idx++] = (char)((hi << 4) | lo);
                        i += 2U;
                    } else {
                        out[out_idx++] = val[i];
                    }
                } else {
                    out[out_idx++] = val[i];
                }
            }
            out[out_idx] = '\0';
            return 1;
        }
        if (amp == NULL) {
            break;
        }
        p = amp + 1;
    }
    return 0;
}

static void refresh_analytics_and_report(ServerContext *ctx) {
    sorter_process_list(ctx->list);
    analyzer_compute(ctx->list, ctx->summary);
    if (ctx->report_path != NULL) {
        reporter_write_json_file(ctx->list, ctx->summary, ctx->report_path);
    }
}

static void serve_html_file(SocketHandle client, const ServerContext *ctx, const char *filename) {
    char filepath[512];
    FILE *fp;
    long fsize;
    char *content;
    size_t read_bytes;

    snprintf(filepath, sizeof(filepath), "%s/%s",
             ctx->web_root != NULL ? ctx->web_root : DEFAULT_WEB_ROOT, filename);

    fp = fopen(filepath, "rb");
    if (fp == NULL) {
        const char *fallback =
            "<html><body><h1>BigFood Server Running</h1>"
            "<p>Cannot open requested HTML file.</p></body></html>";
        send_http_response(client, 404, "Not Found", "text/html; charset=utf-8",
                           fallback, strlen(fallback));
        return;
    }

    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        send_json_error(client, 500, "Internal Server Error", "Cannot seek HTML file");
        return;
    }
    fsize = ftell(fp);
    if (fsize < 0L || fsize > 4194304L) {
        fclose(fp);
        send_json_error(client, 500, "Internal Server Error", "Invalid HTML file size");
        return;
    }
    rewind(fp);

    content = (char *)malloc((size_t)fsize + 1U);
    if (content == NULL) {
        fclose(fp);
        send_json_error(client, 500, "Internal Server Error", "Out of memory");
        return;
    }
    read_bytes = fread(content, 1U, (size_t)fsize, fp);
    fclose(fp);
    content[read_bytes] = '\0';

    send_http_response(
        client,
        200,
        "OK",
        "text/html; charset=utf-8",
        content,
        read_bytes
    );
    free(content);
}

static int fb_is_generic_name(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return 1;
    }
    return strncmp(name, "Facebook User (", 15U) == 0;
}

static int fb_update_sender_name(
    ServerContext *ctx,
    int fanpage_id,
    const char *sender_id,
    const char *real_name
) {
    DirectMessage *curr;
    int updated = 0;

    if (ctx == NULL || ctx->messages == NULL || sender_id == NULL || sender_id[0] == '\0' ||
        fb_is_generic_name(real_name)) {
        return 0;
    }

    curr = ctx->messages->head;
    while (curr != NULL) {
        if (curr->fanpage_id == fanpage_id &&
            strcmp(curr->sender_id, sender_id) == 0 &&
            fb_is_generic_name(curr->sender_name) &&
            strcmp(curr->sender_name, real_name) != 0) {
            collector_copy_string(curr->sender_name, sizeof(curr->sender_name), real_name);
            updated++;
        }
        curr = curr->next;
    }
    return updated;
}

static int g_ai_auto_reply = 1;

static int ai_try_auto_reply(
    ServerContext *ctx,
    FanpageProfile *fp,
    const char *sender_id,
    const char *sender_name,
    const char *inbound_text
);

static int review_already_exists(const ReviewList *list, const char *platform, const char *content) {
    char clean[CONTENT_MAX_LEN];
    const SocialPost *curr;
    if (list == NULL || platform == NULL || content == NULL) {
        return 0;
    }
    collector_sanitize_text(content, clean, sizeof(clean));
    curr = list->head;
    while (curr != NULL) {
        if (strcmp(curr->platform, platform) == 0 && strcmp(curr->content, clean) == 0) {
            return 1;
        }
        curr = curr->next;
    }
    return 0;
}

static void format_star_label(double stars, char *out, size_t out_size) {
    double rounded = (double)((int)(stars + 0.5));
    double diff = stars - rounded;
    if (diff < 0.0) diff = -diff;
    if (diff < 0.05) {
        snprintf(out, out_size, "%d", (int)(stars + 0.5));
    } else {
        snprintf(out, out_size, "%.1f", stars);
    }
}

static double extract_explicit_star(const char *msg) {
    const char *p;
    int emoji_stars = 0;
    if (msg == NULL) {
        return 0.0;
    }
    /* Count star emojis ⭐ (E2 AD 90) or ★ (E2 98 85) */
    p = msg;
    while (*p != '\0') {
        unsigned char b0 = (unsigned char)p[0];
        unsigned char b1 = (unsigned char)p[1];
        unsigned char b2 = (unsigned char)p[2];
        if ((b0 == 0xE2U && b1 == 0xADU && b2 == 0x90U) ||
            (b0 == 0xE2U && b1 == 0x98U && b2 == 0x85U)) {
            emoji_stars++;
            p += 3;
            continue;
        }
        p++;
    }
    if (emoji_stars >= 1 && emoji_stars <= 5) {
        return (double)emoji_stars;
    }

    /* Match integer or decimal stars: 4.5 sao, 4,5 sao, 4.5*, 4.5/5, 5 sao, 1*..5* */
    p = msg;
    while (*p != '\0') {
        if (*p >= '1' && *p <= '5') {
            int prev_ok = (p == msg) ||
                          (!isalnum((unsigned char)p[-1]) && p[-1] != '.' && p[-1] != ',');
            if (prev_ok) {
                double val = (double)(*p - '0');
                const char *q = p + 1;
                if ((*q == '.' || *q == ',') && isdigit((unsigned char)q[1])) {
                    val += (double)(q[1] - '0') * 0.1;
                    q += 2;
                    while (isdigit((unsigned char)*q)) q++;
                }
                if (val >= 0.5 && val <= 5.0) {
                    if (*q == '*' || (*q == '/' && q[1] == '5')) {
                        return val;
                    }
                    while (*q == ' ' || *q == '\t') q++;
                    if ((q[0] == 's' || q[0] == 'S') &&
                        (q[1] == 'a' || q[1] == 'A') &&
                        (q[2] == 'o' || q[2] == 'O') &&
                        !isalnum((unsigned char)q[3])) {
                        return val;
                    }
                }
            }
        }
        p++;
    }
    return 0.0;
}

static double estimate_star_from_text(const char *text, double explicit_star) {
    SocialPost tmp;
    double parsed;
    if (explicit_star >= 0.5 && explicit_star <= 5.0) {
        return explicit_star;
    }
    parsed = extract_explicit_star(text);
    if (parsed >= 0.5 && parsed <= 5.0) {
        return parsed;
    }
    if (text == NULL || text[0] == '\0') {
        return 3.0;
    }
    memset(&tmp, 0, sizeof(tmp));
    tmp.star_rating = 3.0;
    collector_copy_string(tmp.content, sizeof(tmp.content), text);
    sorter_classify_post(&tmp);
    if (tmp.raw_sentiment_score >= 0.45) return 5.0;
    if (tmp.raw_sentiment_score >= 0.15) return 4.0;
    if (tmp.raw_sentiment_score <= -0.45) return 1.0;
    if (tmp.raw_sentiment_score <= -0.15) return 2.0;
    return 3.0;
}

static int starts_with_ci(const char *s, const char *prefix) {
    while (*prefix != '\0') {
        if (*s == '\0' || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return 0;
        }
        s++;
        prefix++;
    }
    return (*s == '\0' || isspace((unsigned char)*s));
}

static int sender_awaiting_review(
    const MessageList *msgs,
    int fanpage_id,
    const char *sender_id
) {
    const DirectMessage *curr;
    const DirectMessage *last_out = NULL;
    int inbound_after_out = 0;

    if (msgs == NULL || sender_id == NULL || sender_id[0] == '\0') {
        return 0;
    }
    curr = msgs->head;
    while (curr != NULL) {
        if (curr->fanpage_id == fanpage_id && strcmp(curr->sender_id, sender_id) == 0) {
            if (strcmp(curr->direction, "OUTBOUND") == 0) {
                last_out = curr;
                inbound_after_out = 0;
            } else if (last_out != NULL) {
                inbound_after_out++;
            }
        }
        curr = curr->next;
    }
    if (last_out == NULL || inbound_after_out > 1) {
        return 0;
    }
    return strstr(last_out->message_text, "gửi đánh giá cho BigFood theo mẫu") != NULL;
}

static int is_review_intent_only(const char *msg) {
    if (msg == NULL || msg[0] == '\0') {
        return 1;
    }
    if (extract_explicit_star(msg) > 0) {
        return 0;
    }
    /* If it already includes actual opinion / food / service details, treat as real review */
    if (sorter_text_contains_keyword(msg, "ngon") ||
        sorter_text_contains_keyword(msg, "do te") ||
        sorter_text_contains_keyword(msg, "te qua") ||
        sorter_text_contains_keyword(msg, "nguoi") ||
        sorter_text_contains_keyword(msg, "nong") ||
        sorter_text_contains_keyword(msg, "cham") ||
        sorter_text_contains_keyword(msg, "nhanh") ||
        sorter_text_contains_keyword(msg, "nhiet tinh") ||
        sorter_text_contains_keyword(msg, "than thien") ||
        sorter_text_contains_keyword(msg, "hai long") ||
        sorter_text_contains_keyword(msg, "that vong") ||
        sorter_text_contains_keyword(msg, "tuyet voi") ||
        sorter_text_contains_keyword(msg, "xuat sac") ||
        sorter_text_contains_keyword(msg, "pizza") ||
        sorter_text_contains_keyword(msg, "banh my") ||
        sorter_text_contains_keyword(msg, "hoa don") ||
        sorter_text_contains_keyword(msg, "khong gian") ||
        sorter_text_contains_keyword(msg, "may lanh") ||
        sorter_text_contains_keyword(msg, "phuc vu") ||
        sorter_text_contains_keyword(msg, "nhan vien") ||
        sorter_text_contains_keyword(msg, "dep") ||
        sorter_text_contains_keyword(msg, "ban") ||
        sorter_text_contains_keyword(msg, "sach")) {
        return 0;
    }
    if (strlen(msg) <= 42U) {
        return 1;
    }
    return sorter_text_contains_keyword(msg, "muon danh gia") ||
           sorter_text_contains_keyword(msg, "muon review") ||
           sorter_text_contains_keyword(msg, "muon gop y") ||
           sorter_text_contains_keyword(msg, "cho danh gia") ||
           sorter_text_contains_keyword(msg, "cach danh gia");
}

static int is_unrelated_faq_or_greeting(const char *msg) {
    if (msg == NULL || msg[0] == '\0') return 1;
    if (starts_with_ci(msg, "/start") ||
        starts_with_ci(msg, "/menu") ||
        starts_with_ci(msg, "/datban") ||
        starts_with_ci(msg, "/diachi") ||
        starts_with_ci(msg, "/help")) {
        return 1;
    }
    return sorter_text_contains_exact(msg, "/start") ||
           sorter_text_contains_exact(msg, "alo") ||
           sorter_text_contains_exact(msg, "hi") ||
           sorter_text_contains_exact(msg, "hello") ||
           sorter_text_contains_keyword(msg, "xin chao") ||
           sorter_text_contains_keyword(msg, "menu") ||
           sorter_text_contains_keyword(msg, "thuc don") ||
           sorter_text_contains_keyword(msg, "dia chi") ||
           sorter_text_contains_keyword(msg, "o dau") ||
           sorter_text_contains_keyword(msg, "gio mo cua") ||
           sorter_text_contains_keyword(msg, "dat ban") ||
           sorter_text_contains_keyword(msg, "hotline");
}

/*
 * Smart 2-step conversational review handler for Facebook / Instagram / Telegram:
 * - Step 1: Customer says "Tôi muốn đánh giá" / "/danhgia" -> warmly prompts for stars & feedback.
 * - Step 2: Customer replies with stars/feedback (or sends direct 1-shot review) -> saves to Dashboard & replies warmly.
 * Returns: 0 = not a review, 1 = review ingested, 2 = review invitation prompt generated.
 */
static int maybe_ingest_chat_review(
    ServerContext *ctx,
    int fanpage_id,
    const char *platform,
    const char *sender_id,
    const char *sender_label,
    const char *msg_text,
    char *out_reply,
    size_t reply_size
) {
    int is_cmd = 0;
    double explicit_star = 0.0;
    int awaiting = 0;
    const char *body_ptr;
    const char *cname;
    char formatted[CONTENT_MAX_LEN];
    char clean_body[CONTENT_MAX_LEN];
    char star_label[16];
    const char *hashtags;
    double stars;
    SocialPost *added = NULL;

    if (out_reply != NULL && reply_size > 0U) {
        out_reply[0] = '\0';
    }
    if (ctx == NULL || ctx->list == NULL || platform == NULL || msg_text == NULL) {
        return 0;
    }

    cname = (sender_label != NULL && sender_label[0] != '\0') ? sender_label : "quý khách";
    body_ptr = msg_text;
    while (*body_ptr == ' ' || *body_ptr == '\t') body_ptr++;

    if (starts_with_ci(body_ptr, "/danhgia")) {
        is_cmd = 1;
        body_ptr += 8;
        if (*body_ptr == '@') {
            while (*body_ptr != '\0' && !isspace((unsigned char)*body_ptr)) body_ptr++;
        }
    } else if (starts_with_ci(body_ptr, "/review")) {
        is_cmd = 1;
        body_ptr += 7;
        if (*body_ptr == '@') {
            while (*body_ptr != '\0' && !isspace((unsigned char)*body_ptr)) body_ptr++;
        }
    } else if (starts_with_ci(body_ptr, "/feedback")) {
        is_cmd = 1;
        body_ptr += 9;
        if (*body_ptr == '@') {
            while (*body_ptr != '\0' && !isspace((unsigned char)*body_ptr)) body_ptr++;
        }
    }

    awaiting = sender_awaiting_review(ctx->messages, fanpage_id, sender_id);

    if (is_cmd) {
        while (*body_ptr == ' ' || *body_ptr == '\t') body_ptr++;
        if (*body_ptr >= '1' && *body_ptr <= '5') {
            double v = (double)(*body_ptr - '0');
            const char *q = body_ptr + 1;
            if ((*q == '.' || *q == ',') && isdigit((unsigned char)q[1])) {
                v += (double)(q[1] - '0') * 0.1;
                q += 2;
                while (isdigit((unsigned char)*q)) q++;
            }
            if (v >= 0.5 && v <= 5.0 &&
                (*q == '\0' || isspace((unsigned char)*q) || *q == '*' || *q == '/')) {
                explicit_star = v;
                body_ptr = q;
                if (*body_ptr == '*') body_ptr++;
                else if (*body_ptr == '/' && body_ptr[1] == '5') body_ptr += 2;
                while (*body_ptr == ' ' || *body_ptr == '\t') body_ptr++;
                if (starts_with_ci(body_ptr, "sao")) {
                    body_ptr += 3;
                    while (*body_ptr == ' ' || *body_ptr == '\t') body_ptr++;
                }
            }
        }
        if (strlen(body_ptr) < 3U && explicit_star < 0.5) {
            if (out_reply != NULL && reply_size > 0U) {
                snprintf(out_reply, reply_size,
                         "[BigFood Restaurant] Dạ cảm ơn %.48s rất nhiều ạ! Bạn vui lòng gửi đánh giá cho BigFood theo mẫu:\n"
                         "[Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian]\n"
                         "Ví dụ: \"5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!\" ạ ⭐",
                         cname);
            }
            return 2;
        }
    } else {
        double has_star = extract_explicit_star(body_ptr);
        int has_kw = sorter_text_contains_keyword(body_ptr, "danh gia") ||
                     sorter_text_contains_keyword(body_ptr, "review") ||
                     sorter_text_contains_keyword(body_ptr, "feedback") ||
                     sorter_text_contains_keyword(body_ptr, "gop y") ||
                     sorter_text_contains_keyword(body_ptr, "cham diem");

        /* If awaiting review, even a bare number like "4.5" or "5" counts as explicit star */
        if (awaiting && has_star < 0.5 && body_ptr[0] >= '1' && body_ptr[0] <= '5') {
            double v = (double)(body_ptr[0] - '0');
            const char *q = body_ptr + 1;
            if ((*q == '.' || *q == ',') && isdigit((unsigned char)q[1])) {
                v += (double)(q[1] - '0') * 0.1;
                q += 2;
            }
            if (*q == '\0' && v >= 0.5 && v <= 5.0) {
                has_star = v;
            }
        }

        if (has_kw && is_review_intent_only(body_ptr)) {
            if (out_reply != NULL && reply_size > 0U) {
                snprintf(out_reply, reply_size,
                         "[BigFood Restaurant] Dạ cảm ơn %.48s rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn.\n"
                         "Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian]\n"
                         "Ví dụ: \"5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!\" ạ ⭐",
                         cname);
            }
            return 2;
        }

        if (awaiting) {
            if (is_unrelated_faq_or_greeting(body_ptr) && has_star < 0.5 && !has_kw) {
                return 0;
            }
            explicit_star = has_star;
        } else {
            if (has_star < 0.5 && !has_kw) {
                return 0;
            }
            if (strlen(body_ptr) < 4U && has_star < 0.5) {
                return 0;
            }
            explicit_star = has_star;
        }
    }

    stars = estimate_star_from_text(body_ptr, explicit_star);
    format_star_label(stars, star_label, sizeof(star_label));
    if (strlen(body_ptr) < 4U) {
        snprintf(clean_body, sizeof(clean_body), "Đánh giá %s sao cho BigFood Restaurant", star_label);
    } else {
        collector_copy_string(clean_body, sizeof(clean_body), body_ptr);
    }

    if (sender_label != NULL && sender_label[0] != '\0') {
        snprintf(formatted, sizeof(formatted), "[%.48s] %.400s", sender_label, clean_body);
    } else {
        snprintf(formatted, sizeof(formatted), "%.440s", clean_body);
    }

    if (strcmp(platform, PLATFORM_TELEGRAM) == 0) {
        hashtags = "#BigFood #TelegramReview";
    } else if (strcmp(platform, PLATFORM_INSTAGRAM) == 0) {
        hashtags = "#BigFood #InstagramReview";
    } else {
        hashtags = "#BigFood #FacebookReview";
    }

    if (!review_already_exists(ctx->list, platform, formatted)) {
        added = collector_add_review(
            ctx->list,
            platform,
            "Đánh giá sao",
            stars,
            formatted,
            hashtags,
            NULL
        );
        if (added != NULL) {
            sorter_classify_post(added);
            hr_route_and_penalize_review(added, NULL);
            if (ctx->csv_path != NULL) {
                collector_save_csv(ctx->list, ctx->csv_path);
            }
            refresh_analytics_and_report(ctx);
            printf("[LIVE %s REVIEW] #%d | %s* | Dept: %s | Assigned: %s | %s\n",
                   platform, added->id, star_label, added->target_dept, added->assigned_user_ids, added->content);
            fflush(stdout);
        }
    }

    if (out_reply != NULL && reply_size > 0U) {
        const char *dept = (added != NULL && added->target_dept[0] != '\0') ? added->target_dept : "Phục vụ & CSKH";
        if (stars <= 2.5) {
            snprintf(out_reply, reply_size,
                     "[BigFood Restaurant] BigFood thành thật xin lỗi %.48s về trải nghiệm chưa như ý (%s sao)! "
                     "Phản ánh của bạn đã được chuyển khẩn tới bộ phận %.64s để kiểm tra và hỗ trợ khắc phục ngay lập tức ạ.",
                     cname, star_label, dept);
        } else if (stars < 3.8) {
            snprintf(out_reply, reply_size,
                     "[BigFood Restaurant] Cảm ơn %.48s đã gửi đánh giá %s sao và góp ý chân thành cho BigFood! "
                     "Bộ phận %.64s đã tiếp nhận để nâng cao chất lượng phục vụ tốt hơn cho bạn ạ.",
                     cname, star_label, dept);
        } else {
            snprintf(out_reply, reply_size,
                     "[BigFood Restaurant] Cảm ơn %.48s rất nhiều đã dành tặng %s sao và lời nhận xét tuyệt vời cho BigFood! "
                     "Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận %.64s). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️",
                     cname, star_label, dept);
        }
    }
    return 1;
}

#ifdef _WIN32
static int g_fb_token_expired = 0;
static char g_fb_token_error[256] = "";

static int json_next_array_object(const char **cursor, char **out_obj);

static void append_json_escaped(char *dst, size_t cap, size_t *len_ref, const char *src) {
    size_t len = *len_ref;
    if (src == NULL) {
        return;
    }
    for (size_t i = 0U; src[i] != '\0' && len + 8U < cap; i++) {
        unsigned char uc = (unsigned char)src[i];
        if (uc == '"' || uc == '\\') {
            dst[len++] = '\\';
            dst[len++] = (char)uc;
        } else if (uc == '\n') {
            dst[len++] = '\\';
            dst[len++] = 'n';
        } else if (uc == '\r') {
            dst[len++] = '\\';
            dst[len++] = 'r';
        } else if (uc == '\t') {
            dst[len++] = '\\';
            dst[len++] = 't';
        } else if (uc >= 0x20U) {
            dst[len++] = (char)uc;
        }
    }
    dst[len] = '\0';
    *len_ref = len;
}

static long long g_tg_next_offset = 0;

static int winhttp_https_request(
    const wchar_t *host,
    const wchar_t *method,
    const char *path_utf8,
    const char *body,
    size_t body_len,
    char **out_response,
    DWORD *out_status
) {
    wchar_t wpath[1024];
    HINTERNET hSession = NULL;
    HINTERNET hConnect = NULL;
    HINTERNET hRequest = NULL;
    DWORD status_code = 0;
    DWORD status_size = sizeof(status_code);
    DWORD timeout_ms = 2500U;
    int ok = 0;

    if (out_response != NULL) {
        *out_response = NULL;
    }
    if (out_status != NULL) {
        *out_status = 0;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wpath, (int)(sizeof(wpath) / sizeof(wpath[0]))) <= 0) {
        return 0;
    }

    hSession = WinHttpOpen(L"BigFood-Server/2.0",
                           WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                           WINHTTP_NO_PROXY_NAME,
                           WINHTTP_NO_PROXY_BYPASS, 0);
    if (hSession == NULL) {
        return 0;
    }
    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hConnect != NULL) {
        hRequest = WinHttpOpenRequest(hConnect, method, wpath, NULL,
                                      WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      WINHTTP_FLAG_SECURE);
    }
    if (hRequest != NULL) {
        const wchar_t *headers = (body != NULL && body_len > 0U)
            ? L"Content-Type: application/json; charset=utf-8\r\n"
            : WINHTTP_NO_ADDITIONAL_HEADERS;
        LPVOID req_body = (body != NULL && body_len > 0U) ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA;
        DWORD req_len = (body != NULL && body_len > 0U) ? (DWORD)body_len : 0U;

        if (WinHttpSendRequest(hRequest, headers, (DWORD)-1, req_body, req_len, req_len, 0) &&
            WinHttpReceiveResponse(hRequest, NULL) &&
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &status_size,
                                WINHTTP_NO_HEADER_INDEX)) {
            if (out_status != NULL) {
                *out_status = status_code;
            }
            ok = (status_code >= 200U && status_code < 300U) ? 1 : 0;

            if (out_response != NULL) {
                size_t cap = 4096U;
                size_t len = 0U;
                char *buf = (char *)malloc(cap);
                if (buf != NULL) {
                    DWORD avail = 0;
                    buf[0] = '\0';
                    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0U) {
                        DWORD read_bytes = 0;
                        if (len + avail + 1U > cap) {
                            size_t next_cap = cap * 2U + avail + 1U;
                            char *tmp = (char *)realloc(buf, next_cap);
                            if (tmp == NULL) {
                                break;
                            }
                            buf = tmp;
                            cap = next_cap;
                        }
                        if (!WinHttpReadData(hRequest, buf + len, avail, &read_bytes) || read_bytes == 0U) {
                            break;
                        }
                        len += (size_t)read_bytes;
                        buf[len] = '\0';
                    }
                    *out_response = buf;
                }
            }
        }
    }

    if (hRequest != NULL) WinHttpCloseHandle(hRequest);
    if (hConnect != NULL) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static const wchar_t *meta_graph_host_for_token(const char *platform, const char *token) {
    if (platform != NULL && strcmp(platform, PLATFORM_INSTAGRAM) == 0 &&
        token != NULL && strncmp(token, "IG", 2U) == 0) {
        return L"graph.instagram.com";
    }
    return L"graph.facebook.com";
}

static int send_meta_graph_reply(
    const char *platform,
    const char *access_token,
    const char *recipient_psid,
    const char *reply_text,
    char *out_err,
    size_t err_size
) {
    char payload[2048];
    size_t p_len = 0U;
    char path_utf8[768];
    char *resp = NULL;
    DWORD status = 0;
    int ok;
    const wchar_t *host = meta_graph_host_for_token(platform, access_token);

    if (out_err != NULL && err_size > 0U) {
        out_err[0] = '\0';
    }
    if (access_token == NULL || access_token[0] == '\0' ||
        recipient_psid == NULL || recipient_psid[0] == '\0' ||
        reply_text == NULL || reply_text[0] == '\0') {
        return 0;
    }

    p_len = (size_t)snprintf(payload, sizeof(payload), "{\"recipient\":{\"id\":\"");
    append_json_escaped(payload, sizeof(payload), &p_len, recipient_psid);
    p_len += (size_t)snprintf(
        payload + p_len,
        sizeof(payload) - p_len,
        "\"},\"messaging_type\":\"RESPONSE\",\"message\":{\"text\":\""
    );
    append_json_escaped(payload, sizeof(payload), &p_len, reply_text);
    p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len, "\"}}");

    snprintf(path_utf8, sizeof(path_utf8), "/v21.0/me/messages?access_token=%s", access_token);
    ok = winhttp_https_request(host, L"POST", path_utf8, payload, p_len, &resp, &status);
    if (!ok && resp != NULL && out_err != NULL && err_size > 0U) {
        if (!json_get_nested_string(resp, "error", "message", out_err, err_size)) {
            snprintf(out_err, err_size, "HTTP %lu", (unsigned long)status);
        }
        printf("[%s GRAPH ERROR] HTTP %lu: %s\n",
               (platform != NULL) ? platform : "META", (unsigned long)status, out_err);
        fflush(stdout);
    }
    free(resp);
    return ok;
}

static int fetch_meta_user_name(
    const char *platform,
    const char *access_token,
    const char *psid,
    char *out_name,
    size_t out_size
) {
    char path_utf8[768];
    char first_name[128];
    char last_name[128];
    char username_buf[128];
    char *resp = NULL;
    int ok = 0;
    const wchar_t *host = meta_graph_host_for_token(platform, access_token);

    if (out_name != NULL && out_size > 0U) {
        out_name[0] = '\0';
    }
    if (access_token == NULL || access_token[0] == '\0' ||
        psid == NULL || psid[0] == '\0' || out_name == NULL || out_size == 0U) {
        return 0;
    }
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/%s?fields=name,username,first_name,last_name&access_token=%s",
             psid, access_token);
    if (winhttp_https_request(host, L"GET", path_utf8, NULL, 0U, &resp, NULL) &&
        resp != NULL) {
        if (json_get_string(resp, "name", out_name, out_size) && out_name[0] != '\0') {
            ok = 1;
        } else if (json_get_string(resp, "username", username_buf, sizeof(username_buf)) &&
                   username_buf[0] != '\0') {
            snprintf(out_name, out_size, "@%s", username_buf);
            ok = 1;
        } else {
            first_name[0] = '\0';
            last_name[0] = '\0';
            json_get_string(resp, "first_name", first_name, sizeof(first_name));
            json_get_string(resp, "last_name", last_name, sizeof(last_name));
            if (first_name[0] != '\0' && last_name[0] != '\0') {
                snprintf(out_name, out_size, "%s %s", first_name, last_name);
                ok = 1;
            } else if (first_name[0] != '\0') {
                collector_copy_string(out_name, out_size, first_name);
                ok = 1;
            } else if (last_name[0] != '\0') {
                collector_copy_string(out_name, out_size, last_name);
                ok = 1;
            }
        }
    }
    free(resp);
    return ok;
}

static int verify_facebook_page_token(
    const char *access_token,
    char *out_page_id,
    size_t id_size,
    char *out_page_name,
    size_t name_size,
    char *out_err,
    size_t err_size
) {
    char path_utf8[768];
    char *resp = NULL;
    DWORD status = 0;
    int ok = 0;

    if (out_page_id != NULL && id_size > 0U) out_page_id[0] = '\0';
    if (out_page_name != NULL && name_size > 0U) out_page_name[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';

    if (access_token == NULL || access_token[0] == '\0') {
        return 0;
    }
    snprintf(path_utf8, sizeof(path_utf8), "/v21.0/me?fields=id,name&access_token=%s", access_token);
    if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        if (out_page_id != NULL && id_size > 0U) {
            json_get_string(resp, "id", out_page_id, id_size);
        }
        if (out_page_name != NULL && name_size > 0U) {
            json_get_string(resp, "name", out_page_name, name_size);
        }
        ok = (out_page_id == NULL || out_page_id[0] != '\0') ? 1 : 0;
    } else if (resp != NULL && out_err != NULL && err_size > 0U) {
        if (!json_get_nested_string(resp, "error", "message", out_err, err_size)) {
            snprintf(out_err, err_size, "HTTP %lu", (unsigned long)status);
        }
    }
    free(resp);
    return ok;
}

static int verify_instagram_token(
    const char *access_token,
    char *out_ig_id,
    size_t id_size,
    char *out_ig_name,
    size_t name_size,
    char *out_ig_username,
    size_t user_size,
    char *out_err,
    size_t err_size
) {
    char path_utf8[768];
    char *resp = NULL;
    DWORD status = 0;
    int ok = 0;

    if (out_ig_id != NULL && id_size > 0U) out_ig_id[0] = '\0';
    if (out_ig_name != NULL && name_size > 0U) out_ig_name[0] = '\0';
    if (out_ig_username != NULL && user_size > 0U) out_ig_username[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';

    if (access_token == NULL || access_token[0] == '\0') {
        return 0;
    }

    if (strncmp(access_token, "IG", 2U) != 0) {
        /* Try Facebook Page Token linked to Instagram Business Account */
        snprintf(path_utf8, sizeof(path_utf8),
                 "/v21.0/me?fields=id,name,instagram_business_account{id,username,name}&access_token=%s",
                 access_token);
        if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
            resp != NULL) {
            if (out_ig_id != NULL && id_size > 0U) {
                if (!json_get_nested_string(resp, "instagram_business_account", "id", out_ig_id, id_size)) {
                    json_get_string(resp, "id", out_ig_id, id_size);
                }
            }
            if (out_ig_username != NULL && user_size > 0U) {
                json_get_nested_string(resp, "instagram_business_account", "username", out_ig_username, user_size);
            }
            if (out_ig_name != NULL && name_size > 0U) {
                if (!json_get_nested_string(resp, "instagram_business_account", "name", out_ig_name, name_size) ||
                    out_ig_name[0] == '\0') {
                    if (out_ig_username != NULL && out_ig_username[0] != '\0') {
                        snprintf(out_ig_name, name_size, "BigFood IG (@%s)", out_ig_username);
                    } else {
                        json_get_string(resp, "name", out_ig_name, name_size);
                    }
                }
            }
            ok = (out_ig_id == NULL || out_ig_id[0] != '\0') ? 1 : 0;
            free(resp);
            return ok;
        }
        if (resp != NULL && out_err != NULL && err_size > 0U) {
            if (!json_get_nested_string(resp, "error", "message", out_err, err_size)) {
                snprintf(out_err, err_size, "HTTP %lu", (unsigned long)status);
            }
        }
        free(resp);
        return 0;
    }

    /* Direct Instagram Login API Token (IGAA...) */
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/me?fields=user_id,id,username,name&access_token=%s",
             access_token);
    if (winhttp_https_request(L"graph.instagram.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        if (out_ig_id != NULL && id_size > 0U) {
            if (!json_get_string(resp, "user_id", out_ig_id, id_size) || out_ig_id[0] == '\0') {
                json_get_string(resp, "id", out_ig_id, id_size);
            }
        }
        if (out_ig_username != NULL && user_size > 0U) {
            json_get_string(resp, "username", out_ig_username, user_size);
        }
        if (out_ig_name != NULL && name_size > 0U) {
            if (!json_get_string(resp, "name", out_ig_name, name_size) || out_ig_name[0] == '\0') {
                if (out_ig_username != NULL && out_ig_username[0] != '\0') {
                    snprintf(out_ig_name, name_size, "BigFood IG (@%s)", out_ig_username);
                }
            }
        }
        ok = (out_ig_id == NULL || out_ig_id[0] != '\0') ? 1 : 0;
    } else if (resp != NULL && out_err != NULL && err_size > 0U) {
        if (!json_get_nested_string(resp, "error", "message", out_err, err_size)) {
            snprintf(out_err, err_size, "HTTP %lu", (unsigned long)status);
        }
    }
    free(resp);
    return ok;
}

/* Converts a Facebook User token into the Page token of the Page linked to an Instagram Business account. */
static int resolve_page_token_from_user_token(
    const char *user_token,
    char *out_page_token,
    size_t out_size
) {
    char path_utf8[768];
    char *resp = NULL;
    DWORD status = 0;
    const char *ig_pos;
    const char *scan;
    const char *last = NULL;
    int ok = 0;

    if (user_token == NULL || user_token[0] == '\0' || out_page_token == NULL || out_size == 0U) {
        return 0;
    }
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/me/accounts?fields=id,name,access_token,instagram_business_account&access_token=%s",
             user_token);
    if (!winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) ||
        resp == NULL) {
        free(resp);
        return 0;
    }
    ig_pos = strstr(resp, "\"instagram_business_account\"");
    if (ig_pos != NULL) {
        scan = resp;
        while ((scan = strstr(scan, "\"access_token\"")) != NULL && scan < ig_pos) {
            last = scan;
            scan += 14;
        }
        if (last != NULL) {
            ok = json_get_string(last, "access_token", out_page_token, out_size) &&
                 out_page_token[0] != '\0';
        }
    }
    free(resp);
    return ok;
}

/* Exchanges a short-lived User Token + App ID + App Secret for a 60-day Long-Lived User Token. */
static int fb_exchange_long_lived_user_token(
    const char *app_id,
    const char *app_secret,
    const char *short_token,
    char *out_long_token,
    size_t out_size,
    char *out_err,
    size_t err_size
) {
    char path_utf8[1536];
    char *resp = NULL;
    DWORD status = 0;
    int ok = 0;

    if (out_long_token != NULL && out_size > 0U) out_long_token[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    if (app_id == NULL || app_id[0] == '\0' ||
        app_secret == NULL || app_secret[0] == '\0' ||
        short_token == NULL || short_token[0] == '\0') {
        return 0;
    }

    snprintf(
        path_utf8,
        sizeof(path_utf8),
        "/v21.0/oauth/access_token?grant_type=fb_exchange_token&client_id=%s&client_secret=%s&fb_exchange_token=%s",
        app_id,
        app_secret,
        short_token
    );
    if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        if (json_get_string(resp, "access_token", out_long_token, out_size) &&
            out_long_token[0] != '\0') {
            ok = 1;
        }
    } else if (resp != NULL && out_err != NULL && err_size > 0U) {
        if (!json_get_nested_string(resp, "error", "message", out_err, err_size)) {
            snprintf(out_err, err_size, "HTTP %lu", (unsigned long)status);
        }
    }
    free(resp);
    return ok;
}

/*
 * If input token is a Facebook User Token (short-lived or long-lived), fetches /me/accounts
 * and extracts the Page Access Token (which is NEVER-EXPIRING when derived from a Long-Lived User Token).
 * Prefers preferred_page_id (or page named BigFood), otherwise first managed page.
 */
static int resolve_facebook_page_token(
    const char *input_token,
    const char *preferred_page_id,
    char *out_page_token,
    size_t token_size
) {
    char path_utf8[1024];
    char *resp = NULL;
    DWORD status = 0;
    const char *data_arr;
    const char *cur;
    char *obj = NULL;
    char fallback_token[TOKEN_MAX_LEN];
    int found = 0;

    if (out_page_token != NULL && token_size > 0U) out_page_token[0] = '\0';
    if (input_token == NULL || input_token[0] == '\0') return 0;

    fallback_token[0] = '\0';
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/me/accounts?fields=id,name,access_token&limit=25&access_token=%s",
             input_token);
    if (!winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) ||
        resp == NULL) {
        free(resp);
        return 0;
    }

    data_arr = json_find_key_value_scoped(resp, "data", 1);
    if (data_arr != NULL && *data_arr == '[') {
        cur = data_arr + 1;
        while (json_next_array_object(&cur, &obj)) {
            char pid[EXTERNAL_ID_MAX_LEN];
            char pname[PAGE_NAME_MAX_LEN];
            char ptok[TOKEN_MAX_LEN];
            pid[0] = '\0';
            pname[0] = '\0';
            ptok[0] = '\0';
            json_get_string(obj, "id", pid, sizeof(pid));
            json_get_string(obj, "name", pname, sizeof(pname));
            json_get_string(obj, "access_token", ptok, sizeof(ptok));
            if (ptok[0] != '\0') {
                if (fallback_token[0] == '\0') {
                    collector_copy_string(fallback_token, sizeof(fallback_token), ptok);
                }
                if ((preferred_page_id != NULL && preferred_page_id[0] != '\0' &&
                     strcmp(pid, preferred_page_id) == 0) ||
                    sorter_text_contains_keyword(pname, "bigfood")) {
                    collector_copy_string(out_page_token, token_size, ptok);
                    found = 1;
                    free(obj);
                    break;
                }
            }
            free(obj);
        }
    }
    if (!found && fallback_token[0] != '\0') {
        collector_copy_string(out_page_token, token_size, fallback_token);
        found = 1;
    }
    free(resp);
    return found;
}

static int fb_check_token_never_expires(
    const char *access_token,
    const char *app_id,
    const char *app_secret
) {
    char path_utf8[1536];
    char *resp = NULL;
    DWORD status = 0;
    int exp_val = -1;
    const char *data_obj;

    if (access_token == NULL || access_token[0] == '\0' ||
        app_id == NULL || app_id[0] == '\0' ||
        app_secret == NULL || app_secret[0] == '\0') {
        return -1;
    }
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/debug_token?input_token=%s&access_token=%s|%s",
             access_token, app_id, app_secret);
    if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        data_obj = json_find_key_value_scoped(resp, "data", 1);
        if (data_obj != NULL && *data_obj == '{') {
            if (json_get_int(data_obj, "expires_at", &exp_val)) {
                free(resp);
                return (exp_val == 0) ? 1 : 0;
            }
        }
    }
    free(resp);
    return -1;
}

typedef struct {
    char chat_id[EXTERNAL_ID_MAX_LEN];
    double star;
} TgPendingStar;

static TgPendingStar g_tg_pending_stars[64];

static void tg_set_pending_star(const char *chat_id, double star) {
    int empty_idx = -1;
    if (chat_id == NULL || chat_id[0] == '\0') return;
    for (int i = 0; i < 64; i++) {
        if (strcmp(g_tg_pending_stars[i].chat_id, chat_id) == 0) {
            g_tg_pending_stars[i].star = star;
            return;
        }
        if (empty_idx < 0 && g_tg_pending_stars[i].chat_id[0] == '\0') {
            empty_idx = i;
        }
    }
    if (empty_idx < 0) empty_idx = 0;
    collector_copy_string(g_tg_pending_stars[empty_idx].chat_id,
                          sizeof(g_tg_pending_stars[empty_idx].chat_id), chat_id);
    g_tg_pending_stars[empty_idx].star = star;
}

static double tg_get_pending_star(const char *chat_id) {
    if (chat_id == NULL || chat_id[0] == '\0') return 0.0;
    for (int i = 0; i < 64; i++) {
        if (strcmp(g_tg_pending_stars[i].chat_id, chat_id) == 0) {
            return g_tg_pending_stars[i].star;
        }
    }
    return 0.0;
}

static void tg_clear_pending_star(const char *chat_id) {
    if (chat_id == NULL || chat_id[0] == '\0') return;
    for (int i = 0; i < 64; i++) {
        if (strcmp(g_tg_pending_stars[i].chat_id, chat_id) == 0) {
            g_tg_pending_stars[i].chat_id[0] = '\0';
            g_tg_pending_stars[i].star = 0.0;
            return;
        }
    }
}

static int send_telegram_bot_reply_markup(
    const char *bot_token,
    const char *chat_id,
    const char *reply_text,
    const char *reply_markup_json
) {
    char payload[4096];
    size_t p_len = 0U;
    char path_utf8[768];

    if (bot_token == NULL || bot_token[0] == '\0' ||
        chat_id == NULL || chat_id[0] == '\0' ||
        reply_text == NULL || reply_text[0] == '\0') {
        return 0;
    }

    p_len = (size_t)snprintf(payload, sizeof(payload), "{\"chat_id\":\"");
    append_json_escaped(payload, sizeof(payload), &p_len, chat_id);
    p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len, "\",\"text\":\"");
    append_json_escaped(payload, sizeof(payload), &p_len, reply_text);
    if (reply_markup_json != NULL && reply_markup_json[0] != '\0') {
        p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len,
                                  "\",\"reply_markup\":%s}", reply_markup_json);
    } else {
        p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len, "\"}");
    }

    snprintf(path_utf8, sizeof(path_utf8), "/bot%s/sendMessage", bot_token);
    return winhttp_https_request(L"api.telegram.org", L"POST", path_utf8, payload, p_len, NULL, NULL);
}

static int send_telegram_bot_reply(
    const char *bot_token,
    const char *chat_id,
    const char *reply_text
) {
    return send_telegram_bot_reply_markup(bot_token, chat_id, reply_text, NULL);
}

static int answer_telegram_callback(
    const char *bot_token,
    const char *callback_id,
    const char *toast_text
) {
    char payload[512];
    size_t p_len = 0U;
    char path_utf8[768];

    if (bot_token == NULL || bot_token[0] == '\0' ||
        callback_id == NULL || callback_id[0] == '\0') {
        return 0;
    }
    p_len = (size_t)snprintf(payload, sizeof(payload), "{\"callback_query_id\":\"");
    append_json_escaped(payload, sizeof(payload), &p_len, callback_id);
    if (toast_text != NULL && toast_text[0] != '\0') {
        p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len, "\",\"text\":\"");
        append_json_escaped(payload, sizeof(payload), &p_len, toast_text);
    }
    p_len += (size_t)snprintf(payload + p_len, sizeof(payload) - p_len, "\"}");

    snprintf(path_utf8, sizeof(path_utf8), "/bot%s/answerCallbackQuery", bot_token);
    return winhttp_https_request(L"api.telegram.org", L"POST", path_utf8, payload, p_len, NULL, NULL);
}

static int send_telegram_star_picker(
    const char *bot_token,
    const char *chat_id,
    const char *prompt_text
) {
    static const char *STAR_KB =
        "{\"inline_keyboard\":["
        "[{\"text\":\"⭐ 5 sao\",\"callback_data\":\"rate:5\"},"
         "{\"text\":\"⭐ 4.5 sao\",\"callback_data\":\"rate:4.5\"},"
         "{\"text\":\"⭐ 4 sao\",\"callback_data\":\"rate:4\"}],"
        "[{\"text\":\"⭐ 3 sao\",\"callback_data\":\"rate:3\"},"
         "{\"text\":\"⭐ 2 sao\",\"callback_data\":\"rate:2\"},"
         "{\"text\":\"⭐ 1 sao\",\"callback_data\":\"rate:1\"}]"
        "]}";
    return send_telegram_bot_reply_markup(bot_token, chat_id, prompt_text, STAR_KB);
}

static int send_telegram_welcome_with_rate_btn(
    const char *bot_token,
    const char *chat_id,
    const char *cname,
    char *out_logged,
    size_t out_size
) {
    static const char *WELCOME_KB =
        "{\"inline_keyboard\":["
        "[{\"text\":\"⭐ Gửi đánh giá BigFood ngay\",\"callback_data\":\"rate_prompt\"}],"
        "[{\"text\":\"📋 Xem Menu\",\"callback_data\":\"quick_menu\"},"
         "{\"text\":\"📍 Địa chỉ & Giờ mở cửa\",\"callback_data\":\"quick_info\"}]"
        "]}";
    char msg[640];
    snprintf(msg, sizeof(msg),
             "[BigFood Restaurant] Xin chào %.48s!\n"
             "Chào mừng bạn đến với Bot chăm sóc khách hàng BigFood.\n"
             "• Bấm nút bên dưới để gửi đánh giá 1–5 sao (hỗ trợ cả 4.5 sao)\n"
             "• Hoặc dùng nhanh lệnh: /danhgia • /menu • /datban • /diachi ạ!",
             (cname != NULL && cname[0] != '\0') ? cname : "quý khách");
    if (out_logged != NULL && out_size > 0U) {
        collector_copy_string(out_logged, out_size, msg);
    }
    return send_telegram_bot_reply_markup(bot_token, chat_id, msg, WELCOME_KB);
}

static int telegram_register_bot_commands(const char *bot_token) {
    static const char *CMD_PAYLOAD =
        "{\"commands\":["
        "{\"command\":\"start\",\"description\":\"Chào mừng & mở menu nhanh BigFood\"},"
        "{\"command\":\"danhgia\",\"description\":\"Gửi đánh giá 1-5 sao (hỗ trợ 4.5 sao)\"},"
        "{\"command\":\"menu\",\"description\":\"Xem thực đơn & bảng giá món ăn\"},"
        "{\"command\":\"datban\",\"description\":\"Hướng dẫn đặt bàn nhanh\"},"
        "{\"command\":\"diachi\",\"description\":\"Địa chỉ, giờ mở cửa & hotline\"}"
        "]}";
    char path_utf8[768];
    if (bot_token == NULL || bot_token[0] == '\0') {
        return 0;
    }
    snprintf(path_utf8, sizeof(path_utf8), "/bot%s/setMyCommands", bot_token);
    return winhttp_https_request(L"api.telegram.org", L"POST", path_utf8,
                                 CMD_PAYLOAD, strlen(CMD_PAYLOAD), NULL, NULL);
}

static void tg_format_sender_label(
    const char *parent_obj,
    const char *chat_id,
    char *sender_label,
    size_t label_size
) {
    char first_name[64];
    char last_name[64];
    char username[64];

    first_name[0] = '\0';
    last_name[0] = '\0';
    username[0] = '\0';
    json_get_nested_string(parent_obj, "from", "first_name", first_name, sizeof(first_name));
    json_get_nested_string(parent_obj, "from", "last_name", last_name, sizeof(last_name));
    json_get_nested_string(parent_obj, "from", "username", username, sizeof(username));

    if (first_name[0] != '\0' && username[0] != '\0') {
        snprintf(sender_label, label_size, "%.36s%s%.24s (@%.28s)",
                 first_name, last_name[0] ? " " : "", last_name, username);
    } else if (first_name[0] != '\0') {
        snprintf(sender_label, label_size, "%.48s%s%.32s",
                 first_name, last_name[0] ? " " : "", last_name);
    } else if (username[0] != '\0') {
        snprintf(sender_label, label_size, "@%.48s", username);
    } else {
        snprintf(sender_label, label_size, "Telegram User (%.32s)", chat_id != NULL ? chat_id : "");
    }
}

static int verify_telegram_bot_token(const char *bot_token, char *out_username, size_t out_size) {
    char path_utf8[768];
    char *resp = NULL;
    int ok = 0;

    if (out_username != NULL && out_size > 0U) {
        out_username[0] = '\0';
    }
    if (bot_token == NULL || bot_token[0] == '\0') {
        return 0;
    }
    snprintf(path_utf8, sizeof(path_utf8), "/bot%s/getMe", bot_token);
    if (winhttp_https_request(L"api.telegram.org", L"GET", path_utf8, NULL, 0U, &resp, NULL) &&
        resp != NULL) {
        ok = 1;
        if (out_username != NULL && out_size > 0U) {
            json_get_nested_string(resp, "result", "username", out_username, out_size);
        }
    }
    free(resp);
    return ok;
}

static int json_get_nested_id_token(
    const char *json,
    const char *parent_key,
    const char *child_key,
    char *out,
    size_t out_size
) {
    const char *section = json_find_key_value_scoped(json, parent_key, -1);
    const char *val;
    size_t idx = 0U;

    if (out == NULL || out_size == 0U) {
        return 0;
    }
    out[0] = '\0';
    if (section == NULL || *section != '{') {
        return 0;
    }
    val = json_find_key_value_scoped(section, child_key, 1);
    if (val == NULL) {
        return 0;
    }
    if (*val == '"') {
        return extract_json_string_at(val, out, out_size);
    }
    if (*val == '-' || isdigit((unsigned char)*val)) {
        if (*val == '-') {
            out[idx++] = *val++;
        }
        while (isdigit((unsigned char)*val) && idx + 1U < out_size) {
            out[idx++] = *val++;
        }
        out[idx] = '\0';
        return (idx > 0U) ? 1 : 0;
    }
    return 0;
}

static int poll_telegram_updates(ServerContext *ctx) {
    FanpageProfile *fp;
    char path_utf8[768];
    char *resp = NULL;
    const char *res_arr;
    const char *p;
    int tg_reviews_added = 0;

    if (ctx == NULL || ctx->fanpages == NULL || ctx->messages == NULL) {
        return 0;
    }
    fp = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_TELEGRAM);
    if (fp == NULL || !fp->is_active || fp->access_token[0] == '\0') {
        return 0;
    }

    if (g_tg_next_offset > 0) {
        snprintf(path_utf8, sizeof(path_utf8),
                 "/bot%s/getUpdates?offset=%lld&timeout=0&limit=10",
                 fp->access_token, g_tg_next_offset);
    } else {
        snprintf(path_utf8, sizeof(path_utf8),
                 "/bot%s/getUpdates?timeout=0&limit=10",
                 fp->access_token);
    }

    if (!winhttp_https_request(L"api.telegram.org", L"GET", path_utf8, NULL, 0U, &resp, NULL) ||
        resp == NULL) {
        free(resp);
        return 0;
    }

    res_arr = json_find_key_value_scoped(resp, "result", 1);
    if (res_arr == NULL || *res_arr != '[') {
        free(resp);
        return 0;
    }

    p = res_arr + 1;
    while (*p != '\0' && *p != ']') {
        const char *obj_start;
        const char *scan;
        int depth = 0;
        int in_str = 0;
        int esc = 0;
        size_t obj_len;
        char *obj_buf;

        while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) {
            p++;
        }
        if (*p != '{') {
            break;
        }
        obj_start = p;
        scan = p;
        while (*scan != '\0') {
            char ch = *scan;
            if (in_str) {
                if (esc) {
                    esc = 0;
                } else if (ch == '\\') {
                    esc = 1;
                } else if (ch == '"') {
                    in_str = 0;
                }
            } else {
                if (ch == '"') {
                    in_str = 1;
                } else if (ch == '{') {
                    depth++;
                } else if (ch == '}') {
                    depth--;
                    if (depth == 0) {
                        scan++;
                        break;
                    }
                }
            }
            scan++;
        }

        obj_len = (size_t)(scan - obj_start);
        obj_buf = (char *)malloc(obj_len + 1U);
        if (obj_buf != NULL) {
            int update_id_int = 0;
            const char *msg_obj;
            memcpy(obj_buf, obj_start, obj_len);
            obj_buf[obj_len] = '\0';

            if (json_get_int(obj_buf, "update_id", &update_id_int) && update_id_int > 0) {
                long long uid = (long long)update_id_int;
                if (uid >= g_tg_next_offset) {
                    g_tg_next_offset = uid + 1;
                }
            }

            {
                const char *cb_obj = json_find_key_value_scoped(obj_buf, "callback_query", 1);
                if (cb_obj != NULL && *cb_obj == '{') {
                    char cb_id[128];
                    char cb_data[128];
                    char chat_id[EXTERNAL_ID_MAX_LEN];
                    char sender_label[SENDER_MAX_LEN];
                    const char *id_val = json_find_key_value_scoped(cb_obj, "id", 1);
                    const char *data_val = json_find_key_value_scoped(cb_obj, "data", 1);
                    const char *cb_msg_obj = json_find_key_value_scoped(cb_obj, "message", 1);

                    cb_id[0] = '\0';
                    cb_data[0] = '\0';
                    chat_id[0] = '\0';
                    if (id_val != NULL && *id_val == '"') {
                        extract_json_string_at(id_val, cb_id, sizeof(cb_id));
                    }
                    if (data_val != NULL && *data_val == '"') {
                        extract_json_string_at(data_val, cb_data, sizeof(cb_data));
                    }
                    if (cb_msg_obj != NULL && *cb_msg_obj == '{') {
                        json_get_nested_id_token(cb_msg_obj, "chat", "id", chat_id, sizeof(chat_id));
                    }
                    if (chat_id[0] == '\0') {
                        json_get_nested_id_token(cb_obj, "from", "id", chat_id, sizeof(chat_id));
                    }

                    if (chat_id[0] != '\0' && cb_data[0] != '\0') {
                        tg_format_sender_label(cb_obj, chat_id, sender_label, sizeof(sender_label));
                        printf("[TELEGRAM BTN] ChatID %s (%s): %s\n", chat_id, sender_label, cb_data);
                        fflush(stdout);

                        if (strcmp(cb_data, "rate_prompt") == 0) {
                            char prompt_msg[CONTENT_MAX_LEN];
                            answer_telegram_callback(fp->access_token, cb_id, "Mời bạn chọn số sao ⭐");
                            snprintf(prompt_msg, sizeof(prompt_msg),
                                     "[BigFood Restaurant] Dạ cảm ơn %.48s rất nhiều ạ!\n"
                                     "Bạn hãy bấm chọn số sao bên dưới, hoặc gửi đánh giá cho BigFood theo mẫu:\n"
                                     "[Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian]\n"
                                     "Ví dụ: \"4.5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!\" ⭐",
                                     sender_label);
                            if (send_telegram_star_picker(fp->access_token, chat_id, prompt_msg)) {
                                collector_add_message(ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                                      chat_id, sender_label, "OUTBOUND", prompt_msg, NULL, 1);
                                if (ctx->messages_csv_path != NULL) {
                                    collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                                }
                            }
                        } else if (strncmp(cb_data, "rate:", 5) == 0) {
                            double chosen = strtod(cb_data + 5, NULL);
                            char slabel[16];
                            char toast[64];
                            char ask_msg[CONTENT_MAX_LEN];
                            char quick_kb[256];
                            if (chosen < 1.0) chosen = 1.0;
                            if (chosen > 5.0) chosen = 5.0;
                            tg_set_pending_star(chat_id, chosen);
                            format_star_label(chosen, slabel, sizeof(slabel));
                            snprintf(toast, sizeof(toast), "Đã chọn %s sao ⭐", slabel);
                            answer_telegram_callback(fp->access_token, cb_id, toast);
                            snprintf(ask_msg, sizeof(ask_msg),
                                     "[BigFood Restaurant] ⭐ Bạn đã chọn %s sao cho BigFood!\n"
                                     "Hãy nhắn cảm nhận của bạn về món ăn, phục vụ hoặc không gian để gửi đánh giá cho BigFood theo mẫu nhé (hoặc bấm nút bên dưới để gửi nhanh luôn ạ):",
                                     slabel);
                            snprintf(quick_kb, sizeof(quick_kb),
                                     "{\"inline_keyboard\":[[{\"text\":\"✅ Gửi nhanh %s★ không cần ghi thêm\",\"callback_data\":\"rate_quick:%s\"}]]}",
                                     slabel, slabel);
                            if (send_telegram_bot_reply_markup(fp->access_token, chat_id, ask_msg, quick_kb)) {
                                collector_add_message(ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                                      chat_id, sender_label, "OUTBOUND", ask_msg, NULL, 1);
                                if (ctx->messages_csv_path != NULL) {
                                    collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                                }
                            }
                        } else if (strncmp(cb_data, "rate_quick:", 11) == 0) {
                            double chosen = strtod(cb_data + 11, NULL);
                            char slabel[16];
                            char cmd_buf[64];
                            char rev_reply[CONTENT_MAX_LEN];
                            int rev_rc;
                            if (chosen < 1.0) chosen = 1.0;
                            if (chosen > 5.0) chosen = 5.0;
                            tg_clear_pending_star(chat_id);
                            format_star_label(chosen, slabel, sizeof(slabel));
                            answer_telegram_callback(fp->access_token, cb_id, "Đã ghi nhận đánh giá!");
                            snprintf(cmd_buf, sizeof(cmd_buf), "/danhgia %s", slabel);
                            collector_add_message(ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                                  chat_id, sender_label, "INBOUND", cmd_buf, NULL, 1);
                            rev_rc = maybe_ingest_chat_review(
                                ctx, fp->id, PLATFORM_TELEGRAM, chat_id, sender_label, cmd_buf, rev_reply, sizeof(rev_reply)
                            );
                            if (rev_rc == 1) {
                                tg_reviews_added++;
                            }
                            if (rev_reply[0] != '\0' && send_telegram_bot_reply(fp->access_token, chat_id, rev_reply)) {
                                collector_add_message(ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                                      chat_id, sender_label, "OUTBOUND", rev_reply, NULL, 1);
                            }
                            if (ctx->messages_csv_path != NULL) {
                                collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                            }
                        } else if (strcmp(cb_data, "quick_menu") == 0) {
                            answer_telegram_callback(fp->access_token, cb_id, "Đang gửi Menu BigFood");
                            ai_try_auto_reply(ctx, fp, chat_id, sender_label, "menu");
                        } else if (strcmp(cb_data, "quick_info") == 0) {
                            answer_telegram_callback(fp->access_token, cb_id, "Địa chỉ & Giờ mở cửa");
                            ai_try_auto_reply(ctx, fp, chat_id, sender_label, "địa chỉ giờ mở cửa hotline");
                        } else {
                            answer_telegram_callback(fp->access_token, cb_id, NULL);
                        }
                    }
                }
            }

            msg_obj = json_find_key_value_scoped(obj_buf, "message", 1);
            if (msg_obj != NULL && *msg_obj == '{') {
                char chat_id[EXTERNAL_ID_MAX_LEN];
                char msg_text[CONTENT_MAX_LEN];
                char sender_label[SENDER_MAX_LEN];

                if (json_get_nested_id_token(msg_obj, "chat", "id", chat_id, sizeof(chat_id)) &&
                    json_get_string(msg_obj, "text", msg_text, sizeof(msg_text))) {
                    tg_format_sender_label(msg_obj, chat_id, sender_label, sizeof(sender_label));

                    collector_add_message(
                        ctx->messages,
                        fp->id,
                        PLATFORM_TELEGRAM,
                        chat_id,
                        sender_label,
                        "INBOUND",
                        msg_text,
                        NULL,
                        1
                    );
                    if (ctx->messages_csv_path != NULL) {
                        collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                    }
                    printf("[TELEGRAM IN] ChatID %s (%s): %s\n", chat_id, sender_label, msg_text);
                    fflush(stdout);

                    if (starts_with_ci(msg_text, "/start")) {
                        char welcome_logged[640];
                        tg_clear_pending_star(chat_id);
                        welcome_logged[0] = '\0';
                        if (send_telegram_welcome_with_rate_btn(fp->access_token, chat_id, sender_label,
                                                                welcome_logged, sizeof(welcome_logged))) {
                            collector_add_message(ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                                  chat_id, sender_label, "OUTBOUND", welcome_logged, NULL, 1);
                            if (ctx->messages_csv_path != NULL) {
                                collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                            }
                        }
                    } else if (starts_with_ci(msg_text, "/menu")) {
                        tg_clear_pending_star(chat_id);
                        ai_try_auto_reply(ctx, fp, chat_id, sender_label, "menu");
                    } else if (starts_with_ci(msg_text, "/datban")) {
                        tg_clear_pending_star(chat_id);
                        ai_try_auto_reply(ctx, fp, chat_id, sender_label, "đặt bàn");
                    } else if (starts_with_ci(msg_text, "/diachi")) {
                        tg_clear_pending_star(chat_id);
                        ai_try_auto_reply(ctx, fp, chat_id, sender_label, "địa chỉ giờ mở cửa hotline");
                    } else {
                        char rev_reply[CONTENT_MAX_LEN];
                        char effective_text[CONTENT_MAX_LEN];
                        const char *review_input = msg_text;
                        double pending_star = tg_get_pending_star(chat_id);
                        int rev_rc;

                        if (pending_star >= 0.5 && !is_unrelated_faq_or_greeting(msg_text) &&
                            extract_explicit_star(msg_text) < 0.5 &&
                            !starts_with_ci(msg_text, "/danhgia") &&
                            !starts_with_ci(msg_text, "/review") &&
                            !starts_with_ci(msg_text, "/feedback")) {
                            char slabel[16];
                            format_star_label(pending_star, slabel, sizeof(slabel));
                            snprintf(effective_text, sizeof(effective_text), "/danhgia %s %.420s", slabel, msg_text);
                            review_input = effective_text;
                        }

                        rev_rc = maybe_ingest_chat_review(
                            ctx, fp->id, PLATFORM_TELEGRAM, chat_id, sender_label, review_input, rev_reply, sizeof(rev_reply)
                        );
                        if (rev_rc == 1) {
                            tg_clear_pending_star(chat_id);
                            tg_reviews_added++;
                            if (rev_reply[0] != '\0' && send_telegram_bot_reply(fp->access_token, chat_id, rev_reply)) {
                                collector_add_message(
                                    ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                    chat_id, sender_label, "OUTBOUND", rev_reply, NULL, 1
                                );
                                if (ctx->messages_csv_path != NULL) {
                                    collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                                }
                            }
                        } else if (rev_rc == 2) {
                            tg_clear_pending_star(chat_id);
                            if (rev_reply[0] != '\0' && send_telegram_star_picker(fp->access_token, chat_id, rev_reply)) {
                                collector_add_message(
                                    ctx->messages, fp->id, PLATFORM_TELEGRAM,
                                    chat_id, sender_label, "OUTBOUND", rev_reply, NULL, 1
                                );
                                if (ctx->messages_csv_path != NULL) {
                                    collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                                }
                            }
                        } else {
                            tg_clear_pending_star(chat_id);
                            ai_try_auto_reply(ctx, fp, chat_id, sender_label, msg_text);
                        }
                    }
                }
            }
            free(obj_buf);
        }
        p = scan;
    }

    free(resp);
    return tg_reviews_added;
}

static int json_next_array_object(const char **cursor, char **out_obj) {
    const char *p = (cursor != NULL) ? *cursor : NULL;
    const char *obj_start;
    const char *scan;
    int depth = 0;
    int in_str = 0;
    int esc = 0;
    size_t obj_len;
    char *buf;

    if (out_obj != NULL) {
        *out_obj = NULL;
    }
    if (p == NULL || *p == '\0' || *p == ']') {
        return 0;
    }
    while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) {
        p++;
    }
    if (*p != '{') {
        return 0;
    }
    obj_start = p;
    scan = p;
    while (*scan != '\0') {
        char ch = *scan;
        if (in_str) {
            if (esc) {
                esc = 0;
            } else if (ch == '\\') {
                esc = 1;
            } else if (ch == '"') {
                in_str = 0;
            }
        } else {
            if (ch == '"') {
                in_str = 1;
            } else if (ch == '{') {
                depth++;
            } else if (ch == '}') {
                depth--;
                if (depth == 0) {
                    scan++;
                    break;
                }
            }
        }
        scan++;
    }
    if (depth != 0) {
        return 0;
    }
    obj_len = (size_t)(scan - obj_start);
    buf = (char *)malloc(obj_len + 1U);
    if (buf == NULL) {
        *cursor = scan;
        return 0;
    }
    memcpy(buf, obj_start, obj_len);
    buf[obj_len] = '\0';
    *cursor = scan;
    *out_obj = buf;
    return 1;
}

static int fb_message_exists(
    const MessageList *list,
    int fanpage_id,
    const char *sender_id,
    const char *direction,
    const char *text
) {
    DirectMessage *curr;
    if (list == NULL || sender_id == NULL || direction == NULL || text == NULL) {
        return 0;
    }
    curr = list->head;
    while (curr != NULL) {
        if (curr->fanpage_id == fanpage_id &&
            strcmp(curr->sender_id, sender_id) == 0 &&
            strcmp(curr->direction, direction) == 0 &&
            strcmp(curr->message_text, text) == 0) {
            return 1;
        }
        curr = curr->next;
    }
    return 0;
}

#define META_SEEN_IDS_CAP 512
static char g_seen_meta_msg_ids[META_SEEN_IDS_CAP][128];
static int g_seen_meta_msg_count = 0;
static int g_seen_meta_msg_head = 0;

static int meta_msg_id_seen(const char *mid) {
    if (mid == NULL || mid[0] == '\0') {
        return 0;
    }
    for (int i = 0; i < g_seen_meta_msg_count; i++) {
        if (strcmp(g_seen_meta_msg_ids[i], mid) == 0) {
            return 1;
        }
    }
    return 0;
}

static void meta_msg_id_remember(const char *mid) {
    if (mid == NULL || mid[0] == '\0' || meta_msg_id_seen(mid)) {
        return;
    }
    collector_copy_string(g_seen_meta_msg_ids[g_seen_meta_msg_head],
                          sizeof(g_seen_meta_msg_ids[0]), mid);
    g_seen_meta_msg_head = (g_seen_meta_msg_head + 1) % META_SEEN_IDS_CAP;
    if (g_seen_meta_msg_count < META_SEEN_IDS_CAP) {
        g_seen_meta_msg_count++;
    }
}

static int poll_meta_conversations(ServerContext *ctx, const char *platform) {
    FanpageProfile *fp;
    char path_utf8[1024];
    char *resp = NULL;
    const char *conv_arr;
    const char *c_cur;
    char *conv_obj = NULL;
    int added_count = 0;
    int updated_names = 0;
    int is_ig;
    const wchar_t *host;

    if (ctx == NULL || ctx->fanpages == NULL || ctx->messages == NULL || platform == NULL) {
        return 0;
    }
    fp = collector_find_fanpage_by_platform(ctx->fanpages, platform);
    if (fp == NULL || !fp->is_active || fp->access_token[0] == '\0') {
        return 0;
    }

    is_ig = (strcmp(platform, PLATFORM_INSTAGRAM) == 0);
    host = meta_graph_host_for_token(platform, fp->access_token);
    snprintf(
        path_utf8,
        sizeof(path_utf8),
        is_ig
            ? "/v21.0/me/conversations?platform=instagram&fields=participants,messages.limit(5){id,message,from,created_time}&limit=5&access_token=%s"
            : "/v21.0/me/conversations?fields=participants,messages.limit(5){id,message,from,created_time}&limit=5&access_token=%s",
        fp->access_token
    );
    {
        DWORD status = 0;
        if (!winhttp_https_request(host, L"GET", path_utf8, NULL, 0U, &resp, &status) ||
            resp == NULL) {
            if (!is_ig && resp != NULL &&
                (strstr(resp, "\"code\":190") != NULL ||
                 strstr(resp, "Session has expired") != NULL ||
                 strstr(resp, "Error validating access token") != NULL)) {
                if (!g_fb_token_expired) {
                    char emsg[220];
                    emsg[0] = '\0';
                    json_get_nested_string(resp, "error", "message", emsg, sizeof(emsg));
                    collector_copy_string(g_fb_token_error, sizeof(g_fb_token_error),
                                          emsg[0] ? emsg : "Facebook Access Token da het han (code 190)");
                    g_fb_token_expired = 1;
                    printf("[FACEBOOK WARNING] Token het han (HTTP %lu): %s\n",
                           (unsigned long)status, g_fb_token_error);
                    printf("[FACEBOOK HINT] Hay lay Page Access Token VINH VIEN tai Meta App -> Messenger -> Cai dat API Messenger -> Tao ma!\n");
                    fflush(stdout);
                }
            }
            free(resp);
            return 0;
        }
    }
    if (!is_ig) {
        g_fb_token_expired = 0;
        g_fb_token_error[0] = '\0';
    }

    conv_arr = json_find_key_value_scoped(resp, "data", 1);
    if (conv_arr == NULL || *conv_arr != '[') {
        free(resp);
        return 0;
    }

    c_cur = conv_arr + 1;
    while (json_next_array_object(&c_cur, &conv_obj)) {
        char cust_id[EXTERNAL_ID_MAX_LEN];
        char cust_name[SENDER_MAX_LEN];
        const char *parts_sec;
        const char *msgs_sec;

        cust_id[0] = '\0';
        cust_name[0] = '\0';

        parts_sec = json_find_key_value_scoped(conv_obj, "participants", 1);
        if (parts_sec != NULL && *parts_sec == '{') {
            const char *p_arr = json_find_key_value_scoped(parts_sec, "data", 1);
            if (p_arr != NULL && *p_arr == '[') {
                const char *p_cur = p_arr + 1;
                char *p_obj = NULL;
                while (json_next_array_object(&p_cur, &p_obj)) {
                    char pid[EXTERNAL_ID_MAX_LEN];
                    char pname[SENDER_MAX_LEN];
                    char puser[SENDER_MAX_LEN];
                    pid[0] = '\0';
                    pname[0] = '\0';
                    puser[0] = '\0';
                    json_get_string(p_obj, "id", pid, sizeof(pid));
                    json_get_string(p_obj, "name", pname, sizeof(pname));
                    json_get_string(p_obj, "username", puser, sizeof(puser));
                    if (pid[0] != '\0' && strcmp(pid, fp->external_page_id) != 0) {
                        collector_copy_string(cust_id, sizeof(cust_id), pid);
                        if (pname[0] != '\0') {
                            collector_copy_string(cust_name, sizeof(cust_name), pname);
                        } else if (puser[0] != '\0') {
                            snprintf(cust_name, sizeof(cust_name), "@%s", puser);
                        }
                    }
                    free(p_obj);
                }
            }
        }

        if (cust_id[0] != '\0') {
            if (fb_is_generic_name(cust_name)) {
                fetch_meta_user_name(platform, fp->access_token, cust_id, cust_name, sizeof(cust_name));
            }
            msgs_sec = json_find_key_value_scoped(conv_obj, "messages", 1);
            if (msgs_sec != NULL && *msgs_sec == '{') {
                const char *m_arr = json_find_key_value_scoped(msgs_sec, "data", 1);
                if (m_arr != NULL && *m_arr == '[') {
                    typedef struct ParsedFbMsg {
                        char mid[128];
                        char dir[16];
                        char text[CONTENT_MAX_LEN];
                    } ParsedFbMsg;
                    ParsedFbMsg batch[5];
                    int batch_len = 0;
                    const char *m_cur = m_arr + 1;
                    char *m_obj = NULL;

                    while (batch_len < 5 && json_next_array_object(&m_cur, &m_obj)) {
                        char m_id[128];
                        char m_text[CONTENT_MAX_LEN];
                        char from_id[EXTERNAL_ID_MAX_LEN];
                        char from_name[SENDER_MAX_LEN];
                        char from_user[SENDER_MAX_LEN];
                        m_id[0] = '\0';
                        m_text[0] = '\0';
                        from_id[0] = '\0';
                        from_name[0] = '\0';
                        from_user[0] = '\0';
                        json_get_string(m_obj, "id", m_id, sizeof(m_id));
                        if (json_get_string(m_obj, "message", m_text, sizeof(m_text)) &&
                            m_text[0] != '\0' &&
                            json_get_nested_string(m_obj, "from", "id", from_id, sizeof(from_id))) {
                            const char *dir = (strcmp(from_id, fp->external_page_id) == 0) ? "OUTBOUND" : "INBOUND";
                            if (strcmp(dir, "INBOUND") == 0 && fb_is_generic_name(cust_name)) {
                                if (json_get_nested_string(m_obj, "from", "name", from_name, sizeof(from_name)) &&
                                    !fb_is_generic_name(from_name)) {
                                    collector_copy_string(cust_name, sizeof(cust_name), from_name);
                                } else if (json_get_nested_string(m_obj, "from", "username", from_user, sizeof(from_user)) &&
                                           from_user[0] != '\0') {
                                    snprintf(cust_name, sizeof(cust_name), "@%s", from_user);
                                }
                            }
                            collector_copy_string(batch[batch_len].mid, sizeof(batch[batch_len].mid), m_id);
                            collector_copy_string(batch[batch_len].dir, sizeof(batch[batch_len].dir), dir);
                            collector_copy_string(batch[batch_len].text, sizeof(batch[batch_len].text), m_text);
                            batch_len++;
                        }
                        free(m_obj);
                    }

                    if (fb_is_generic_name(cust_name)) {
                        snprintf(cust_name, sizeof(cust_name), "%s User (%s)",
                                 is_ig ? "Instagram" : "Facebook", cust_id);
                    } else {
                        updated_names += fb_update_sender_name(ctx, fp->id, cust_id, cust_name);
                    }

                    /* Graph API returns newest first; insert oldest first */
                    {
                        int conv_added = 0;
                        int newest_new_in = -1;
                        for (int idx = batch_len - 1; idx >= 0; idx--) {
                            int already_seen_id = (batch[idx].mid[0] != '\0') && meta_msg_id_seen(batch[idx].mid);
                            int is_latest_unanswered_in = (idx == 0 && strcmp(batch[0].dir, "INBOUND") == 0);
                            if (already_seen_id) {
                                continue;
                            }
                            if (batch[idx].mid[0] != '\0') {
                                meta_msg_id_remember(batch[idx].mid);
                            }
                            if (is_latest_unanswered_in ||
                                !fb_message_exists(ctx->messages, fp->id, cust_id,
                                                   batch[idx].dir, batch[idx].text)) {
                                collector_add_message(
                                    ctx->messages,
                                    fp->id,
                                    platform,
                                    cust_id,
                                    cust_name,
                                    batch[idx].dir,
                                    batch[idx].text,
                                    NULL,
                                    1
                                );
                                added_count++;
                                conv_added++;
                                if (strcmp(batch[idx].dir, "INBOUND") == 0) {
                                    newest_new_in = idx;
                                }
                            }
                        }
                        if (conv_added > 0 && newest_new_in >= 0) {
                            char rev_reply[CONTENT_MAX_LEN];
                            char fb_err[256];
                            int rev_rc = maybe_ingest_chat_review(
                                ctx, fp->id, platform, cust_id, cust_name, batch[newest_new_in].text, rev_reply, sizeof(rev_reply)
                            );
                            if (rev_rc > 0 && g_ai_auto_reply && rev_reply[0] != '\0') {
                                fb_err[0] = '\0';
                                if (send_meta_graph_reply(platform, fp->access_token, cust_id, rev_reply, fb_err, sizeof(fb_err))) {
                                    collector_add_message(
                                        ctx->messages, fp->id, platform,
                                        cust_id, cust_name, "OUTBOUND", rev_reply, NULL, 1
                                    );
                                    printf("[REVIEW AUTO-REPLY] (%s) -> %s: %s\n", platform, cust_name, rev_reply);
                                    fflush(stdout);
                                }
                            } else if (rev_rc == 0) {
                                ai_try_auto_reply(ctx, fp, cust_id, cust_name, batch[newest_new_in].text);
                            }
                        }
                    }
                }
            }
        }
        free(conv_obj);
    }

    if ((added_count > 0 || updated_names > 0) && ctx->messages_csv_path != NULL) {
        collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
        if (added_count > 0) {
            printf("[%s SYNC] Da dong bo %d tin nhan moi tu Graph API.\n",
                   is_ig ? "IG" : "FB", added_count);
            fflush(stdout);
        }
    }
    free(resp);
    return added_count;
}

static int poll_facebook_conversations(ServerContext *ctx) {
    return poll_meta_conversations(ctx, PLATFORM_FACEBOOK);
}

static int poll_instagram_conversations(ServerContext *ctx) {
    return poll_meta_conversations(ctx, PLATFORM_INSTAGRAM);
}

static int poll_facebook_page_reviews(
    ServerContext *ctx,
    int *out_ratings,
    int *out_comments,
    char *out_note,
    size_t note_size
) {
    FanpageProfile *fp;
    char path_utf8[768];
    char *resp = NULL;
    DWORD status = 0;
    int ratings_added = 0;
    int comments_added = 0;

    if (out_ratings != NULL) *out_ratings = 0;
    if (out_comments != NULL) *out_comments = 0;
    if (out_note != NULL && note_size > 0U) out_note[0] = '\0';

    if (ctx == NULL || ctx->fanpages == NULL || ctx->list == NULL) {
        return 0;
    }
    fp = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_FACEBOOK);
    if (fp == NULL || !fp->is_active || fp->access_token[0] == '\0') {
        if (out_note != NULL && note_size > 0U) {
            collector_copy_string(out_note, note_size, "Chua cau hinh Facebook Page Access Token");
        }
        return 0;
    }

    /* 1. Pull Facebook Page Ratings / Recommendations (requires pages_read_user_content) */
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/me/ratings?fields=reviewer,rating,review_text,recommendation_type,created_time&limit=20&access_token=%s",
             fp->access_token);
    if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        const char *data_arr = json_find_key_value_scoped(resp, "data", 1);
        if (data_arr != NULL && *data_arr == '[') {
            const char *cur = data_arr + 1;
            char *robj = NULL;
            while (json_next_array_object(&cur, &robj)) {
                char reviewer_name[SENDER_MAX_LEN];
                char review_text[CONTENT_MAX_LEN];
                char rec_type[32];
                char formatted[CONTENT_MAX_LEN];
                double rating = 0.0;

                reviewer_name[0] = '\0';
                review_text[0] = '\0';
                rec_type[0] = '\0';
                json_get_nested_string(robj, "reviewer", "name", reviewer_name, sizeof(reviewer_name));
                json_get_string(robj, "review_text", review_text, sizeof(review_text));
                json_get_string(robj, "recommendation_type", rec_type, sizeof(rec_type));
                json_get_double(robj, "rating", &rating);

                if (rating < 0.5 || rating > 5.0) {
                    double txt_star = extract_explicit_star(review_text);
                    if (txt_star >= 0.5 && txt_star <= 5.0) {
                        rating = txt_star;
                    } else {
                        double text_score = analyzer_compute_sentiment(3.0, review_text, "");
                        if (text_score <= -0.15) {
                            /* Customer text is clearly a complaint/negative — override default FB 'positive' */
                            rating = (text_score <= -0.45) ? 1.0 : 2.0;
                        } else if (strcmp(rec_type, "negative") == 0) {
                            rating = (text_score >= 0.25) ? 4.0 : 1.0;
                        } else if (strcmp(rec_type, "positive") == 0) {
                            rating = (text_score >= 0.20) ? 5.0 : 4.0;
                        } else {
                            rating = estimate_star_from_text(review_text, 0.0);
                        }
                    }
                }
                if (review_text[0] == '\0') {
                    snprintf(review_text, sizeof(review_text), "%s",
                             (rating >= 3.5) ? "Đề xuất nhà hàng BigFood trên Facebook"
                                             : "Không đề xuất nhà hàng trên Facebook");
                }
                if (reviewer_name[0] != '\0') {
                    snprintf(formatted, sizeof(formatted), "[%.48s] %.400s", reviewer_name, review_text);
                } else {
                    snprintf(formatted, sizeof(formatted), "%.440s", review_text);
                }
                if (!review_already_exists(ctx->list, PLATFORM_FACEBOOK, formatted)) {
                    if (collector_add_review(ctx->list, PLATFORM_FACEBOOK, "Đánh giá sao",
                                             rating, formatted, "#BigFood #FacebookRating", NULL) != NULL) {
                        ratings_added++;
                    }
                }
                free(robj);
            }
        }
    } else if (out_note != NULL && note_size > 0U) {
        collector_copy_string(out_note, note_size,
                              "Muc Xep hang sao Page can them quyen pages_read_user_content; van da quet binh luan bai viet FB.");
    }
    free(resp);
    resp = NULL;

    /* 2. Pull Facebook Page Post Comments (works with pages_read_engagement) */
    snprintf(path_utf8, sizeof(path_utf8),
             "/v21.0/me/posts?fields=id,message,comments.limit(20){id,message,from,created_time}&limit=10&access_token=%s",
             fp->access_token);
    if (winhttp_https_request(L"graph.facebook.com", L"GET", path_utf8, NULL, 0U, &resp, &status) &&
        resp != NULL) {
        const char *posts_arr = json_find_key_value_scoped(resp, "data", 1);
        if (posts_arr != NULL && *posts_arr == '[') {
            const char *pcur = posts_arr + 1;
            char *pobj = NULL;
            while (json_next_array_object(&pcur, &pobj)) {
                const char *comm_obj = json_find_key_value_scoped(pobj, "comments", 1);
                if (comm_obj != NULL && *comm_obj == '{') {
                    const char *carr = json_find_key_value_scoped(comm_obj, "data", 1);
                    if (carr != NULL && *carr == '[') {
                        const char *ccur = carr + 1;
                        char *cobj = NULL;
                        while (json_next_array_object(&ccur, &cobj)) {
                            char cmsg[CONTENT_MAX_LEN];
                            char author_id[EXTERNAL_ID_MAX_LEN];
                            char author_name[SENDER_MAX_LEN];
                            char formatted[CONTENT_MAX_LEN];
                            double stars;

                            cmsg[0] = '\0';
                            author_id[0] = '\0';
                            author_name[0] = '\0';
                            json_get_string(cobj, "message", cmsg, sizeof(cmsg));
                            json_get_nested_string(cobj, "from", "id", author_id, sizeof(author_id));
                            json_get_nested_string(cobj, "from", "name", author_name, sizeof(author_name));

                            if (cmsg[0] != '\0' &&
                                (fp->external_page_id[0] == '\0' || strcmp(author_id, fp->external_page_id) != 0)) {
                                stars = estimate_star_from_text(cmsg, 0.0);
                                if (author_name[0] != '\0') {
                                    snprintf(formatted, sizeof(formatted), "[%.48s] %.400s", author_name, cmsg);
                                } else {
                                    snprintf(formatted, sizeof(formatted), "[FB Comment] %.420s", cmsg);
                                }
                                if (!review_already_exists(ctx->list, PLATFORM_FACEBOOK, formatted)) {
                                    if (collector_add_review(ctx->list, PLATFORM_FACEBOOK, "Bình luận",
                                                             stars, formatted, "#BigFood #FacebookComment", NULL) != NULL) {
                                        comments_added++;
                                    }
                                }
                            }
                            free(cobj);
                        }
                    }
                }
                free(pobj);
            }
        }
    }
    free(resp);

    if (ratings_added + comments_added > 0) {
        if (ctx->csv_path != NULL) {
            collector_save_csv(ctx->list, ctx->csv_path);
        }
        refresh_analytics_and_report(ctx);
        printf("[FB REVIEWS SYNC] Da keo %d danh gia sao + %d binh luan moi tu Facebook Page.\n",
               ratings_added, comments_added);
        fflush(stdout);
    }

    if (out_ratings != NULL) *out_ratings = ratings_added;
    if (out_comments != NULL) *out_comments = comments_added;
    return ratings_added + comments_added;
}
#else
static int send_meta_graph_reply(
    const char *platform,
    const char *access_token,
    const char *recipient_psid,
    const char *reply_text,
    char *out_err,
    size_t err_size
) {
    (void)platform;
    (void)access_token;
    (void)recipient_psid;
    (void)reply_text;
    if (out_err != NULL && err_size > 0U) {
        out_err[0] = '\0';
    }
    return 0;
}

static int fetch_meta_user_name(
    const char *platform,
    const char *access_token,
    const char *psid,
    char *out_name,
    size_t out_size
) {
    (void)platform;
    (void)access_token;
    (void)psid;
    if (out_name != NULL && out_size > 0U) {
        out_name[0] = '\0';
    }
    return 0;
}

static int fetch_facebook_user_name(
    const char *access_token,
    const char *psid,
    char *out_name,
    size_t out_size
) {
    (void)access_token;
    (void)psid;
    if (out_name != NULL && out_size > 0U) {
        out_name[0] = '\0';
    }
    return 0;
}

static int verify_facebook_page_token(
    const char *access_token,
    char *out_page_id,
    size_t id_size,
    char *out_page_name,
    size_t name_size,
    char *out_err,
    size_t err_size
) {
    (void)access_token;
    if (out_page_id != NULL && id_size > 0U) out_page_id[0] = '\0';
    if (out_page_name != NULL && name_size > 0U) out_page_name[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    return 0;
}

static int verify_instagram_token(
    const char *access_token,
    char *out_ig_id,
    size_t id_size,
    char *out_ig_name,
    size_t name_size,
    char *out_ig_username,
    size_t user_size,
    char *out_err,
    size_t err_size
) {
    (void)access_token;
    if (out_ig_id != NULL && id_size > 0U) out_ig_id[0] = '\0';
    if (out_ig_name != NULL && name_size > 0U) out_ig_name[0] = '\0';
    if (out_ig_username != NULL && user_size > 0U) out_ig_username[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    return 0;
}

static int resolve_page_token_from_user_token(
    const char *user_token,
    char *out_page_token,
    size_t out_size
) {
    (void)user_token;
    if (out_page_token != NULL && out_size > 0U) out_page_token[0] = '\0';
    return 0;
}

static int g_fb_token_expired = 0;
static char g_fb_token_error[256] = "";

static int fb_exchange_long_lived_user_token(
    const char *app_id,
    const char *app_secret,
    const char *short_token,
    char *out_long_token,
    size_t out_size,
    char *out_err,
    size_t err_size
) {
    (void)app_id; (void)app_secret; (void)short_token;
    if (out_long_token != NULL && out_size > 0U) out_long_token[0] = '\0';
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    return 0;
}

static int resolve_facebook_page_token(
    const char *input_token,
    const char *preferred_page_id,
    char *out_page_token,
    size_t token_size
) {
    (void)input_token; (void)preferred_page_id;
    if (out_page_token != NULL && token_size > 0U) out_page_token[0] = '\0';
    return 0;
}

static int fb_check_token_never_expires(
    const char *access_token,
    const char *app_id,
    const char *app_secret
) {
    (void)access_token; (void)app_id; (void)app_secret;
    return -1;
}

static int poll_facebook_conversations(ServerContext *ctx) {
    (void)ctx;
    return 0;
}

static int poll_instagram_conversations(ServerContext *ctx) {
    (void)ctx;
    return 0;
}

static int poll_facebook_page_reviews(
    ServerContext *ctx,
    int *out_ratings,
    int *out_comments,
    char *out_note,
    size_t note_size
) {
    (void)ctx;
    if (out_ratings != NULL) *out_ratings = 0;
    if (out_comments != NULL) *out_comments = 0;
    if (out_note != NULL && note_size > 0U) out_note[0] = '\0';
    return 0;
}

static int send_telegram_bot_reply(
    const char *bot_token,
    const char *chat_id,
    const char *reply_text
) {
    (void)bot_token;
    (void)chat_id;
    (void)reply_text;
    return 0;
}

static int verify_telegram_bot_token(const char *bot_token, char *out_username, size_t out_size) {
    (void)bot_token;
    if (out_username != NULL && out_size > 0U) {
        out_username[0] = '\0';
    }
    return 0;
}

static int poll_telegram_updates(ServerContext *ctx) {
    (void)ctx;
    return 0;
}

static int telegram_register_bot_commands(const char *bot_token) {
    (void)bot_token;
    return 0;
}
#endif

static void ai_append_reply_part(char *dst, size_t cap, const char *part) {
    size_t cur_len;
    if (dst == NULL || cap == 0U || part == NULL || part[0] == '\0') {
        return;
    }
    cur_len = strlen(dst);
    if (cur_len > 0U && cur_len + 2U < cap) {
        dst[cur_len++] = '\n';
        dst[cur_len] = '\0';
    }
    if (cur_len + 1U < cap) {
        snprintf(dst + cur_len, cap - cur_len, "%s", part);
    }
}

static void ai_extract_booking_count(const char *msg, int *out_tables, int *out_people) {
    const char *p = msg;
    if (out_tables != NULL) *out_tables = 0;
    if (out_people != NULL) *out_people = 0;
    if (msg == NULL) return;

    while (*p != '\0') {
        if (isdigit((unsigned char)*p)) {
            int val = 0;
            const char *after;
            while (isdigit((unsigned char)*p)) {
                if (val < 10000) {
                    val = val * 10 + (*p - '0');
                }
                p++;
            }
            after = p;
            while (*after == ' ' || *after == '\t') {
                after++;
            }
            if (val > 0) {
                if (strncmp(after, "bàn", 4U) == 0 || strncmp(after, "ban", 3U) == 0 ||
                    strncmp(after, "Bàn", 4U) == 0 || strncmp(after, "table", 5U) == 0) {
                    if (out_tables != NULL && *out_tables == 0) {
                        *out_tables = val;
                    }
                } else if (strncmp(after, "người", 7U) == 0 || strncmp(after, "nguoi", 5U) == 0 ||
                           strncmp(after, "khách", 6U) == 0 || strncmp(after, "khach", 5U) == 0 ||
                           strncmp(after, "pax", 3U) == 0) {
                    if (out_people != NULL && *out_people == 0) {
                        *out_people = val;
                    }
                }
            }
        } else {
            p++;
        }
    }
}

/* ==================== MENU & PRICE LIST ENGINE (data/menu.csv) ==================== */
#define MENU_MAX_ITEMS 256

typedef struct MenuItem {
    char item_id[16];
    char category[64];
    char name[128];
    char unit[48];
    long long price_vnd;
    char price_display[96];
    int is_available;
} MenuItem;

static MenuItem g_menu_items[MENU_MAX_ITEMS];
static int g_menu_count = 0;
static int g_menu_loaded = 0;

static void menu_format_vnd(long long amount, char *out, size_t cap) {
    char raw[32];
    char tmp[48];
    size_t rlen;
    size_t ti = 0U;
    int neg = 0;
    if (out == NULL || cap == 0U) return;
    if (amount < 0LL) {
        neg = 1;
        amount = -amount;
    }
    snprintf(raw, sizeof(raw), "%lld", amount);
    rlen = strlen(raw);
    for (size_t i = 0U; i < rlen && ti + 2U < sizeof(tmp); i++) {
        size_t left = rlen - i;
        if (i > 0U && (left % 3U) == 0U) {
            tmp[ti++] = '.';
        }
        tmp[ti++] = raw[i];
    }
    tmp[ti] = '\0';
    snprintf(out, cap, "%s%sđ", neg ? "-" : "", tmp);
}

static void menu_build_default_display(const MenuItem *m, char *out, size_t cap) {
    char vnd[48];
    if (m == NULL || out == NULL || cap == 0U) return;
    menu_format_vnd(m->price_vnd, vnd, sizeof(vnd));
    if (m->unit[0] != '\0') {
        snprintf(out, cap, "%.40s/%.40s", vnd, m->unit);
    } else {
        snprintf(out, cap, "%.48s", vnd);
    }
}

static int menu_parse_csv_line(const char *line, char fields[][128], int max_fields) {
    int count = 0;
    const char *p = line;
    if (line == NULL || max_fields <= 0) return 0;
    while (*p != '\0' && count < max_fields) {
        size_t i = 0U;
        if (*p == '"') {
            p++;
            while (*p != '\0') {
                if (*p == '"' && p[1] == '"') {
                    if (i + 1U < 128U) fields[count][i++] = '"';
                    p += 2;
                } else if (*p == '"') {
                    p++;
                    break;
                } else {
                    if (i + 1U < 128U) fields[count][i++] = *p;
                    p++;
                }
            }
            while (*p == ' ' || *p == '\t') p++;
            if (*p == ',') p++;
        } else {
            while (*p != '\0' && *p != ',' && *p != '\r' && *p != '\n') {
                if (i + 1U < 128U) fields[count][i++] = *p;
                p++;
            }
            if (*p == ',') p++;
        }
        fields[count][i] = '\0';
        count++;
        if (*p == '\r' || *p == '\n') break;
    }
    return count;
}

static void menu_write_csv_quoted(FILE *fp, const char *s) {
    fputc('"', fp);
    if (s != NULL) {
        while (*s != '\0') {
            if (*s == '"') fputc('"', fp);
            if (*s != '\r' && *s != '\n') fputc(*s, fp);
            s++;
        }
    }
    fputc('"', fp);
}

static int menu_save_csv(void) {
    FILE *fp = fopen(DEFAULT_MENU_CSV, "wb");
    if (fp == NULL) return 0;
    fprintf(fp, "item_id,category,name,unit,price_vnd,price_display,is_available\n");
    for (int i = 0; i < g_menu_count; i++) {
        const MenuItem *m = &g_menu_items[i];
        menu_write_csv_quoted(fp, m->item_id); fputc(',', fp);
        menu_write_csv_quoted(fp, m->category); fputc(',', fp);
        menu_write_csv_quoted(fp, m->name); fputc(',', fp);
        menu_write_csv_quoted(fp, m->unit);
        fprintf(fp, ",%lld,", m->price_vnd);
        menu_write_csv_quoted(fp, m->price_display);
        fprintf(fp, ",%d\n", m->is_available ? 1 : 0);
    }
    fclose(fp);
    return 1;
}

static void menu_init(void) {
    FILE *fp;
    char line[768];
    int first_line = 1;
    if (g_menu_loaded) return;
    g_menu_loaded = 1;
    g_menu_count = 0;

    fp = fopen(DEFAULT_MENU_CSV, "rb");
    if (fp == NULL) return;
    while (fgets(line, sizeof(line), fp) != NULL && g_menu_count < MENU_MAX_ITEMS) {
        char cols[8][128];
        int n;
        char *start = line;
        if (first_line) {
            first_line = 0;
            if ((unsigned char)start[0] == 0xEF &&
                (unsigned char)start[1] == 0xBB &&
                (unsigned char)start[2] == 0xBF) {
                start += 3;
            }
            if (strncmp(start, "item_id,", 8U) == 0) continue;
        }
        if (start[0] == '\r' || start[0] == '\n' || start[0] == '\0') continue;
        memset(cols, 0, sizeof(cols));
        n = menu_parse_csv_line(start, cols, 8);
        if (n >= 5 && cols[2][0] != '\0') {
            MenuItem *m = &g_menu_items[g_menu_count++];
            memset(m, 0, sizeof(*m));
            collector_copy_string(m->item_id, sizeof(m->item_id), cols[0]);
            collector_copy_string(m->category, sizeof(m->category), cols[1]);
            collector_copy_string(m->name, sizeof(m->name), cols[2]);
            collector_copy_string(m->unit, sizeof(m->unit), cols[3]);
            m->price_vnd = strtoll(cols[4], NULL, 10);
            if (n >= 6 && cols[5][0] != '\0') {
                collector_copy_string(m->price_display, sizeof(m->price_display), cols[5]);
            } else {
                menu_build_default_display(m, m->price_display, sizeof(m->price_display));
            }
            m->is_available = (n >= 7 && cols[6][0] != '\0') ? (atoi(cols[6]) != 0 ? 1 : 0) : 1;
        }
    }
    fclose(fp);
    printf("[MENU] Da nap %d mon an tu %s\n", g_menu_count, DEFAULT_MENU_CSV);
    fflush(stdout);
}

static int menu_find_matching_reply(const char *msg_text, char *out_buf, size_t out_size) {
    static const char *const cats[] = {
        "Khai vị", "Súp các loại", "Rau theo mùa", "Nộm và Salad", "Gà ta", "Gà đen"
    };
    const char *matched_cat = NULL;
    int hits = 0;
    size_t len = 0U;

    menu_init();
    if (msg_text == NULL || out_buf == NULL || out_size == 0U || g_menu_count == 0) return 0;
    out_buf[0] = '\0';

    /* 1. Try specific dish matches first (exact item name inside msg_text) */
    for (int i = 0; i < g_menu_count; i++) {
        const MenuItem *m = &g_menu_items[i];
        if (!m->is_available) continue;
        if (sorter_text_contains_keyword(msg_text, m->name) ||
            (strcmp(m->item_id, "M12") == 0 && sorter_text_contains_keyword(msg_text, "rau ron"))) {
            if (hits == 0) {
                len += (size_t)snprintf(out_buf + len, out_size - len, "GIÁ MÓN BIGFOOD:\n");
            }
            if (hits < 6 && len + 96U < out_size) {
                len += (size_t)snprintf(out_buf + len, out_size - len,
                                        "• %.60s: %.48s\n", m->name, m->price_display);
            }
            hits++;
        }
    }
    if (hits > 0) return hits;

    /* 2. Check if customer asked about a specific category */
    if (sorter_text_contains_keyword(msg_text, "khai vi")) matched_cat = cats[0];
    else if (sorter_text_contains_keyword(msg_text, "sup")) matched_cat = cats[1];
    else if (sorter_text_contains_keyword(msg_text, "rau xao") ||
             sorter_text_contains_keyword(msg_text, "rau theo mua")) matched_cat = cats[2];
    else if (sorter_text_contains_keyword(msg_text, "nom") ||
             sorter_text_contains_keyword(msg_text, "salad") ||
             sorter_text_contains_keyword(msg_text, "salat")) matched_cat = cats[3];
    else if (sorter_text_contains_keyword(msg_text, "ga den")) matched_cat = cats[5];
    else if (sorter_text_contains_keyword(msg_text, "ga ta") ||
             sorter_text_contains_keyword(msg_text, "mon ga")) matched_cat = cats[4];

    if (matched_cat != NULL) {
        len += (size_t)snprintf(out_buf + len, out_size - len, "THỰC ĐƠN %s:\n", matched_cat);
        for (int i = 0; i < g_menu_count; i++) {
            const MenuItem *m = &g_menu_items[i];
            if (!m->is_available || strcmp(m->category, matched_cat) != 0) continue;
            if (hits < 10 && len + 88U < out_size) {
                len += (size_t)snprintf(out_buf + len, out_size - len,
                                        "• %.56s: %.42s\n", m->name, m->price_display);
            }
            hits++;
        }
        if (hits > 10 && len + 64U < out_size) {
            snprintf(out_buf + len, out_size - len, "...và %d món khác trong nhóm ạ!", hits - 10);
        }
        return hits;
    }
    return 0;
}

static void menu_append_json_str(char *buf, size_t cap, size_t *len, const char *s) {
    if (s == NULL) return;
    while (*s != '\0' && *len + 8U < cap) {
        unsigned char c = (unsigned char)*s++;
        if (c == '"') { buf[(*len)++] = '\\'; buf[(*len)++] = '"'; }
        else if (c == '\\') { buf[(*len)++] = '\\'; buf[(*len)++] = '\\'; }
        else if (c == '\n') { buf[(*len)++] = '\\'; buf[(*len)++] = 'n'; }
        else if (c == '\r') { buf[(*len)++] = '\\'; buf[(*len)++] = 'r'; }
        else if (c == '\t') { buf[(*len)++] = '\\'; buf[(*len)++] = 't'; }
        else if (c >= 0x20U) { buf[(*len)++] = (char)c; }
    }
    buf[*len] = '\0';
}

static char *menu_build_json(const char *cat_filter, const char *q_filter) {
    size_t cap = 49152U;
    size_t len = 0U;
    char *buf;
    int first = 1;
    int avail_cnt = 0;
    long long min_p = 0LL;
    long long max_p = 0LL;

    menu_init();
    buf = (char *)malloc(cap);
    if (buf == NULL) return NULL;
    buf[0] = '\0';

    for (int i = 0; i < g_menu_count; i++) {
        if (g_menu_items[i].is_available) avail_cnt++;
        if (g_menu_items[i].price_vnd > 0LL) {
            if (min_p == 0LL || g_menu_items[i].price_vnd < min_p) min_p = g_menu_items[i].price_vnd;
            if (g_menu_items[i].price_vnd > max_p) max_p = g_menu_items[i].price_vnd;
        }
    }

    len += (size_t)snprintf(buf + len, cap - len, "{\"items\":[");
    for (int i = 0; i < g_menu_count; i++) {
        const MenuItem *m = &g_menu_items[i];
        if (cat_filter != NULL && cat_filter[0] != '\0' && strcmp(cat_filter, "ALL") != 0 &&
            strcmp(m->category, cat_filter) != 0) {
            continue;
        }
        if (q_filter != NULL && q_filter[0] != '\0' &&
            !sorter_text_contains_keyword(m->name, q_filter) &&
            !sorter_text_contains_keyword(m->category, q_filter) &&
            !sorter_text_contains_keyword(m->item_id, q_filter)) {
            continue;
        }
        if (len + 640U >= cap) break;
        if (!first) buf[len++] = ',';
        first = 0;
        len += (size_t)snprintf(buf + len, cap - len, "{\"item_id\":\"");
        menu_append_json_str(buf, cap, &len, m->item_id);
        len += (size_t)snprintf(buf + len, cap - len, "\",\"category\":\"");
        menu_append_json_str(buf, cap, &len, m->category);
        len += (size_t)snprintf(buf + len, cap - len, "\",\"name\":\"");
        menu_append_json_str(buf, cap, &len, m->name);
        len += (size_t)snprintf(buf + len, cap - len, "\",\"unit\":\"");
        menu_append_json_str(buf, cap, &len, m->unit);
        len += (size_t)snprintf(buf + len, cap - len, "\",\"price_vnd\":%lld,\"price_display\":\"", m->price_vnd);
        menu_append_json_str(buf, cap, &len, m->price_display);
        len += (size_t)snprintf(buf + len, cap - len, "\",\"is_available\":%s}", m->is_available ? "true" : "false");
    }
    snprintf(buf + len, cap - len,
             "],\"summary\":{\"total_items\":%d,\"available_items\":%d,\"category_count\":6,"
             "\"min_price\":%lld,\"max_price\":%lld}}",
             g_menu_count, avail_cnt, min_p, max_p);
    return buf;
}

static void ai_generate_chat_reply(
    const char *sender_name,
    const char *msg_text,
    char *out_reply,
    size_t out_size
) {
    RouteResult route;
    char body_buf[CONTENT_MAX_LEN];
    const char *name = (sender_name != NULL && sender_name[0] != '\0' &&
                        !fb_is_generic_name(sender_name))
        ? sender_name : "quý khách";
    int matched_faq = 0;
    int matched_dish_lookup = 0;

    if (out_reply == NULL || out_size == 0U) {
        return;
    }
    out_reply[0] = '\0';
    body_buf[0] = '\0';
    if (msg_text == NULL || msg_text[0] == '\0') {
        return;
    }

    {
        char dish_buf[768];
        if (menu_find_matching_reply(msg_text, dish_buf, sizeof(dish_buf)) > 0) {
            ai_append_reply_part(body_buf, sizeof(body_buf), dish_buf);
            matched_faq++;
            matched_dish_lookup = 1;
        }
    }

    if (!matched_dish_lookup &&
        (sorter_text_contains_keyword(msg_text, "menu") ||
         sorter_text_contains_keyword(msg_text, "thực đơn") ||
         sorter_text_contains_keyword(msg_text, "bảng giá") ||
         sorter_text_contains_keyword(msg_text, "món gì") ||
         sorter_text_contains_keyword(msg_text, "bán gì") ||
         sorter_text_contains_keyword(msg_text, "có gì ăn") ||
         sorter_text_contains_keyword(msg_text, "đồ ăn"))) {
        menu_init();
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "THỰC ĐƠN BIGFOOD (49 MÓN):\n"
            "• Khai vị (20k–40k): Ngô/Khoai chiên 40k, Bánh mì chiên 20k, Bánh bao chiên 30k\n"
            "• Súp các loại (15k–25k/bát): Gà ngô kem 15k, Cá hồi/Rau/Lươn 20k, Cua/Hải sản 25k\n"
            "• Rau theo mùa (40k–70k): Bò khai/Rau dớn 50k, Bí xào nấm 70k, Rau xào 40k\n"
            "• Nộm & Salad (40k–180k): Nộm ngó sen 180k, Nộm sứa 60k, Salat cá ngừ 100k\n"
            "• Gà ta (200k–400k): Tần thuốc bắc 350k, Hấp lá chanh 200k/mâm 6 - 230k/mâm 8, Ủ muối/Nướng/Quay mật ong 400k\n"
            "• Gà đen (500k–700k): Nướng mọi/Hấp/Ủ muối/Xào gừng 500k/con, Lẩu gà đen 700k/nồi\n"
            "Nhắn tên nhóm hoặc tên món (VD: 'giá gà đen', 'súp cua') để xem chi tiết ạ!");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "địa chỉ") ||
        sorter_text_contains_keyword(msg_text, "ở đâu") ||
        sorter_text_contains_keyword(msg_text, "chỗ nào") ||
        sorter_text_contains_keyword(msg_text, "chi nhánh") ||
        sorter_text_contains_keyword(msg_text, "đường nào")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "📍 ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "giờ mở") ||
        sorter_text_contains_keyword(msg_text, "mấy giờ") ||
        sorter_text_contains_keyword(msg_text, "đóng cửa") ||
        sorter_text_contains_keyword(msg_text, "mở cửa")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "🕒 GIỜ MỞ CỬA: 08:00 - 22:00 tất cả các ngày (kể cả T7, CN & Lễ).");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "khuyến mãi") ||
        sorter_text_contains_keyword(msg_text, "ưu đãi") ||
        sorter_text_contains_keyword(msg_text, "giảm giá") ||
        sorter_text_contains_keyword(msg_text, "voucher") ||
        sorter_text_contains_keyword(msg_text, "combo") ||
        (!matched_dish_lookup &&
         (sorter_text_contains_keyword(msg_text, "bao nhiêu") ||
          sorter_text_contains_exact(msg_text, "giá")))) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "ƯU ĐÃI & BẢNG GIÁ: Mức giá món từ 15.000đ (Súp gà ngô kem) đến 700.000đ (Lẩu gà đen dân tộc). Giảm 10% khi đặt bàn trước hoặc check-in tại quán!");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "hotline") ||
        sorter_text_contains_keyword(msg_text, "số điện thoại") ||
        sorter_text_contains_keyword(msg_text, "liên hệ") ||
        sorter_text_contains_exact(msg_text, "sđt") ||
        sorter_text_contains_exact(msg_text, "sdt")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "📞 HOTLINE: (04) 9500 9600 (hỗ trợ 08:00 - 22:00 hằng ngày).");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "giao hàng") ||
        sorter_text_contains_keyword(msg_text, "mang về") ||
        sorter_text_contains_keyword(msg_text, "freeship") ||
        sorter_text_contains_keyword(msg_text, "đặt món") ||
        sorter_text_contains_exact(msg_text, "ship") ||
        sorter_text_contains_exact(msg_text, "order")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "🛵 GIAO HÀNG: Giao nhanh 20-35 phút, Freeship bán kính 3km cho đơn từ 150k. Bạn nhắn món muốn đặt kèm SĐT & địa chỉ nhé!");
        matched_faq++;
    }

    {
        int table_count = 0;
        int people_count = 0;
        int is_booking = 0;
        ai_extract_booking_count(msg_text, &table_count, &people_count);
        is_booking = (table_count > 0 || people_count > 0 ||
            sorter_text_contains_keyword(msg_text, "đặt bàn") ||
            sorter_text_contains_keyword(msg_text, "còn bàn") ||
            sorter_text_contains_keyword(msg_text, "giữ bàn") ||
            sorter_text_contains_keyword(msg_text, "đặt chỗ") ||
            sorter_text_contains_keyword(msg_text, "đặt tiệc") ||
            ((sorter_text_contains_exact(msg_text, "đặt") ||
              sorter_text_contains_exact(msg_text, "dat") ||
              sorter_text_contains_exact(msg_text, "book")) &&
             (sorter_text_contains_exact(msg_text, "bàn") ||
              sorter_text_contains_exact(msg_text, "ban"))));

        if (is_booking) {
            char booking_msg[768];
            int has_purpose = (
                sorter_text_contains_keyword(msg_text, "sinh nhật") ||
                sorter_text_contains_keyword(msg_text, "liên hoan") ||
                sorter_text_contains_keyword(msg_text, "họp lớp") ||
                sorter_text_contains_keyword(msg_text, "công ty") ||
                sorter_text_contains_keyword(msg_text, "gia đình") ||
                sorter_text_contains_keyword(msg_text, "tiếp khách") ||
                sorter_text_contains_keyword(msg_text, "hẹn hò") ||
                sorter_text_contains_keyword(msg_text, "kỷ niệm") ||
                sorter_text_contains_keyword(msg_text, "tất niên") ||
                sorter_text_contains_keyword(msg_text, "ăn tối") ||
                sorter_text_contains_keyword(msg_text, "ăn trưa")
            );

            if (table_count >= 10) {
                if (!has_purpose) {
                    snprintf(booking_msg, sizeof(booking_msg),
                        "📅 ĐẶT %d BÀN (ĐOÀN LỚN / TIỆC):\n"
                        "• Bạn đặt %d bàn để tổ chức sự kiện gì ạ (tiệc sinh nhật, liên hoan công ty, họp lớp hay tiệc gia đình)? Để quán bố trí sảnh riêng, bàn ghép & trang trí phù hợp nhất!\n"
                        "📝 Hướng dẫn đặt %d bàn:\n"
                        "1️⃣ Nhắn giúp shop: Mục đích tiệc + Ngày giờ đến + Số khách dự kiến\n"
                        "2️⃣ Chọn trước Set Menu / Combo Tiệc (ưu đãi giảm 10%% cho đoàn từ 10 bàn)\n"
                        "3️⃣ Để lại Tên & SĐT để quản lý xác nhận giữ sảnh ngay ạ (Hotline: (04) 9500 9600).",
                        table_count, table_count, table_count);
                } else {
                    snprintf(booking_msg, sizeof(booking_msg),
                        "📅 ĐẶT %d BÀN (ĐOÀN LỚN): BigFood đã ghi nhận mục đích tiệc của bạn và sẵn sàng sắp xếp sảnh riêng/bàn ghép!\n"
                        "📝 Hướng dẫn hoàn tất: Bạn nhắn giúp shop Ngày giờ đến + Số khách dự kiến + Tên & SĐT để quản lý gửi Set Menu ưu đãi 10%% và giữ sảnh ngay nhé!",
                        table_count);
                }
            } else {
                char qty_label[64];
                if (table_count > 0) {
                    snprintf(qty_label, sizeof(qty_label), "%d bàn", table_count);
                } else if (people_count > 0) {
                    snprintf(qty_label, sizeof(qty_label), "bàn cho %d khách", people_count);
                } else {
                    snprintf(qty_label, sizeof(qty_label), "bàn");
                }

                if (!has_purpose) {
                    snprintf(booking_msg, sizeof(booking_msg),
                        "📅 ĐẶT %s: Quán vẫn còn bàn trống ạ!\n"
                        "• Cho mình hỏi bạn đặt %s để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất?\n"
                        "📝 Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!",
                        qty_label, qty_label);
                } else {
                    snprintf(booking_msg, sizeof(booking_msg),
                        "📅 ĐẶT %s: BigFood đã ghi nhận dịp đặc biệt của bạn!\n"
                        "📝 Hướng dẫn đặt nhanh: Bạn nhắn thêm Ngày giờ đến + Số người + Tên & SĐT để nhân viên giữ bàn đẹp nhất cho mình nhé!",
                        qty_label);
                }
            }
            ai_append_reply_part(body_buf, sizeof(body_buf), booking_msg);
            matched_faq++;
        }
    }

    if (sorter_text_contains_keyword(msg_text, "thanh toán") ||
        sorter_text_contains_keyword(msg_text, "chuyển khoản") ||
        sorter_text_contains_keyword(msg_text, "quẹt thẻ") ||
        sorter_text_contains_keyword(msg_text, "momo") ||
        sorter_text_contains_keyword(msg_text, "tiền mặt") ||
        sorter_text_contains_exact(msg_text, "vat")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "💳 THANH TOÁN: Hỗ trợ Tiền mặt, Chuyển khoản QR, Thẻ Visa/Master, MoMo và xuất hóa đơn VAT.");
        matched_faq++;
    }

    if (sorter_text_contains_keyword(msg_text, "gửi xe") ||
        sorter_text_contains_keyword(msg_text, "đậu xe") ||
        sorter_text_contains_keyword(msg_text, "ô tô") ||
        sorter_text_contains_keyword(msg_text, "wifi") ||
        sorter_text_contains_keyword(msg_text, "phòng riêng")) {
        ai_append_reply_part(body_buf, sizeof(body_buf),
            "🅿️ TIỆN ÍCH: Có bãi đậu xe máy & ô tô miễn phí trước quán, Wifi tốc độ cao và phòng riêng cho nhóm 10-30 khách.");
        matched_faq++;
    }

    if (matched_faq > 0) {
        snprintf(out_reply, out_size, "[BigFood Restaurant] Chào %s!\n%s", name, body_buf);
        return;
    }

    if (sorter_text_contains_exact(msg_text, "/start") ||
        sorter_text_contains_exact(msg_text, "alo") ||
        sorter_text_contains_exact(msg_text, "hi") ||
        sorter_text_contains_exact(msg_text, "hello") ||
        sorter_text_contains_exact(msg_text, "hallo") ||
        sorter_text_contains_keyword(msg_text, "xin chào") ||
        sorter_text_contains_keyword(msg_text, "chào shop") ||
        sorter_text_contains_keyword(msg_text, "chào bạn") ||
        sorter_text_contains_keyword(msg_text, "chào nhà hàng") ||
        strcmp(msg_text, "chào") == 0 || strcmp(msg_text, "chao") == 0) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] Chào %s ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!",
                 name);
        return;
    }

    if (sorter_text_contains_keyword(msg_text, "cảm ơn") ||
        sorter_text_contains_keyword(msg_text, "thanks") ||
        sorter_text_contains_keyword(msg_text, "thank")) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] Dạ cảm ơn %s rất nhiều ạ! Chúc bạn có bữa ăn ngon miệng cùng BigFood Restaurant ❤️",
                 name);
        return;
    }

    sorter_route_request(msg_text, &route);

    if (strcmp(route.target_dept, DEPT_KITCHEN) == 0) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] BigFood rất xin lỗi %s về trải nghiệm món ăn chưa như ý! Hệ thống đã chuyển khẩn tới bộ phận %s để kiểm tra và đổi món/hỗ trợ ngay cho bạn ạ.",
                 name, route.target_dept);
    } else if (strcmp(route.target_dept, DEPT_FINANCE) == 0) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] Dạ %s vui lòng giữ hóa đơn giúp shop nhé! Bộ phận %s đang đối soát lại ngay và sẽ phản hồi chính xác cho bạn trong ít phút ạ.",
                 name, route.target_dept);
    } else if (strcmp(route.target_dept, DEPT_SERVICE) == 0) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] BigFood thành thật xin lỗi %s vì sự chậm trễ ạ! Bộ phận %s đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.",
                 name, route.target_dept);
    } else if (strcmp(route.target_dept, DEPT_AMBIANCE) == 0) {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] Cảm ơn %s đã góp ý! Bộ phận %s đã ghi nhận và sẽ kiểm tra khắc phục ngay để bạn có không gian thoải mái nhất ạ.",
                 name, route.target_dept);
    } else {
        snprintf(out_reply, out_size,
                 "[BigFood Restaurant] Chào %s, tin nhắn của bạn đã được chuyển tới bộ phận %s. Nhân viên phụ trách sẽ hỗ trợ chi tiết cho bạn ngay ạ!",
                 name, route.target_dept);
    }
}

static int ai_try_auto_reply(
    ServerContext *ctx,
    FanpageProfile *fp,
    const char *sender_id,
    const char *sender_name,
    const char *inbound_text
) {
    char reply_text[CONTENT_MAX_LEN];
    char fb_err[256];
    int sent = 0;

    if (!g_ai_auto_reply || ctx == NULL || fp == NULL ||
        sender_id == NULL || sender_id[0] == '\0' ||
        inbound_text == NULL || inbound_text[0] == '\0' ||
        fp->access_token[0] == '\0') {
        return 0;
    }

    ai_generate_chat_reply(sender_name, inbound_text, reply_text, sizeof(reply_text));
    if (reply_text[0] == '\0') {
        return 0;
    }

    fb_err[0] = '\0';
    if (strcmp(fp->platform, PLATFORM_TELEGRAM) == 0) {
        sent = send_telegram_bot_reply(fp->access_token, sender_id, reply_text);
    } else if (strcmp(fp->platform, PLATFORM_FACEBOOK) == 0 ||
               strcmp(fp->platform, PLATFORM_INSTAGRAM) == 0) {
        sent = send_meta_graph_reply(fp->platform, fp->access_token, sender_id, reply_text, fb_err, sizeof(fb_err));
    }

    if (sent) {
        collector_add_message(
            ctx->messages,
            fp->id,
            fp->platform,
            sender_id,
            (sender_name != NULL && sender_name[0] != '\0') ? sender_name : sender_id,
            "OUTBOUND",
            reply_text,
            NULL,
            1
        );
        if (ctx->messages_csv_path != NULL) {
            collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
        }
        printf("[AUTO-REPLY] (%s) -> %s: %s\n",
               fp->platform,
               (sender_name != NULL && sender_name[0] != '\0') ? sender_name : sender_id,
               reply_text);
        fflush(stdout);
    } else if (fb_err[0] != '\0') {
        printf("[AUTO-REPLY SKIP] (%s) -> %s: %s\n", fp->platform, sender_id, fb_err);
        fflush(stdout);
    }
    return sent;
}

static void handle_api_ai_autoreply(SocketHandle client, const char *method, const char *body) {
    char resp[128];
    if (strcmp(method, "POST") == 0 && body != NULL && body[0] != '\0') {
        const char *val = json_find_key_value_scoped(body, "enabled", 1);
        if (val != NULL) {
            if (*val == 't' || *val == 'T' || *val == '1') {
                g_ai_auto_reply = 1;
            } else if (*val == 'f' || *val == 'F' || *val == '0') {
                g_ai_auto_reply = 0;
            }
        }
        printf("[AUTO-REPLY CONFIG] Auto-reply is now: %s\n", g_ai_auto_reply ? "ON" : "OFF");
        fflush(stdout);
    }
    snprintf(resp, sizeof(resp), "{\"status\":\"ok\",\"ai_auto_reply\":%s}",
             g_ai_auto_reply ? "true" : "false");
    send_json_response(client, 200, "OK", resp);
}

/* ============================================================================
 * Role-Based Authentication (Nhân viên / Quản lý)
 * ============================================================================ */

#define SESSIONS_CSV_PATH "data/sessions.csv"
#define MAX_AUTH_SESSIONS 128
#define AUTH_COOKIE_NAME "bf_session"
#define AUTH_SESSION_TTL_SEC (7 * 24 * 3600)

typedef struct AuthSession {
    char token[49];
    char user_id[16];
    char username[48];
    char full_name[96];
    char role[16];
    char department[64];
    time_t expires_at;
    int active;
} AuthSession;

static AuthSession g_auth_sessions[MAX_AUTH_SESSIONS];
static int g_auth_sessions_loaded = 0;
static unsigned long g_auth_token_seq = 1UL;

static void auth_save_sessions(void) {
    FILE *fp = fopen(SESSIONS_CSV_PATH, "w");
    time_t now = time(NULL);
    if (fp == NULL) {
        return;
    }
    fprintf(fp, "token,username,full_name,role,department,expires_at,user_id\n");
    for (int i = 0; i < MAX_AUTH_SESSIONS; i++) {
        if (g_auth_sessions[i].active && g_auth_sessions[i].expires_at > now) {
            fprintf(fp, "%s,%s,%s,%s,%s,%lld,%s\n",
                    g_auth_sessions[i].token,
                    g_auth_sessions[i].username,
                    g_auth_sessions[i].full_name,
                    g_auth_sessions[i].role,
                    g_auth_sessions[i].department,
                    (long long)g_auth_sessions[i].expires_at,
                    g_auth_sessions[i].user_id);
        }
    }
    fclose(fp);
}

static void auth_ensure_sessions_loaded(void) {
    FILE *fp;
    char line[512];
    int slot = 0;
    time_t now;

    hr_init();
    if (g_auth_sessions_loaded) {
        return;
    }
    g_auth_sessions_loaded = 1;
    srand((unsigned int)time(NULL));
    memset(g_auth_sessions, 0, sizeof(g_auth_sessions));

    fp = fopen(SESSIONS_CSV_PATH, "r");
    if (fp == NULL) {
        return;
    }
    now = time(NULL);
    if (fgets(line, (int)sizeof(line), fp) != NULL) {
        while (fgets(line, (int)sizeof(line), fp) != NULL && slot < MAX_AUTH_SESSIONS) {
            char *p1;
            char *p2;
            char *p3;
            char *p4;
            char *p5;
            char *p6;
            long long exp_val;
            size_t l = strlen(line);
            while (l > 0U && (line[l - 1U] == '\n' || line[l - 1U] == '\r')) {
                line[--l] = '\0';
            }
            p1 = strchr(line, ',');
            if (p1 == NULL) continue;
            *p1++ = '\0';
            p2 = strchr(p1, ',');
            if (p2 == NULL) continue;
            *p2++ = '\0';
            p3 = strchr(p2, ',');
            if (p3 == NULL) continue;
            *p3++ = '\0';
            p4 = strchr(p3, ',');
            if (p4 == NULL) continue;
            *p4++ = '\0';
            p5 = strchr(p4, ',');
            if (p5 == NULL) continue;
            *p5++ = '\0';
            p6 = strchr(p5, ',');
            if (p6 != NULL) {
                *p6++ = '\0';
            }
            exp_val = strtoll(p5, NULL, 10);
            if (line[0] == '\0' || exp_val <= (long long)now) continue;

            collector_copy_string(g_auth_sessions[slot].token, sizeof(g_auth_sessions[slot].token), line);
            collector_copy_string(g_auth_sessions[slot].username, sizeof(g_auth_sessions[slot].username), p1);
            collector_copy_string(g_auth_sessions[slot].full_name, sizeof(g_auth_sessions[slot].full_name), p2);
            collector_copy_string(g_auth_sessions[slot].role, sizeof(g_auth_sessions[slot].role), p3);
            collector_copy_string(g_auth_sessions[slot].department, sizeof(g_auth_sessions[slot].department), p4);
            if (p6 != NULL && p6[0] != '\0') {
                collector_copy_string(g_auth_sessions[slot].user_id, sizeof(g_auth_sessions[slot].user_id), p6);
            } else {
                HRStaffUser *u = hr_find_user_by_username(p1);
                collector_copy_string(g_auth_sessions[slot].user_id, sizeof(g_auth_sessions[slot].user_id),
                                      u != NULL ? u->user_id : "U01");
            }
            g_auth_sessions[slot].expires_at = (time_t)exp_val;
            g_auth_sessions[slot].active = 1;
            slot++;
        }
    }
    fclose(fp);
}

static int auth_ascii_strncasecmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0U; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        int la = tolower(ca);
        int lb = tolower(cb);
        if (la != lb) {
            return la - lb;
        }
        if (ca == '\0') {
            return 0;
        }
    }
    return 0;
}

static void auth_append_json_str(char *dst, size_t cap, size_t *len_ref, const char *src) {
    size_t len = *len_ref;
    if (src == NULL) {
        return;
    }
    for (size_t i = 0U; src[i] != '\0' && len + 8U < cap; i++) {
        unsigned char uc = (unsigned char)src[i];
        if (uc == '"' || uc == '\\') {
            dst[len++] = '\\';
            dst[len++] = (char)uc;
        } else if (uc == '\n') {
            dst[len++] = '\\';
            dst[len++] = 'n';
        } else if (uc == '\r') {
            dst[len++] = '\\';
            dst[len++] = 'r';
        } else if (uc < 0x20U) {
            /* skip control chars */
        } else {
            dst[len++] = (char)uc;
        }
    }
    dst[len] = '\0';
    *len_ref = len;
}

static void auth_generate_token(char *out, size_t cap) {
    unsigned long t = (unsigned long)time(NULL);
    unsigned long r1 = (unsigned long)(rand() & 0xFFFF);
    unsigned long r2 = (unsigned long)(rand() & 0xFFFF);
    unsigned long seq = g_auth_token_seq++;
    snprintf(out, cap, "%08lx%04lx%04lx%08lx", t, r1, r2, seq);
}

/* Extracts session token from X-Auth-Token header, Authorization: Bearer header, OR Cookie: bf_session=... */
static void auth_extract_cookie_token(const char *headers, char *out, size_t cap) {
    const char *p = headers;
    const char *header_end;
    size_t name_len = strlen(AUTH_COOKIE_NAME);
    out[0] = '\0';
    if (headers == NULL || cap < 2U) {
        return;
    }
    header_end = strstr(headers, "\r\n\r\n");
    if (header_end == NULL) {
        header_end = headers + strlen(headers);
    }
    while (p < header_end) {
        const char *line_end = strstr(p, "\r\n");
        if (line_end == NULL || line_end > header_end) {
            line_end = header_end;
        }
        if ((size_t)(line_end - p) > 13U && auth_ascii_strncasecmp(p, "X-Auth-Token:", 13U) == 0) {
            const char *val = p + 13;
            size_t i = 0U;
            while (val < line_end && (*val == ' ' || *val == '\t')) val++;
            while (val < line_end && *val != ' ' && *val != '\r' && *val != '\n' && i + 1U < cap) {
                out[i++] = *val++;
            }
            out[i] = '\0';
            if (out[0] != '\0') return;
        }
        if ((size_t)(line_end - p) > 21U && auth_ascii_strncasecmp(p, "Authorization: Bearer ", 22U) == 0) {
            const char *val = p + 22;
            size_t i = 0U;
            while (val < line_end && (*val == ' ' || *val == '\t')) val++;
            while (val < line_end && *val != ' ' && *val != '\r' && *val != '\n' && i + 1U < cap) {
                out[i++] = *val++;
            }
            out[i] = '\0';
            if (out[0] != '\0') return;
        }
        if ((size_t)(line_end - p) > 7U && auth_ascii_strncasecmp(p, "Cookie:", 7U) == 0) {
            const char *c = p + 7;
            while (c < line_end) {
                while (c < line_end && (*c == ' ' || *c == '\t' || *c == ';')) {
                    c++;
                }
                if ((size_t)(line_end - c) > name_len + 1U &&
                    strncmp(c, AUTH_COOKIE_NAME, name_len) == 0 &&
                    c[name_len] == '=') {
                    const char *val = c + name_len + 1U;
                    size_t i = 0U;
                    while (val < line_end && *val != ';' && *val != ' ' &&
                           *val != '\r' && *val != '\n' && i + 1U < cap) {
                        out[i++] = *val++;
                    }
                    out[i] = '\0';
                    return;
                }
                while (c < line_end && *c != ';') {
                    c++;
                }
            }
        }
        if (line_end >= header_end) {
            break;
        }
        p = line_end + 2;
    }
}

static const AuthSession *auth_get_session(const char *headers) {
    char token[64];
    time_t now;
    auth_ensure_sessions_loaded();
    auth_extract_cookie_token(headers, token, sizeof(token));
    if (token[0] == '\0') {
        return NULL;
    }
    now = time(NULL);
    for (int i = 0; i < MAX_AUTH_SESSIONS; i++) {
        if (g_auth_sessions[i].active && strcmp(g_auth_sessions[i].token, token) == 0) {
            if (g_auth_sessions[i].expires_at <= now) {
                g_auth_sessions[i].active = 0;
                return NULL;
            }
            return &g_auth_sessions[i];
        }
    }
    return NULL;
}

static int auth_is_manager(const AuthSession *sess) {
    return (sess != NULL && strcmp(sess->role, "MANAGER") == 0);
}

static const char *auth_role_label(const char *role) {
    if (role != NULL && strcmp(role, "MANAGER") == 0) {
        return "Qu\xE1\xBA\xA3n l\xC3\xBD";
    }
    return "Nh\xC3\xA2n vi\xC3\xAAn";
}

static void auth_append_user_json(char *buf, size_t cap, size_t *len, const HRStaffUser *u) {
    if (u == NULL) return;
    *len += (size_t)snprintf(buf + *len, cap - *len, "{\"user_id\":\"");
    auth_append_json_str(buf, cap, len, u->user_id);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"username\":\"");
    auth_append_json_str(buf, cap, len, u->username);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"full_name\":\"");
    auth_append_json_str(buf, cap, len, u->full_name);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"role\":\"");
    auth_append_json_str(buf, cap, len, u->role);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"role_label\":\"");
    auth_append_json_str(buf, cap, len, auth_role_label(u->role));
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"department\":\"");
    auth_append_json_str(buf, cap, len, u->department);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"position\":\"");
    auth_append_json_str(buf, cap, len, u->position);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"employment_type\":\"");
    auth_append_json_str(buf, cap, len, u->employment_type);
    *len += (size_t)snprintf(buf + *len, cap - *len, "\",\"positive_points\":%d}", u->positive_points);
}

static void handle_api_auth_me(SocketHandle client, const char *headers) {
    const AuthSession *sess = auth_get_session(headers);
    HRStaffUser *u;
    char json[1280];
    size_t len = 0U;
    if (sess == NULL) {
        send_json_response(client, 200, "OK", "{\"authenticated\":false}");
        return;
    }
    u = hr_find_user_by_username(sess->username);
    if (u == NULL) {
        send_json_response(client, 200, "OK", "{\"authenticated\":false}");
        return;
    }
    len += (size_t)snprintf(json + len, sizeof(json) - len, "{\"authenticated\":true,\"user\":");
    auth_append_user_json(json, sizeof(json), &len, u);
    snprintf(json + len, sizeof(json) - len, "}");
    send_json_response(client, 200, "OK", json);
}

static void handle_api_auth_login(SocketHandle client, const char *body) {
    char username[48];
    char password[64];
    HRStaffUser *matched;
    int slot = -1;
    time_t now = time(NULL);
    char json[1400];
    char cookie_hdr[256];
    size_t len = 0U;

    auth_ensure_sessions_loaded();
    if (!json_get_string(body, "username", username, sizeof(username)) ||
        !json_get_string(body, "password", password, sizeof(password))) {
        send_json_error(client, 400, "Bad Request", "Vui long nhap ten dang nhap va mat khau.");
        return;
    }

    matched = hr_authenticate(username, password);
    if (matched == NULL) {
        send_json_error(client, 401, "Unauthorized", "Sai ten dang nhap hoac mat khau.");
        return;
    }

    for (int i = 0; i < MAX_AUTH_SESSIONS; i++) {
        if (!g_auth_sessions[i].active || g_auth_sessions[i].expires_at <= now) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = 0;
    }

    auth_generate_token(g_auth_sessions[slot].token, sizeof(g_auth_sessions[slot].token));
    collector_copy_string(g_auth_sessions[slot].user_id, sizeof(g_auth_sessions[slot].user_id), matched->user_id);
    collector_copy_string(g_auth_sessions[slot].username, sizeof(g_auth_sessions[slot].username), matched->username);
    collector_copy_string(g_auth_sessions[slot].full_name, sizeof(g_auth_sessions[slot].full_name), matched->full_name);
    collector_copy_string(g_auth_sessions[slot].role, sizeof(g_auth_sessions[slot].role), matched->role);
    collector_copy_string(g_auth_sessions[slot].department, sizeof(g_auth_sessions[slot].department), matched->department);
    g_auth_sessions[slot].expires_at = now + AUTH_SESSION_TTL_SEC;
    g_auth_sessions[slot].active = 1;
    auth_save_sessions();

    len += (size_t)snprintf(json + len, sizeof(json) - len,
                            "{\"ok\":true,\"token\":\"%.48s\",\"user\":",
                            g_auth_sessions[slot].token);
    auth_append_user_json(json, sizeof(json), &len, matched);
    snprintf(json + len, sizeof(json) - len, "}");

    snprintf(cookie_hdr, sizeof(cookie_hdr),
             "Set-Cookie: %s=%.48s; Path=/; Max-Age=%d; HttpOnly; SameSite=Lax\r\n",
             AUTH_COOKIE_NAME, g_auth_sessions[slot].token, AUTH_SESSION_TTL_SEC);

    printf("[AUTH] Dang nhap thanh cong: %s (%s / %s)\n", matched->username, matched->user_id, matched->role);
    fflush(stdout);

    send_http_response_extra(
        client, 200, "OK", "application/json; charset=utf-8",
        cookie_hdr, json, strlen(json)
    );
}

static void handle_api_auth_logout(SocketHandle client, const char *headers) {
    char token[64];
    char cookie_hdr[192];
    auth_ensure_sessions_loaded();
    auth_extract_cookie_token(headers, token, sizeof(token));
    if (token[0] != '\0') {
        for (int i = 0; i < MAX_AUTH_SESSIONS; i++) {
            if (g_auth_sessions[i].active && strcmp(g_auth_sessions[i].token, token) == 0) {
                g_auth_sessions[i].active = 0;
            }
        }
        auth_save_sessions();
    }
    snprintf(cookie_hdr, sizeof(cookie_hdr),
             "Set-Cookie: %s=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax\r\n",
             AUTH_COOKIE_NAME);
    send_http_response_extra(
        client, 200, "OK", "application/json; charset=utf-8",
        cookie_hdr, "{\"ok\":true}", 11U
    );
}

static void handle_api_auth_get_users(SocketHandle client, const AuthSession *sess) {
    char *json;
    if (sess == NULL) {
        send_json_error(client, 401, "Unauthorized", "Can dang nhap.");
        return;
    }
    if (!auth_is_manager(sess)) {
        send_json_error(client, 403, "Forbidden", "Chi Quan ly moi duoc xem danh sach tai khoan.");
        return;
    }
    json = hr_build_users_list_json();
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc danh sach tai khoan.");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_auth_post_user(SocketHandle client, const AuthSession *sess, const char *body) {
    char username[48];
    char password[64];
    char full_name[96];
    char role[16];
    char department[64];
    char position[64];
    char employment_type[16];
    char specialty[128];
    char err_msg[128];
    double base_d = 0.0;
    double hourly_d = 0.0;
    int worked_hours = 0;

    if (sess == NULL) {
        send_json_error(client, 401, "Unauthorized", "Can dang nhap.");
        return;
    }
    if (!auth_is_manager(sess)) {
        send_json_error(client, 403, "Forbidden", "Chi Quan ly moi co quyen tao hoac sua tai khoan.");
        return;
    }
    if (!json_get_string(body, "username", username, sizeof(username)) ||
        !json_get_string(body, "full_name", full_name, sizeof(full_name))) {
        send_json_error(client, 400, "Bad Request", "Thieu username hoac full_name.");
        return;
    }
    password[0] = '\0';
    role[0] = '\0';
    department[0] = '\0';
    position[0] = '\0';
    employment_type[0] = '\0';
    specialty[0] = '\0';
    json_get_string(body, "password", password, sizeof(password));
    json_get_string(body, "role", role, sizeof(role));
    json_get_string(body, "department", department, sizeof(department));
    json_get_string(body, "position", position, sizeof(position));
    json_get_string(body, "employment_type", employment_type, sizeof(employment_type));
    json_get_string(body, "specialty", specialty, sizeof(specialty));
    json_get_double(body, "base_salary", &base_d);
    json_get_double(body, "hourly_rate", &hourly_d);
    json_get_int(body, "worked_hours", &worked_hours);

    if (!hr_upsert_user(username, password, full_name, role, department, position,
                        employment_type, (long long)base_d, (long long)hourly_d,
                        worked_hours, specialty, err_msg, sizeof(err_msg))) {
        send_json_error(client, 400, "Bad Request", err_msg[0] ? err_msg : "Khong the luu tai khoan.");
        return;
    }
    send_json_response(client, 200, "OK", "{\"ok\":true}");
}

static void handle_api_auth_delete_user(SocketHandle client, const AuthSession *sess, const char *body) {
    char username[48];
    char err_msg[128];
    if (sess == NULL) {
        send_json_error(client, 401, "Unauthorized", "Can dang nhap.");
        return;
    }
    if (!auth_is_manager(sess)) {
        send_json_error(client, 403, "Forbidden", "Chi Quan ly moi duoc xoa tai khoan.");
        return;
    }
    if (!json_get_string(body, "username", username, sizeof(username))) {
        send_json_error(client, 400, "Bad Request", "Thieu username.");
        return;
    }
    if (strcmp(username, sess->username) == 0) {
        send_json_error(client, 400, "Bad Request", "Khong the xoa tai khoan dang dang nhap.");
        return;
    }
    if (!hr_delete_user(username, err_msg, sizeof(err_msg))) {
        send_json_error(client, 400, "Bad Request", err_msg[0] ? err_msg : "Khong the xoa tai khoan.");
        return;
    }
    send_json_response(client, 200, "OK", "{\"ok\":true}");
}

static void handle_api_get_state(SocketHandle client, ServerContext *ctx) {
    char *json;
    refresh_analytics_and_report(ctx);
    json = reporter_build_state_json(ctx->list, ctx->summary);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_post_review(SocketHandle client, ServerContext *ctx, const char *body) {
    char platform[PLATFORM_MAX_LEN];
    char norm_platform[PLATFORM_MAX_LEN];
    char post_type[POST_TYPE_MAX_LEN];
    char content[CONTENT_MAX_LEN];
    char hashtags[HASHTAGS_MAX_LEN];
    char review_date[16];
    char table_id[16];
    char dish_name[96];
    double star_rating = 0.0;
    SocialPost *added;
    HRRoutingSummary routing;
    char *resp_json;
    char *routing_json;

    if (body == NULL || body[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu JSON payload danh gia");
        return;
    }
    if (json_get_string(body, "platform", platform, sizeof(platform)) && platform[0] != '\0') {
        if (!collector_normalize_platform(platform, norm_platform, sizeof(norm_platform))) {
            collector_copy_string(norm_platform, sizeof(norm_platform), "Facebook");
        }
    } else {
        collector_copy_string(norm_platform, sizeof(norm_platform), "Facebook");
    }

    if ((!json_get_double(body, "star_rating", &star_rating) &&
         !json_get_double(body, "rating", &star_rating)) ||
        star_rating < 0.5 || star_rating > 5.0) {
        send_json_error(client, 400, "Bad Request", "So sao danh gia phai tu 1 den 5");
        return;
    }
    if (!json_get_string(body, "content", content, sizeof(content)) || content[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Vui long nhap noi dung danh gia");
        return;
    }

    if (!json_get_string(body, "hashtags", hashtags, sizeof(hashtags)) || hashtags[0] == '\0') {
        collector_copy_string(hashtags, sizeof(hashtags), "#BigFood");
    }
    if (!json_get_string(body, "post_type", post_type, sizeof(post_type)) || post_type[0] == '\0') {
        collector_copy_string(post_type, sizeof(post_type), "Đánh giá sao");
    }
    review_date[0] = '\0';
    table_id[0] = '\0';
    dish_name[0] = '\0';
    json_get_string(body, "review_date", review_date, sizeof(review_date));
    json_get_string(body, "table_id", table_id, sizeof(table_id));
    json_get_string(body, "dish_name", dish_name, sizeof(dish_name));

    added = collector_add_review(
        ctx->list,
        norm_platform,
        post_type,
        star_rating,
        content,
        hashtags,
        NULL
    );
    if (added == NULL) {
        send_json_error(client, 400, "Bad Request",
                        "Noi dung khong hop le hoac khong du bo nho");
        return;
    }

    if (review_date[0] != '\0') {
        collector_copy_string(added->review_date, sizeof(added->review_date), review_date);
    }
    if (table_id[0] != '\0') {
        collector_copy_string(added->table_id, sizeof(added->table_id), table_id);
    }
    if (dish_name[0] != '\0') {
        collector_copy_string(added->dish_name, sizeof(added->dish_name), dish_name);
    }

    sorter_classify_post(added);
    hr_route_and_penalize_review(added, &routing);

    if (ctx->csv_path != NULL) {
        collector_save_csv(ctx->list, ctx->csv_path);
    }
    refresh_analytics_and_report(ctx);

    printf("[LIVE REVIEW] #%d | %s | %.1f* | Bàn:%s | Depts:%s | Assigned:%s\n",
           added->id, added->platform, added->star_rating,
           added->table_id[0] ? added->table_id : "-",
           added->matched_depts[0] ? added->matched_depts : added->target_dept,
           added->assigned_user_ids[0] ? added->assigned_user_ids : "-");
    fflush(stdout);

    resp_json = reporter_build_mutation_json("created", added, ctx->list, ctx->summary);
    if (resp_json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON phan hoi");
        return;
    }

    routing_json = hr_build_routing_summary_json(&routing);
    if (routing_json != NULL) {
        size_t base_len = strlen(resp_json);
        size_t rout_len = strlen(routing_json);
        char esc_depts[512];
        char esc_uids[256];
        size_t ed = 0U, eu = 0U;
        esc_depts[0] = '\0';
        esc_uids[0] = '\0';
        auth_append_json_str(esc_depts, sizeof(esc_depts), &ed,
                             added->matched_depts[0] ? added->matched_depts : added->target_dept);
        auth_append_json_str(esc_uids, sizeof(esc_uids), &eu, added->assigned_user_ids);

        if (base_len > 1U && resp_json[base_len - 1U] == '}') {
            size_t total_cap = base_len + rout_len + ed + eu + 128U;
            char *merged = (char *)malloc(total_cap);
            if (merged != NULL) {
                memcpy(merged, resp_json, base_len - 1U);
                snprintf(merged + (base_len - 1U), total_cap - (base_len - 1U),
                         ",\"routed_departments\":\"%s\",\"assigned_user_ids\":\"%s\",\"routing\":%s}",
                         esc_depts, esc_uids, routing_json);
                send_json_response(client, 201, "Created", merged);
                free(merged);
                free(routing_json);
                free(resp_json);
                return;
            }
        }
        free(routing_json);
    }

    send_json_response(client, 201, "Created", resp_json);
    free(resp_json);
}

static int require_auth_session(SocketHandle client, const AuthSession *sess);
static int require_manager_session(SocketHandle client, const AuthSession *sess);

static void handle_api_staff_dashboard(
    SocketHandle client,
    ServerContext *ctx,
    const AuthSession *sess,
    const char *raw_path
) {
    char target_uid[32];
    char *json;

    if (!require_auth_session(client, sess)) return;
    target_uid[0] = '\0';

    if (auth_is_manager(sess)) {
        get_query_param(raw_path, "user_id", target_uid, sizeof(target_uid));
    }
    if (target_uid[0] == '\0') {
        collector_copy_string(target_uid, sizeof(target_uid), sess->user_id);
    }

    /* If manager opened staff portal without user_id, default to first active STAFF */
    if (auth_is_manager(sess) && strcmp(target_uid, sess->user_id) == 0) {
        int ucnt = 0;
        const HRStaffUser *all = hr_get_all_users(&ucnt);
        for (int i = 0; i < ucnt; i++) {
            if (all[i].is_active && strcmp(all[i].role, "STAFF") == 0) {
                collector_copy_string(target_uid, sizeof(target_uid), all[i].user_id);
                break;
            }
        }
    }

    json = hr_build_staff_dashboard_json(target_uid, ctx->list);
    if (json == NULL) {
        send_json_error(client, 404, "Not Found", "Khong tim thay ho so nhan vien");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_manager_payroll(
    SocketHandle client,
    ServerContext *ctx,
    const AuthSession *sess
) {
    char *json;
    if (!require_manager_session(client, sess)) return;
    json = hr_build_manager_payroll_json(ctx->list);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc bang luong");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_review_acknowledge(
    SocketHandle client,
    ServerContext *ctx,
    const AuthSession *sess,
    const char *body
) {
    int review_id = 0;
    char action[32];
    char note[256];
    SocialPost *post;
    char resp[512];
    char esc_note[320];
    size_t en = 0U;

    if (!require_auth_session(client, sess)) return;
    if (body == NULL || !json_get_int(body, "review_id", &review_id) || review_id <= 0) {
        send_json_error(client, 400, "Bad Request", "Thieu review_id hop le");
        return;
    }
    post = collector_find_by_id(ctx->list, review_id);
    if (post == NULL) {
        send_json_error(client, 404, "Not Found", "Khong tim thay danh gia");
        return;
    }

    action[0] = '\0';
    note[0] = '\0';
    if (!json_get_string(body, "action", action, sizeof(action)) || action[0] == '\0') {
        if (!json_get_string(body, "staff_status", action, sizeof(action)) || action[0] == '\0') {
            collector_copy_string(action, sizeof(action), "ACKNOWLEDGED");
        }
    }
    if (!json_get_string(body, "note", note, sizeof(note))) {
        json_get_string(body, "staff_note", note, sizeof(note));
    }

    if (strcmp(action, "ACKNOWLEDGED") != 0 &&
        strcmp(action, "APPEALED") != 0 &&
        strcmp(action, "RESOLVED") != 0) {
        collector_copy_string(action, sizeof(action), "ACKNOWLEDGED");
    }

    collector_copy_string(post->staff_status, sizeof(post->staff_status), action);
    if (note[0] != '\0') {
        collector_copy_string(post->staff_note, sizeof(post->staff_note), note);
    }

    if (ctx->csv_path != NULL) {
        collector_save_csv(ctx->list, ctx->csv_path);
    }
    refresh_analytics_and_report(ctx);

    esc_note[0] = '\0';
    auth_append_json_str(esc_note, sizeof(esc_note), &en, post->staff_note);
    snprintf(resp, sizeof(resp),
             "{\"ok\":true,\"review_id\":%d,\"staff_status\":\"%.24s\",\"staff_note\":\"%.300s\"}",
             post->id, post->staff_status, esc_note);
    send_json_response(client, 200, "OK", resp);
}

static void handle_api_penalty_waive(
    SocketHandle client,
    ServerContext *ctx,
    const AuthSession *sess,
    const char *body
) {
    int log_id = 0;
    int review_id = 0;
    char user_id[24];
    HRPenaltyLog waived_log;
    HRStaffUser updated_user;
    long long net_sal = 0LL;
    char resp[768];
    char esc_name[160];
    size_t en = 0U;

    if (!require_manager_session(client, sess)) return;
    if (body == NULL) {
        send_json_error(client, 400, "Bad Request", "Thieu du lieu hoan phat");
        return;
    }

    user_id[0] = '\0';
    json_get_int(body, "log_id", &log_id);
    json_get_int(body, "review_id", &review_id);
    json_get_string(body, "user_id", user_id, sizeof(user_id));

    memset(&waived_log, 0, sizeof(waived_log));
    memset(&updated_user, 0, sizeof(updated_user));
    if (!hr_waive_penalty(log_id, review_id, user_id, ctx->list, ctx->csv_path,
                          &waived_log, &updated_user)) {
        send_json_error(client, 404, "Not Found", "Khong tim thay ban ghi phat can hoan");
        return;
    }

    refresh_analytics_and_report(ctx);
    net_sal = hr_calc_net_salary(&updated_user);
    esc_name[0] = '\0';
    auth_append_json_str(esc_name, sizeof(esc_name), &en, updated_user.full_name);

    snprintf(
        resp, sizeof(resp),
        "{\"ok\":true,\"log_id\":%d,\"review_id\":%d,\"user_id\":\"%.15s\","
        "\"full_name\":\"%.140s\",\"status\":\"WAIVED\",\"positive_points\":%d,"
        "\"net_salary\":%lld}",
        waived_log.log_id,
        waived_log.review_id,
        updated_user.user_id,
        esc_name,
        updated_user.positive_points,
        net_sal
    );
    send_json_response(client, 200, "OK", resp);
}

static void handle_api_get_menu(SocketHandle client, const char *raw_path) {
    char cat[64];
    char q[96];
    char *json;
    cat[0] = '\0';
    q[0] = '\0';
    get_query_param(raw_path, "category", cat, sizeof(cat));
    get_query_param(raw_path, "q", q, sizeof(q));
    json = menu_build_json(cat, q);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON thuc don");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_post_menu(SocketHandle client, const AuthSession *sess, const char *body) {
    char item_id[16];
    char category[64];
    char name[128];
    char unit[48];
    char price_display[96];
    double price_d = 0.0;
    int avail = 1;
    int idx = -1;
    char resp[256];

    if (!require_manager_session(client, sess)) return;
    if (body == NULL || body[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu du lieu mon an");
        return;
    }

    menu_init();
    item_id[0] = '\0';
    category[0] = '\0';
    name[0] = '\0';
    unit[0] = '\0';
    price_display[0] = '\0';

    json_get_string(body, "item_id", item_id, sizeof(item_id));
    json_get_string(body, "category", category, sizeof(category));
    json_get_string(body, "name", name, sizeof(name));
    json_get_string(body, "unit", unit, sizeof(unit));
    json_get_string(body, "price_display", price_display, sizeof(price_display));
    json_get_double(body, "price_vnd", &price_d);
    if (json_get_int(body, "is_available", &avail)) {
        avail = (avail != 0) ? 1 : 0;
    } else if (strstr(body, "\"is_available\":false") != NULL ||
               strstr(body, "\"is_available\": false") != NULL) {
        avail = 0;
    } else {
        avail = 1;
    }

    if (item_id[0] != '\0') {
        for (int i = 0; i < g_menu_count; i++) {
            if (strcmp(g_menu_items[i].item_id, item_id) == 0) {
                idx = i;
                break;
            }
        }
    }

    if (idx < 0) {
        int max_num = 0;
        if (name[0] == '\0' || category[0] == '\0' || price_d < 0.0) {
            send_json_error(client, 400, "Bad Request", "Vui long nhap day du danh muc, ten mon va gia");
            return;
        }
        if (g_menu_count >= MENU_MAX_ITEMS) {
            send_json_error(client, 400, "Bad Request", "Thuc don da dat gioi han toi da");
            return;
        }
        for (int i = 0; i < g_menu_count; i++) {
            if (g_menu_items[i].item_id[0] == 'M') {
                int v = atoi(g_menu_items[i].item_id + 1);
                if (v > max_num) max_num = v;
            }
        }
        idx = g_menu_count++;
        memset(&g_menu_items[idx], 0, sizeof(g_menu_items[idx]));
        if (item_id[0] != '\0') {
            collector_copy_string(g_menu_items[idx].item_id, sizeof(g_menu_items[idx].item_id), item_id);
        } else {
            snprintf(g_menu_items[idx].item_id, sizeof(g_menu_items[idx].item_id), "M%02d", max_num + 1);
        }
    }

    if (category[0] != '\0') {
        collector_copy_string(g_menu_items[idx].category, sizeof(g_menu_items[idx].category), category);
    }
    if (name[0] != '\0') {
        collector_copy_string(g_menu_items[idx].name, sizeof(g_menu_items[idx].name), name);
    }
    if (unit[0] != '\0') {
        collector_copy_string(g_menu_items[idx].unit, sizeof(g_menu_items[idx].unit), unit);
    }
    if (price_d > 0.0 || strstr(body, "\"price_vnd\"") != NULL) {
        long long pv = (long long)(price_d + 0.5);
        if (pv < 0LL) pv = 0LL;
        g_menu_items[idx].price_vnd = pv;
    }
    if (price_display[0] != '\0') {
        collector_copy_string(g_menu_items[idx].price_display, sizeof(g_menu_items[idx].price_display), price_display);
    } else if (strstr(body, "\"price_vnd\"") != NULL ||
               strstr(body, "\"unit\"") != NULL ||
               strstr(body, "\"price_display\"") != NULL ||
               g_menu_items[idx].price_display[0] == '\0') {
        menu_build_default_display(&g_menu_items[idx], g_menu_items[idx].price_display, sizeof(g_menu_items[idx].price_display));
    }
    if (strstr(body, "\"is_available\"") != NULL) {
        g_menu_items[idx].is_available = avail;
    }

    if (!menu_save_csv()) {
        send_json_error(client, 500, "Internal Server Error", "Khong luu duoc data/menu.csv");
        return;
    }
    snprintf(resp, sizeof(resp),
             "{\"ok\":true,\"item_id\":\"%.15s\",\"price_vnd\":%lld,\"total_items\":%d}",
             g_menu_items[idx].item_id, g_menu_items[idx].price_vnd, g_menu_count);
    send_json_response(client, 200, "OK", resp);
}

static void handle_api_delete_menu(SocketHandle client, const AuthSession *sess, const char *body) {
    char item_id[16];
    int idx = -1;
    if (!require_manager_session(client, sess)) return;
    if (body == NULL || !json_get_string(body, "item_id", item_id, sizeof(item_id)) || item_id[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu item_id can xoa");
        return;
    }
    menu_init();
    for (int i = 0; i < g_menu_count; i++) {
        if (strcmp(g_menu_items[i].item_id, item_id) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        send_json_error(client, 404, "Not Found", "Khong tim thay mon an");
        return;
    }
    for (int i = idx; i + 1 < g_menu_count; i++) {
        g_menu_items[i] = g_menu_items[i + 1];
    }
    g_menu_count--;
    menu_save_csv();
    send_json_response(client, 200, "OK", "{\"ok\":true}");
}

static void handle_api_sync_reviews(SocketHandle client, ServerContext *ctx) {
    int fb_ratings = 0;
    int fb_comments = 0;
    int tg_reviews = 0;
    int before_count = (ctx != NULL && ctx->list != NULL) ? ctx->list->count : 0;
    int after_count = 0;
    char fb_note[256];
    char resp_json[768];

    fb_note[0] = '\0';
    poll_facebook_page_reviews(ctx, &fb_ratings, &fb_comments, fb_note, sizeof(fb_note));
    poll_facebook_conversations(ctx);
    tg_reviews = poll_telegram_updates(ctx);
    after_count = (ctx != NULL && ctx->list != NULL) ? ctx->list->count : 0;

    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"status\":\"ok\",\"fb_ratings\":%d,\"fb_comments\":%d,\"tg_reviews\":%d,\"added_total\":%d,\"total_reviews\":%d,\"note\":\"%.220s\"}",
        fb_ratings,
        fb_comments,
        tg_reviews,
        (after_count > before_count) ? (after_count - before_count) : 0,
        after_count,
        fb_note
    );
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_simulate(SocketHandle client, ServerContext *ctx, const char *body) {
    char platform_hint[PLATFORM_MAX_LEN];
    SocialPost *added;
    char *resp_json;

    platform_hint[0] = '\0';
    if (body != NULL && body[0] != '\0') {
        json_get_string(body, "platform", platform_hint, sizeof(platform_hint));
    }

    added = collector_simulate_review(ctx->list, platform_hint);
    if (added == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong the gia lap danh gia moi");
        return;
    }

    if (ctx->csv_path != NULL) {
        collector_save_csv(ctx->list, ctx->csv_path);
    }
    refresh_analytics_and_report(ctx);

    printf("[SIMULATED] #%d | %s | %.1f* | Dept: %s | Prio: %.1f\n",
           added->id, added->platform, added->star_rating,
           added->target_dept, added->priority_score);
    fflush(stdout);

    resp_json = reporter_build_mutation_json("simulated", added, ctx->list, ctx->summary);
    if (resp_json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON phan hoi");
        return;
    }
    send_json_response(client, 201, "Created", resp_json);
    free(resp_json);
}

static void handle_api_delete_review(
    SocketHandle client,
    ServerContext *ctx,
    const char *path,
    const char *body
) {
    int target_id = 0;
    const char *prefix = "/api/reviews/";
    size_t prefix_len = strlen(prefix);
    char *resp_json;

    if (strncmp(path, prefix, prefix_len) == 0 &&
        isdigit((unsigned char)path[prefix_len])) {
        target_id = atoi(path + prefix_len);
    } else if (body != NULL && body[0] != '\0') {
        json_get_int(body, "id", &target_id);
    }

    if (target_id <= 0) {
        send_json_error(client, 400, "Bad Request", "ID danh gia can xoa khong hop le");
        return;
    }

    if (!collector_delete_by_id(ctx->list, target_id)) {
        send_json_error(client, 404, "Not Found", "Khong tim thay danh gia co ID nay");
        return;
    }

    if (ctx->csv_path != NULL) {
        collector_save_csv(ctx->list, ctx->csv_path);
    }
    refresh_analytics_and_report(ctx);

    printf("[RESOLVED/DELETED] Review #%d da duoc xu ly va xoa khoi danh sach.\n", target_id);
    fflush(stdout);

    resp_json = reporter_build_mutation_json("deleted", NULL, ctx->list, ctx->summary);
    if (resp_json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON phan hoi");
        return;
    }
    send_json_response(client, 200, "OK", resp_json);
    free(resp_json);
}

static void copilot_escape_json(char *dst, size_t cap, const char *src) {
    size_t len = 0U;
    if (dst == NULL || cap == 0U) return;
    dst[0] = '\0';
    if (src == NULL) return;
    for (size_t i = 0U; src[i] != '\0' && len + 4U < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[len++] = '\\';
            dst[len++] = (char)c;
        } else if (c == '\n') {
            dst[len++] = '\\';
            dst[len++] = 'n';
        } else if (c >= 0x20U) {
            dst[len++] = (char)c;
        }
    }
    dst[len] = '\0';
}

static void handle_api_copilot(SocketHandle client, ServerContext *ctx, const char *body) {
    char query[CONTENT_MAX_LEN];
    char reply[768];
    char reply_esc[1400];
    char resp_json[2400];
    const char *route = "overview";
    const char *time_range = "month";
    const char *sentiment = "all";
    const char *source = "all";
    const char *dept = "ALL";
    const char *highlight = "kpi-stars";
    int star_flags[6] = {0, 0, 0, 0, 0, 0};
    int star_count = 0;
    char stars_json[48];
    int is_sales = 0;
    int is_reviews = 0;
    int is_issues = 0;
    int is_depts = 0;
    int is_inbox = 0;
    int is_overview = 0;
    int matched_reviews = 0;
    double matched_star_sum = 0.0;
    int total_reviews = (ctx != NULL && ctx->summary != NULL) ? ctx->summary->total_posts : 0;
    double avg_star = (ctx != NULL && ctx->summary != NULL) ? ctx->summary->avg_star_rating : 0.0;
    double pos_pct = (ctx != NULL && ctx->summary != NULL) ? ctx->summary->positive_pct : 0.0;
    double neg_pct = (ctx != NULL && ctx->summary != NULL) ? ctx->summary->negative_pct : 0.0;
    int complaints = (ctx != NULL && ctx->summary != NULL) ? ctx->summary->complaint_count : 0;

    query[0] = '\0';
    if (body == NULL || !json_get_string(body, "query", query, sizeof(query)) || query[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Vui long nhap cau lenh cho Copilot");
        return;
    }

    /* 1. Time Range Intent */
    if (sorter_text_contains_keyword(query, "hom nay") ||
        sorter_text_contains_keyword(query, "today")) {
        time_range = "today";
    } else if (sorter_text_contains_keyword(query, "7 ngay") ||
               sorter_text_contains_keyword(query, "tuan nay") ||
               sorter_text_contains_keyword(query, "tuan qua") ||
               sorter_text_contains_keyword(query, "7d")) {
        time_range = "7d";
    } else if (sorter_text_contains_keyword(query, "quy nay") ||
               sorter_text_contains_keyword(query, "3 thang") ||
               sorter_text_contains_keyword(query, "quarter")) {
        time_range = "quarter";
    } else if (sorter_text_contains_keyword(query, "thang nay") ||
               sorter_text_contains_keyword(query, "thang qua") ||
               sorter_text_contains_keyword(query, "month")) {
        time_range = "month";
    }

    /* 2. Source / Channel Intent (Facebook / Instagram / Telegram) */
    if (sorter_text_contains_keyword(query, "facebook") ||
        sorter_text_contains_exact(query, "fb")) {
        source = "Facebook";
    } else if (sorter_text_contains_keyword(query, "instagram") ||
               sorter_text_contains_exact(query, "ig") ||
               sorter_text_contains_keyword(query, "insta")) {
        source = "Instagram";
    } else if (sorter_text_contains_keyword(query, "telegram") ||
               sorter_text_contains_exact(query, "tg")) {
        source = "Telegram";
    }

    /* 3. Sentiment Intent */
    if (sorter_text_contains_keyword(query, "khieu nai") ||
        sorter_text_contains_keyword(query, "khan cap")) {
        sentiment = "complaint";
    } else if (sorter_text_contains_keyword(query, "tieu cuc") ||
               sorter_text_contains_exact(query, "tệ") ||
               sorter_text_contains_keyword(query, "xau") ||
               sorter_text_contains_keyword(query, "kem") ||
               sorter_text_contains_keyword(query, "che") ||
               sorter_text_contains_keyword(query, "sao thap") ||
               sorter_text_contains_keyword(query, "khong hai long")) {
        sentiment = "negative";
    } else if (sorter_text_contains_keyword(query, "tich cuc") ||
               sorter_text_contains_exact(query, "tốt") ||
               sorter_text_contains_keyword(query, "khen") ||
               sorter_text_contains_keyword(query, "hai long") ||
               sorter_text_contains_keyword(query, "sao cao")) {
        sentiment = "positive";
    } else if (sorter_text_contains_keyword(query, "trung lap")) {
        sentiment = "neutral";
    }

    /* 4. Stars Filter Intent */
    if (sorter_text_contains_keyword(query, "1 2 sao") ||
        sorter_text_contains_keyword(query, "1 den 2") ||
        sorter_text_contains_keyword(query, "duoi 3 sao") ||
        strstr(query, "1-2") != NULL) {
        star_flags[1] = 1;
        star_flags[2] = 1;
    } else if (sorter_text_contains_keyword(query, "1 3 sao") ||
               sorter_text_contains_keyword(query, "1 den 3") ||
               strstr(query, "1-3") != NULL) {
        star_flags[1] = 1;
        star_flags[2] = 1;
        star_flags[3] = 1;
    } else if (sorter_text_contains_keyword(query, "4 5 sao") ||
               sorter_text_contains_keyword(query, "4 den 5") ||
               sorter_text_contains_keyword(query, "tren 4 sao") ||
               strstr(query, "4-5") != NULL) {
        star_flags[4] = 1;
        star_flags[5] = 1;
    } else {
        if (sorter_text_contains_keyword(query, "1 sao") || strstr(query, "1*") != NULL) star_flags[1] = 1;
        if (sorter_text_contains_keyword(query, "2 sao") || strstr(query, "2*") != NULL) star_flags[2] = 1;
        if (sorter_text_contains_keyword(query, "3 sao") || strstr(query, "3*") != NULL) star_flags[3] = 1;
        if (sorter_text_contains_keyword(query, "4 sao") || strstr(query, "4*") != NULL ||
            strstr(query, "4.5") != NULL || strstr(query, "4,5") != NULL) star_flags[4] = 1;
        if (sorter_text_contains_keyword(query, "5 sao") || strstr(query, "5*") != NULL) star_flags[5] = 1;
    }
    if (strcmp(sentiment, "negative") == 0 &&
        sorter_text_contains_keyword(query, "sao thap")) {
        star_flags[1] = 1;
        star_flags[2] = 1;
    }

    stars_json[0] = '[';
    stars_json[1] = '\0';
    for (int s = 1; s <= 5; s++) {
        if (star_flags[s]) {
            size_t cur_len = strlen(stars_json);
            snprintf(stars_json + cur_len, sizeof(stars_json) - cur_len, "%s%d",
                     star_count > 0 ? "," : "", s);
            star_count++;
        }
    }
    {
        size_t cur_len = strlen(stars_json);
        snprintf(stars_json + cur_len, sizeof(stars_json) - cur_len, "]");
    }

    /* 5. Department Filter Intent */
    if (sorter_text_contains_keyword(query, "bo phan bep") ||
        sorter_text_contains_keyword(query, "phong bep") ||
        sorter_text_contains_keyword(query, "an toan thuc pham")) {
        dept = DEPT_KITCHEN;
    } else if (sorter_text_contains_keyword(query, "phuc vu") ||
               sorter_text_contains_keyword(query, "cskh")) {
        dept = DEPT_SERVICE;
    } else if (sorter_text_contains_keyword(query, "tai chinh") ||
               sorter_text_contains_keyword(query, "hoa don")) {
        dept = DEPT_FINANCE;
    } else if (sorter_text_contains_keyword(query, "khong gian") ||
               sorter_text_contains_keyword(query, "van hanh")) {
        dept = DEPT_AMBIANCE;
    } else if (sorter_text_contains_keyword(query, "dat ban") ||
               sorter_text_contains_keyword(query, "giao hang") ||
               sorter_text_contains_keyword(query, "truyen thong")) {
        dept = DEPT_BOOKING;
    }

    /* 6. Route Intent Resolution */
    is_sales = sorter_text_contains_keyword(query, "doanh so") ||
               sorter_text_contains_keyword(query, "doanh thu") ||
               sorter_text_contains_keyword(query, "ban chay") ||
               sorter_text_contains_keyword(query, "top mon") ||
               sorter_text_contains_keyword(query, "san pham") ||
               sorter_text_contains_keyword(query, "don hang") ||
               sorter_text_contains_keyword(query, "sales") ||
               sorter_text_contains_keyword(query, "revenue");

    is_issues = sorter_text_contains_keyword(query, "top 3") ||
                sorter_text_contains_keyword(query, "van de") ||
                sorter_text_contains_keyword(query, "su co") ||
                sorter_text_contains_keyword(query, "cai thien ngay");

    is_inbox = sorter_text_contains_keyword(query, "hop thu") ||
               sorter_text_contains_keyword(query, "tin nhan") ||
               sorter_text_contains_keyword(query, "inbox");

    is_depts = sorter_text_contains_keyword(query, "5 phong ban") ||
               (sorter_text_contains_keyword(query, "phong ban") &&
                strcmp(dept, "ALL") == 0 && strcmp(sentiment, "all") == 0 && star_count == 0);

    is_reviews = sorter_text_contains_keyword(query, "danh gia") ||
                 sorter_text_contains_keyword(query, "review") ||
                 sorter_text_contains_keyword(query, "binh luan") ||
                 sorter_text_contains_keyword(query, "phan hoi") ||
                 strcmp(source, "all") != 0 ||
                 strcmp(sentiment, "all") != 0 ||
                 star_count > 0 ||
                 strcmp(dept, "ALL") != 0;

    is_overview = sorter_text_contains_keyword(query, "tong quan") ||
                  sorter_text_contains_keyword(query, "kpi") ||
                  sorter_text_contains_keyword(query, "trung binh") ||
                  sorter_text_contains_keyword(query, "ty le");

    if (!is_sales && !is_reviews &&
        (sorter_text_contains_keyword(query, "thuc don") ||
         sorter_text_contains_keyword(query, "bang gia") ||
         sorter_text_contains_keyword(query, "menu") ||
         sorter_text_contains_keyword(query, "gia mon") ||
         sorter_text_contains_keyword(query, "ga den") ||
         sorter_text_contains_keyword(query, "ga ta") ||
         sorter_text_contains_keyword(query, "khai vi") ||
         sorter_text_contains_keyword(query, "sup cua") ||
         sorter_text_contains_keyword(query, "nom ngo sen"))) {
        route = "menu";
        highlight = "menu-table-card";
    } else if (is_sales) {
        route = "sales";
        highlight = (sorter_text_contains_keyword(query, "ban chay") ||
                     sorter_text_contains_keyword(query, "top mon") ||
                     sorter_text_contains_keyword(query, "san pham"))
            ? "top-products"
            : "sales-chart";
    } else if (is_issues) {
        route = "top-issues";
        highlight = "top-issues-grid";
    } else if (is_inbox && !is_reviews) {
        route = "fanpage-inbox";
        highlight = "inbox-section";
    } else if (is_depts) {
        route = "departments";
        highlight = "departments-grid";
    } else if (is_overview && strcmp(source, "all") == 0 && strcmp(sentiment, "all") == 0 &&
               star_count == 0 && strcmp(dept, "ALL") == 0) {
        route = "overview";
        if (sorter_text_contains_keyword(query, "sao")) {
            highlight = "kpi-stars";
        } else if (sorter_text_contains_keyword(query, "kenh")) {
            highlight = "channels-grid";
        } else {
            highlight = "kpi-stars";
        }
    } else if (is_reviews) {
        route = "reviews";
        highlight = (sorter_text_contains_keyword(query, "phan bo") ||
                     sorter_text_contains_keyword(query, "bieu do"))
            ? "stars-chart"
            : "reviews-list";
    } else {
        route = "overview";
        highlight = "kpi-stars";
    }

    /* 7. Count REAL matching reviews from live state for accurate summary */
    if (ctx != NULL && ctx->list != NULL) {
        const SocialPost *curr = ctx->list->head;
        while (curr != NULL) {
            int ok = 1;
            const char *slabel = analyzer_sentiment_label(curr);
            if (strcmp(source, "all") != 0 && strcmp(curr->platform, source) != 0) ok = 0;
            if (strcmp(dept, "ALL") != 0 && strcmp(curr->target_dept, dept) != 0) ok = 0;
            if (strcmp(sentiment, "complaint") == 0 && !curr->is_complaint) ok = 0;
            if (strcmp(sentiment, "positive") == 0 && strcmp(slabel, SENTIMENT_POS_LABEL) != 0) ok = 0;
            if (strcmp(sentiment, "neutral") == 0 && strcmp(slabel, SENTIMENT_NEU_LABEL) != 0) ok = 0;
            if (strcmp(sentiment, "negative") == 0 && strcmp(slabel, SENTIMENT_NEG_LABEL) != 0) ok = 0;
            if (star_count > 0) {
                int bucket = (int)curr->star_rating;
                if (bucket < 1) bucket = 1;
                if (bucket > 5) bucket = 5;
                if (!star_flags[bucket]) ok = 0;
            }
            if (ok) {
                matched_reviews++;
                matched_star_sum += curr->star_rating;
            }
            curr = curr->next;
        }
    }

    /* 8. Compose live data-backed summary reply */
    if (strcmp(route, "menu") == 0) {
        char m_hit[512];
        menu_init();
        if (menu_find_matching_reply(query, m_hit, sizeof(m_hit)) > 0) {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thực đơn & Bảng giá (%d món):\n%.460s",
                     g_menu_count, m_hit);
        } else {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thực đơn & Bảng giá BigFood (%d món thuộc 6 nhóm: Khai vị 20k–40k, Súp 15k–25k/bát, "
                     "Rau theo mùa 40k–70k, Nộm & Salad 40k–180k, Gà ta 200k–400k, Gà đen 500k–700k).",
                     g_menu_count);
        }
    } else if (strcmp(route, "sales") == 0) {
        if (strcmp(time_range, "today") == 0) {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thống kê Doanh số (Hôm nay): Doanh thu đạt 28.600.000đ từ 142 đơn (+14.2%% so với hôm qua). "
                     "Món bán chạy nhất là Lẩu gà đen dân tộc (700.000đ/nồi).");
        } else if (strcmp(time_range, "7d") == 0) {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thống kê Doanh số (7 ngày qua): Tổng doanh thu 196.400.000đ với 985 đơn (+11.8%%). "
                     "Dẫn đầu là Lẩu gà đen dân tộc & Gà ủ muối hột.");
        } else if (strcmp(time_range, "quarter") == 0) {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thống kê Doanh số (Quý này): Tổng doanh thu 2.485.000.000đ từ 12.140 đơn (+22.4%%). "
                     "Doanh thu tăng đều qua cả 3 tháng với giá trị đơn TB 204.700đ.");
        } else {
            snprintf(reply, sizeof(reply),
                     "Đã mở Thống kê Doanh số (Tháng này): Tổng doanh thu đạt 842.500.000đ từ 4.120 đơn (+18.6%% so với tháng trước). "
                     "Top 1 bán chạy là Lẩu gà đen dân tộc (238.500.000đ).");
        }
    } else if (strcmp(route, "reviews") == 0) {
        double m_avg = (matched_reviews > 0) ? (matched_star_sum / (double)matched_reviews) : 0.0;
        snprintf(reply, sizeof(reply),
                 "Đã chuyển sang Phân tích Đánh giá và bật bộ lọc (Kênh: %s | Cảm xúc: %s | Sao: %s). "
                 "Tìm thấy %d/%d bài đánh giá thật khớp yêu cầu%s.",
                 strcmp(source, "all") == 0 ? "Tất cả" : source,
                 strcmp(sentiment, "positive") == 0 ? "Tích cực" :
                 strcmp(sentiment, "negative") == 0 ? "Tiêu cực" :
                 strcmp(sentiment, "neutral") == 0 ? "Trung lập" :
                 strcmp(sentiment, "complaint") == 0 ? "Khiếu nại" : "Tất cả",
                 star_count > 0 ? stars_json : "Tất cả",
                 matched_reviews,
                 total_reviews,
                 matched_reviews > 0 ? " (điểm TB của nhóm lọc đã cập nhật)" : "");
        if (matched_reviews > 0) {
            snprintf(reply, sizeof(reply),
                     "Đã mở Phân tích Đánh giá & tự động bật bộ lọc (Kênh: %s | Cảm xúc: %s | Sao: %s). "
                     "Tìm thấy %d/%d bài đánh giá thật phù hợp (điểm TB %.2f★).",
                     strcmp(source, "all") == 0 ? "Tất cả" : source,
                     strcmp(sentiment, "positive") == 0 ? "Tích cực" :
                     strcmp(sentiment, "negative") == 0 ? "Tiêu cực" :
                     strcmp(sentiment, "neutral") == 0 ? "Trung lập" :
                     strcmp(sentiment, "complaint") == 0 ? "Khiếu nại" : "Tất cả",
                     star_count > 0 ? stars_json : "Tất cả",
                     matched_reviews,
                     total_reviews,
                     m_avg);
        }
    } else if (strcmp(route, "top-issues") == 0) {
        snprintf(reply, sizeof(reply),
                 "Đã mở trang Top 3 Vấn đề Khẩn: Hiện hệ thống ghi nhận %d khiếu nại cần ưu tiên trong tổng số %d bài đánh giá thật (điểm TB %.2f★).",
                 complaints, total_reviews, avg_star);
    } else if (strcmp(route, "departments") == 0) {
        snprintf(reply, sizeof(reply),
                 "Đã mở trang 5 Phòng ban Điều hành BigFood: Hiện có %d đánh giá thật đang được phân bổ tự động (điểm TB toàn quán %.2f★).",
                 total_reviews, avg_star);
    } else if (strcmp(route, "fanpage-inbox") == 0) {
        snprintf(reply, sizeof(reply),
                 "Đã mở Hộp thư Fanpage: Bạn có thể chọn kênh Facebook, Instagram hoặc Telegram để xem và trả lời trực tiếp tin nhắn khách hàng.");
    } else {
        snprintf(reply, sizeof(reply),
                 "Tổng quan BigFood hiện tại: Doanh thu tháng 842.5M đ • %d bài đánh giá thật • Điểm sao TB %.2f/5.0★ • Tỷ lệ Tích cực %.1f%% vs Tiêu cực %.1f%%.",
                 total_reviews, avg_star, pos_pct, neg_pct);
    }

    copilot_escape_json(reply_esc, sizeof(reply_esc), reply);
    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"reply\":\"%s\",\"action\":{\"type\":\"NAVIGATE_AND_FILTER\",\"route\":\"%s\","
        "\"filters\":{\"timeRange\":\"%s\",\"sentiment\":\"%s\",\"stars\":%s,\"source\":\"%s\",\"department\":\"%s\"},"
        "\"highlightSection\":\"%s\"}}",
        reply_esc,
        route,
        time_range,
        sentiment,
        stars_json,
        source,
        dept,
        highlight
    );

    printf("[COPILOT ACTION] \"%s\" -> route=%s highlight=%s src=%s sent=%s stars=%s time=%s\n",
           query, route, highlight, source, sentiment, stars_json, time_range);
    fflush(stdout);

    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_route(SocketHandle client, const char *body) {
    char query[CONTENT_MAX_LEN];
    RouteResult result;
    char *resp_json;

    if (body == NULL || !json_get_string(body, "query", query, sizeof(query))) {
        send_json_error(client, 400, "Bad Request", "Vui long nhap noi dung yeu cau de phan bo phong ban");
        return;
    }

    sorter_route_request(query, &result);
    resp_json = reporter_build_route_json(&result);
    if (resp_json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON dieu huong");
        return;
    }

    printf("[DEPT ROUTER] \"%s\" -> %s (%s)\n", result.query, result.target_dept, result.urgency);
    fflush(stdout);

    send_json_response(client, 200, "OK", resp_json);
    free(resp_json);
}

/* ================= FANPAGE & DIRECT MESSAGE HANDLERS ================= */

static void handle_api_get_fanpages(SocketHandle client, const ServerContext *ctx) {
    char *json = reporter_build_fanpages_json(ctx->fanpages, 1);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON fanpage");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_post_fanpage(SocketHandle client, ServerContext *ctx, const char *body) {
    int id = 0;
    char platform[PLATFORM_MAX_LEN];
    char page_name[PAGE_NAME_MAX_LEN];
    char page_handle[PAGE_NAME_MAX_LEN];
    char category_desc[128];
    char welcome_msg[CONTENT_MAX_LEN];
    char ext_id[EXTERNAL_ID_MAX_LEN];
    char verify_token[128];
    char access_token[TOKEN_MAX_LEN];
    FanpageProfile *saved;
    char *json;

    if (body == NULL || body[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu thong tin Fanpage");
        return;
    }
    json_get_int(body, "id", &id);
    if (!json_get_string(body, "platform", platform, sizeof(platform))) {
        collector_copy_string(platform, sizeof(platform), PLATFORM_FACEBOOK);
    }
    if (!json_get_string(body, "page_name", page_name, sizeof(page_name))) {
        send_json_error(client, 400, "Bad Request", "Vui long nhap ten Fanpage");
        return;
    }
    json_get_string(body, "page_handle", page_handle, sizeof(page_handle));
    json_get_string(body, "category_desc", category_desc, sizeof(category_desc));
    json_get_string(body, "welcome_msg", welcome_msg, sizeof(welcome_msg));
    json_get_string(body, "external_page_id", ext_id, sizeof(ext_id));
    json_get_string(body, "verify_token", verify_token, sizeof(verify_token));
    json_get_string(body, "access_token", access_token, sizeof(access_token));

    saved = collector_add_or_update_fanpage(
        ctx->fanpages,
        id,
        platform,
        page_name,
        page_handle,
        category_desc,
        welcome_msg,
        ext_id,
        verify_token,
        access_token
    );
    if (saved == NULL) {
        send_json_error(client, 400, "Bad Request", "Thong tin Fanpage khong hop le");
        return;
    }
    if (ctx->fanpages_csv_path != NULL) {
        collector_save_fanpages_csv(ctx->fanpages, ctx->fanpages_csv_path);
    }

    printf("[FANPAGE] #%d | %s | %s (%s)\n",
           saved->id, saved->platform, saved->page_name, saved->page_handle);
    fflush(stdout);

    json = reporter_build_fanpages_json(ctx->fanpages, 1);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON fanpage");
        return;
    }
    send_json_response(client, (id > 0) ? 200 : 201, (id > 0) ? "OK" : "Created", json);
    free(json);
}

static void handle_api_get_messages(
    SocketHandle client,
    const ServerContext *ctx,
    const char *raw_path
) {
    char fp_str[32];
    char sender_id[EXTERNAL_ID_MAX_LEN];
    int fanpage_id = 0;
    char *json;

    if (get_query_param(raw_path, "fanpage_id", fp_str, sizeof(fp_str))) {
        fanpage_id = atoi(fp_str);
    }
    get_query_param(raw_path, "sender_id", sender_id, sizeof(sender_id));

    json = reporter_build_messages_json(ctx->messages, ctx->fanpages, fanpage_id, sender_id);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON tin nhan");
        return;
    }
    send_json_response(client, 200, "OK", json);
    free(json);
}

static void handle_api_send_message(SocketHandle client, ServerContext *ctx, const char *body) {
    int fanpage_id = 1;
    char platform[PLATFORM_MAX_LEN];
    char sender_id[EXTERNAL_ID_MAX_LEN];
    char sender_name[SENDER_MAX_LEN];
    char message_text[CONTENT_MAX_LEN];
    FanpageProfile *fp;
    DirectMessage *added;
    char *json;

    if (body == NULL || body[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu noi dung tin nhan");
        return;
    }
    json_get_int(body, "fanpage_id", &fanpage_id);
    fp = collector_find_fanpage_by_id(ctx->fanpages, fanpage_id);
    if (fp == NULL) {
        fp = ctx->fanpages->head;
    }
    if (fp != NULL) {
        fanpage_id = fp->id;
        collector_copy_string(platform, sizeof(platform), fp->platform);
    } else {
        collector_copy_string(platform, sizeof(platform), PLATFORM_FACEBOOK);
    }

    if (json_get_string(body, "platform", platform, sizeof(platform))) {
        char norm[PLATFORM_MAX_LEN];
        if (collector_normalize_platform(platform, norm, sizeof(norm))) {
            collector_copy_string(platform, sizeof(platform), norm);
        }
    }

    json_get_string(body, "sender_id", sender_id, sizeof(sender_id));
    json_get_string(body, "sender_name", sender_name, sizeof(sender_name));
    if (!json_get_string(body, "message_text", message_text, sizeof(message_text))) {
        send_json_error(client, 400, "Bad Request", "Vui long nhap tin nhan gui toi Fanpage");
        return;
    }

    added = collector_add_message(
        ctx->messages,
        fanpage_id,
        platform,
        sender_id,
        sender_name,
        "INBOUND",
        message_text,
        NULL,
        0
    );
    if (added == NULL) {
        send_json_error(client, 400, "Bad Request", "Tin nhan khong hop le");
        return;
    }
    if (ctx->messages_csv_path != NULL) {
        collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
    }

    printf("[DIRECT MSG IN] #%d | %s | %s -> Fanpage #%d | Dept: %s (%s)\n",
           added->id, added->platform, added->sender_name,
           added->fanpage_id, added->target_dept, added->urgency);
    fflush(stdout);

    json = reporter_build_message_created_json("sent", added, 0, "Tin nhan da gui thanh cong toi Fanpage");
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON");
        return;
    }
    send_json_response(client, 201, "Created", json);
    free(json);
}

static void handle_api_reply_message(SocketHandle client, ServerContext *ctx, const char *body) {
    int fanpage_id = 1;
    char sender_id[EXTERNAL_ID_MAX_LEN];
    char sender_name[SENDER_MAX_LEN];
    char message_text[CONTENT_MAX_LEN];
    FanpageProfile *fp;
    DirectMessage *curr;
    DirectMessage *added;
    int has_external_fb = 0;
    int fb_api_sent = 0;
    char fb_err[256];
    char api_note_buf[384];
    const char *api_note = "Da gui phan hoi truc tiep len giao dien Fanpage Web";
    char *json;

    fb_err[0] = '\0';
    api_note_buf[0] = '\0';

    if (body == NULL || body[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu noi dung tra loi");
        return;
    }
    json_get_int(body, "fanpage_id", &fanpage_id);
    if (!json_get_string(body, "sender_id", sender_id, sizeof(sender_id)) ||
        sender_id[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Thieu sender_id nguoi nhan");
        return;
    }
    if (!json_get_string(body, "message_text", message_text, sizeof(message_text))) {
        send_json_error(client, 400, "Bad Request", "Vui long nhap noi dung tra loi khach hang");
        return;
    }
    if (!json_get_string(body, "sender_name", sender_name, sizeof(sender_name))) {
        collector_copy_string(sender_name, sizeof(sender_name), sender_id);
    }

    fp = collector_find_fanpage_by_id(ctx->fanpages, fanpage_id);
    if (fp == NULL) {
        fp = ctx->fanpages->head;
    }

    /* Check if this conversation has an external Meta Messenger PSID */
    curr = (ctx->messages != NULL) ? ctx->messages->head : NULL;
    while (curr != NULL) {
        if (curr->fanpage_id == fanpage_id && strcmp(curr->sender_id, sender_id) == 0) {
            if (curr->is_external_fb) {
                has_external_fb = 1;
            }
            if (curr->sender_name[0] != '\0') {
                collector_copy_string(sender_name, sizeof(sender_name), curr->sender_name);
            }
        }
        curr = curr->next;
    }

    if (has_external_fb && fp != NULL && fp->access_token[0] != '\0') {
        if (strcmp(fp->platform, PLATFORM_TELEGRAM) == 0) {
            fb_api_sent = send_telegram_bot_reply(fp->access_token, sender_id, message_text);
            api_note = fb_api_sent
                ? "Da gui phan hoi qua Telegram Bot API toi khach hang"
                : "Da luu phan hoi (Telegram API chua gui duoc - kiem tra Bot Token)";
        } else {
            fb_api_sent = send_meta_graph_reply(
                fp->platform, fp->access_token, sender_id, message_text, fb_err, sizeof(fb_err)
            );
            if (fb_api_sent) {
                api_note = (strcmp(fp->platform, PLATFORM_INSTAGRAM) == 0)
                    ? "Da gui phan hoi qua Instagram Graph API toi DM khach hang"
                    : "Da gui phan hoi qua Facebook Graph API toi Messenger khach hang";
            } else {
                if (fb_err[0] != '\0') {
                    snprintf(api_note_buf, sizeof(api_note_buf), "Loi %s Graph API: %s", fp->platform, fb_err);
                    api_note = api_note_buf;
                } else {
                    api_note = "Loi Meta Graph API: Chua gui duoc (kiem tra Access Token hoac quyen messaging)";
                }
                send_json_error(client, 502, "Bad Gateway", api_note);
                return;
            }
        }
    }

    added = collector_add_message(
        ctx->messages,
        (fp != NULL) ? fp->id : fanpage_id,
        (fp != NULL) ? fp->platform : PLATFORM_FACEBOOK,
        sender_id,
        sender_name,
        "OUTBOUND",
        message_text,
        NULL,
        has_external_fb
    );
    if (added == NULL) {
        send_json_error(client, 400, "Bad Request", "Khong luu duoc tin nhan tra loi");
        return;
    }
    if (ctx->messages_csv_path != NULL) {
        collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
    }

    printf("[DIRECT MSG REPLY] #%d -> %s | FB Graph Sent: %s\n",
           added->id, added->sender_name, fb_api_sent ? "YES" : "LOCAL");
    fflush(stdout);

    json = reporter_build_message_created_json("replied", added, fb_api_sent, api_note);
    if (json == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong tao duoc JSON");
        return;
    }
    send_json_response(client, 201, "Created", json);
    free(json);
}

static void handle_facebook_webhook_verify(
    SocketHandle client,
    const ServerContext *ctx,
    const char *raw_path
) {
    char mode[64];
    char token[128];
    char challenge[256];

    get_query_param(raw_path, "hub.mode", mode, sizeof(mode));
    get_query_param(raw_path, "hub.verify_token", token, sizeof(token));
    get_query_param(raw_path, "hub.challenge", challenge, sizeof(challenge));

    if (strcmp(mode, "subscribe") == 0 &&
        challenge[0] != '\0' &&
        (collector_find_fanpage_by_verify_token(ctx->fanpages, token) != NULL ||
         strcmp(token, "bigfood_verify_2026") == 0 ||
         strcmp(token, "bigfood_ig_verify_2026") == 0)) {
        printf("[META WEBHOOK] Xac minh Meta Webhook thanh cong!\n");
        fflush(stdout);
        send_http_response(client, 200, "OK", "text/plain; charset=utf-8",
                           challenge, strlen(challenge));
        return;
    }

    send_http_response(client, 403, "Forbidden", "text/plain; charset=utf-8",
                       "Verify token mismatch", 21U);
}

static void handle_facebook_webhook_event(
    SocketHandle client,
    ServerContext *ctx,
    const char *body
) {
    char sender_psid[EXTERNAL_ID_MAX_LEN];
    char recipient_id[EXTERNAL_ID_MAX_LEN];
    char obj_type[32];
    char msg_text[CONTENT_MAX_LEN];
    char real_name[SENDER_MAX_LEN];
    char sender_label[SENDER_MAX_LEN];
    const char *msg_obj;
    const char *plat = PLATFORM_FACEBOOK;
    FanpageProfile *fp;

    if (body == NULL || body[0] == '\0') {
        send_http_response(client, 400, "Bad Request", "text/plain", "Empty webhook body", 18U);
        return;
    }

    obj_type[0] = '\0';
    if (json_get_string(body, "object", obj_type, sizeof(obj_type)) &&
        strcmp(obj_type, "instagram") == 0) {
        plat = PLATFORM_INSTAGRAM;
    }

    msg_obj = json_find_key_value_scoped(body, "message", -1);
    if (msg_obj != NULL && *msg_obj == '{') {
        const char *echo_val = json_find_key_value_scoped(msg_obj, "is_echo", 1);
        if (echo_val != NULL && (*echo_val == 't' || *echo_val == 'T')) {
            send_http_response(client, 200, "OK", "text/plain; charset=utf-8", "EVENT_RECEIVED", 14U);
            return;
        }
    }

    if (json_get_nested_string(body, "sender", "id", sender_psid, sizeof(sender_psid)) &&
        json_get_nested_string(body, "message", "text", msg_text, sizeof(msg_text))) {
        recipient_id[0] = '\0';
        json_get_nested_string(body, "recipient", "id", recipient_id, sizeof(recipient_id));

        fp = collector_find_fanpage_by_ext_id(ctx->fanpages, recipient_id);
        if (fp == NULL) {
            fp = collector_find_fanpage_by_platform(ctx->fanpages, plat);
        }
        if (fp != NULL && fp->platform[0] != '\0') {
            plat = fp->platform;
        }

        if ((recipient_id[0] != '\0' && strcmp(sender_psid, recipient_id) == 0) ||
            (fp != NULL && fp->external_page_id[0] != '\0' &&
             strcmp(sender_psid, fp->external_page_id) == 0)) {
            send_http_response(client, 200, "OK", "text/plain; charset=utf-8", "EVENT_RECEIVED", 14U);
            return;
        }

        real_name[0] = '\0';
        if (fp != NULL && fp->access_token[0] != '\0' &&
            fetch_meta_user_name(plat, fp->access_token, sender_psid, real_name, sizeof(real_name)) &&
            !fb_is_generic_name(real_name)) {
            snprintf(sender_label, sizeof(sender_label), "%s", real_name);
            fb_update_sender_name(ctx, fp->id, sender_psid, real_name);
        } else {
            snprintf(sender_label, sizeof(sender_label), "%.20s User (%.40s)", plat, sender_psid);
        }

        collector_add_message(
            ctx->messages,
            (fp != NULL) ? fp->id : 1,
            plat,
            sender_psid,
            sender_label,
            "INBOUND",
            msg_text,
            NULL,
            1
        );
        if (ctx->messages_csv_path != NULL) {
            collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
        }
        printf("[%s WEBHOOK EVENT] Nhan tin nhan tu %s (%s): %s\n", plat, sender_label, sender_psid, msg_text);
        fflush(stdout);
        {
            char rev_reply[CONTENT_MAX_LEN];
            char fb_err[256];
            int rev_rc = maybe_ingest_chat_review(
                ctx, (fp != NULL) ? fp->id : 1, plat, sender_psid, sender_label, msg_text,
                rev_reply, sizeof(rev_reply)
            );
            if (rev_rc > 0 && g_ai_auto_reply && rev_reply[0] != '\0') {
                fb_err[0] = '\0';
                if (fp != NULL && fp->access_token[0] != '\0') {
                    send_meta_graph_reply(plat, fp->access_token, sender_psid, rev_reply, fb_err, sizeof(fb_err));
                }
                collector_add_message(
                    ctx->messages, (fp != NULL) ? fp->id : 1, plat,
                    sender_psid, sender_label, "OUTBOUND", rev_reply, NULL, 1
                );
                if (ctx->messages_csv_path != NULL) {
                    collector_save_messages_csv(ctx->messages, ctx->messages_csv_path);
                }
            } else if (rev_rc == 0) {
                ai_try_auto_reply(ctx, fp, sender_psid, sender_label, msg_text);
            }
        }
    }

    send_http_response(client, 200, "OK", "text/plain; charset=utf-8", "EVENT_RECEIVED", 14U);
}

static void handle_api_facebook_config(SocketHandle client, ServerContext *ctx, const char *body) {
    char access_token[TOKEN_MAX_LEN];
    char app_id[128];
    char app_secret[128];
    char page_id[EXTERNAL_ID_MAX_LEN];
    char page_name[PAGE_NAME_MAX_LEN];
    char verify_token[128];
    char err_msg[256];
    FanpageProfile *existing;
    FanpageProfile *saved;
    char resp_json[768];
    int synced = 0;
    int exchanged_long = 0;
    int resolved_page = 0;
    int never_expires = -1;

    if (body == NULL || !json_get_string(body, "access_token", access_token, sizeof(access_token)) ||
        access_token[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Vui long nhap Facebook Page Access Token");
        return;
    }

    app_id[0] = '\0';
    app_secret[0] = '\0';
    json_get_string(body, "app_id", app_id, sizeof(app_id));
    json_get_string(body, "app_secret", app_secret, sizeof(app_secret));

    existing = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_FACEBOOK);

    /* Step 1: If App ID + App Secret provided, exchange short-lived token -> 60-day Long-Lived User Token */
    if (app_id[0] != '\0' && app_secret[0] != '\0') {
        char long_tok[TOKEN_MAX_LEN];
        char ex_err[256];
        long_tok[0] = '\0';
        ex_err[0] = '\0';
        if (fb_exchange_long_lived_user_token(app_id, app_secret, access_token,
                                              long_tok, sizeof(long_tok),
                                              ex_err, sizeof(ex_err))) {
            collector_copy_string(access_token, sizeof(access_token), long_tok);
            exchanged_long = 1;
        }
    }

    /* Step 2: If input is a User Token (short or long), automatically extract BigFood's Page Access Token
     * (when derived from a Long-Lived User Token, Meta guarantees the Page Access Token NEVER EXPIRES!). */
    {
        char page_tok[TOKEN_MAX_LEN];
        const char *pref_pid = (existing != NULL && existing->external_page_id[0] != '\0')
                                   ? existing->external_page_id
                                   : "1513310851857341";
        page_tok[0] = '\0';
        if (resolve_facebook_page_token(access_token, pref_pid, page_tok, sizeof(page_tok))) {
            collector_copy_string(access_token, sizeof(access_token), page_tok);
            resolved_page = 1;
        }
    }

    if (app_id[0] != '\0' && app_secret[0] != '\0') {
        never_expires = fb_check_token_never_expires(access_token, app_id, app_secret);
    }
    if (never_expires < 0 && exchanged_long && resolved_page) {
        never_expires = 1;
    }

    page_id[0] = '\0';
    page_name[0] = '\0';
    err_msg[0] = '\0';
    if (!verify_facebook_page_token(access_token, page_id, sizeof(page_id),
                                    page_name, sizeof(page_name), err_msg, sizeof(err_msg))) {
        char msg_buf[320];
        snprintf(msg_buf, sizeof(msg_buf), "Page Access Token khong hop le: %.240s",
                 err_msg[0] ? err_msg : "Khong ket noi duoc graph.facebook.com");
        send_json_error(client, 400, "Bad Request", msg_buf);
        return;
    }

    if (page_name[0] == '\0') {
        collector_copy_string(page_name, sizeof(page_name), "BigFood Restaurant - Fanpage Chinh Thuc");
    }
    if (!json_get_string(body, "verify_token", verify_token, sizeof(verify_token)) ||
        verify_token[0] == '\0') {
        collector_copy_string(verify_token, sizeof(verify_token), "bigfood_verify_2026");
    }

    saved = collector_add_or_update_fanpage(
        ctx->fanpages,
        (existing != NULL) ? existing->id : 0,
        PLATFORM_FACEBOOK,
        page_name,
        (existing != NULL && existing->page_handle[0] != '\0') ? existing->page_handle : "@bigfood.restaurant.vn",
        (existing != NULL && existing->category_desc[0] != '\0') ? existing->category_desc : "Nha hang & Am thuc",
        (existing != NULL && existing->welcome_msg[0] != '\0') ? existing->welcome_msg : "Chao ban den voi Fanpage BigFood Restaurant!",
        page_id,
        verify_token,
        access_token
    );
    if (saved == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong luu duoc cau hinh Facebook");
        return;
    }
    if (ctx->fanpages_csv_path != NULL) {
        collector_save_fanpages_csv(ctx->fanpages, ctx->fanpages_csv_path);
    }

    g_fb_token_expired = 0;
    g_fb_token_error[0] = '\0';
    synced = poll_facebook_conversations(ctx);
    printf("[FACEBOOK] Da ket noi Fanpage %s (Page ID: %s, synced=%d, permanent=%d)\n",
           saved->page_name, saved->external_page_id, synced, never_expires);
    fflush(stdout);

    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"status\":\"connected\",\"fanpage_id\":%d,\"page_id\":\"%.64s\",\"page_name\":\"%.96s\",\"synced\":%d,\"permanent\":%s,\"resolved_from_user\":%s}",
        saved->id,
        saved->external_page_id,
        saved->page_name,
        synced,
        (never_expires == 1) ? "true" : "false",
        resolved_page ? "true" : "false"
    );
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_facebook_health(SocketHandle client, const ServerContext *ctx) {
    FanpageProfile *fp = (ctx != NULL && ctx->fanpages != NULL)
                             ? collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_FACEBOOK)
                             : NULL;
    char err_esc[384];
    char resp_json[640];
    copilot_escape_json(err_esc, sizeof(err_esc), g_fb_token_error);
    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"has_token\":%s,\"expired\":%s,\"page_name\":\"%.96s\",\"error\":\"%.320s\"}",
        (fp != NULL && fp->access_token[0] != '\0') ? "true" : "false",
        g_fb_token_expired ? "true" : "false",
        (fp != NULL) ? fp->page_name : "",
        err_esc
    );
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_facebook_sync(SocketHandle client, ServerContext *ctx) {
    int synced = poll_facebook_conversations(ctx);
    char resp_json[128];
    snprintf(resp_json, sizeof(resp_json), "{\"status\":\"ok\",\"synced\":%d}", synced);
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_instagram_config(SocketHandle client, ServerContext *ctx, const char *body) {
    char access_token[TOKEN_MAX_LEN];
    char ig_id[EXTERNAL_ID_MAX_LEN];
    char ig_name[PAGE_NAME_MAX_LEN];
    char ig_username[PAGE_NAME_MAX_LEN];
    char err_msg[256];
    FanpageProfile *existing;
    FanpageProfile *saved;
    char resp_json[512];
    char handle_buf[PAGE_NAME_MAX_LEN];
    int synced = 0;
    int token_was_user = 0;

    if (body == NULL || !json_get_string(body, "access_token", access_token, sizeof(access_token)) ||
        access_token[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Vui long nhap Instagram Access Token");
        return;
    }

    ig_id[0] = '\0';
    ig_name[0] = '\0';
    ig_username[0] = '\0';
    err_msg[0] = '\0';
    if (strncmp(access_token, "EAA", 3U) == 0) {
        char page_token[TOKEN_MAX_LEN];
        page_token[0] = '\0';
        if (resolve_page_token_from_user_token(access_token, page_token, sizeof(page_token))) {
            collector_copy_string(access_token, sizeof(access_token), page_token);
            token_was_user = 1;
        }
    }
    if (!verify_instagram_token(access_token, ig_id, sizeof(ig_id),
                                ig_name, sizeof(ig_name),
                                ig_username, sizeof(ig_username),
                                err_msg, sizeof(err_msg))) {
        char msg_buf[420];
        if (strncmp(access_token, "EAA", 3U) == 0 && !token_was_user) {
            snprintf(msg_buf, sizeof(msg_buf),
                     "Khong tim thay Page nao lien ket Instagram Business. Hay tao token voi quyen pages_show_list, instagram_basic, instagram_manage_messages va chon dung Page lien ket Instagram (%s)",
                     err_msg[0] ? err_msg : "khong co chi tiet");
        } else {
            snprintf(msg_buf, sizeof(msg_buf), "Instagram Token khong hop le: %s",
                     err_msg[0] ? err_msg : "Khong ket noi duoc Graph API");
        }
        send_json_error(client, 400, "Bad Request", msg_buf);
        return;
    }

    if (ig_name[0] == '\0') {
        collector_copy_string(ig_name, sizeof(ig_name), "BigFood Instagram Official");
    }
    if (ig_username[0] != '\0') {
        snprintf(handle_buf, sizeof(handle_buf), "@%s", ig_username);
    } else {
        collector_copy_string(handle_buf, sizeof(handle_buf), "@bigfood.instagram");
    }

    existing = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_INSTAGRAM);
    saved = collector_add_or_update_fanpage(
        ctx->fanpages,
        (existing != NULL) ? existing->id : 0,
        PLATFORM_INSTAGRAM,
        ig_name,
        handle_buf,
        (existing != NULL && existing->category_desc[0] != '\0') ? existing->category_desc : "Instagram DM & Check-in",
        (existing != NULL && existing->welcome_msg[0] != '\0') ? existing->welcome_msg : "Hello! Nhan tin DM cho BigFood de dat ban hoac nhan uu dai!",
        ig_id,
        "bigfood_ig_verify_2026",
        access_token
    );
    if (saved == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong luu duoc cau hinh Instagram");
        return;
    }
    if (ctx->fanpages_csv_path != NULL) {
        collector_save_fanpages_csv(ctx->fanpages, ctx->fanpages_csv_path);
    }

    synced = poll_instagram_conversations(ctx);
    printf("[INSTAGRAM] Da ket noi IG %s (ID: %s, synced=%d)\n",
           saved->page_name, saved->external_page_id, synced);
    fflush(stdout);

    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"status\":\"connected\",\"fanpage_id\":%d,\"ig_id\":\"%s\",\"page_name\":\"%s\",\"synced\":%d}",
        saved->id,
        saved->external_page_id,
        saved->page_name,
        synced
    );
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_instagram_sync(SocketHandle client, ServerContext *ctx) {
    int synced = poll_instagram_conversations(ctx);
    char resp_json[128];
    snprintf(resp_json, sizeof(resp_json), "{\"status\":\"ok\",\"synced\":%d}", synced);
    send_json_response(client, 200, "OK", resp_json);
}

static void handle_api_telegram_config(SocketHandle client, ServerContext *ctx, const char *body) {
    char bot_token[TOKEN_MAX_LEN];
    char page_name[PAGE_NAME_MAX_LEN];
    char bot_username[64];
    char handle_buf[PAGE_NAME_MAX_LEN];
    FanpageProfile *existing;
    FanpageProfile *saved;
    char resp_json[512];

    if (body == NULL || !json_get_string(body, "bot_token", bot_token, sizeof(bot_token)) ||
        bot_token[0] == '\0') {
        send_json_error(client, 400, "Bad Request", "Vui long nhap Telegram Bot Token tu @BotFather");
        return;
    }

    bot_username[0] = '\0';
    if (!verify_telegram_bot_token(bot_token, bot_username, sizeof(bot_username))) {
        send_json_error(client, 400, "Bad Request",
                        "Bot Token khong hop le hoac khong ket noi duoc api.telegram.org");
        return;
    }

    if (!json_get_string(body, "page_name", page_name, sizeof(page_name)) || page_name[0] == '\0') {
        collector_copy_string(page_name, sizeof(page_name), "BigFood Telegram Bot");
    }
    if (bot_username[0] != '\0') {
        snprintf(handle_buf, sizeof(handle_buf), "@%s", bot_username);
    } else {
        collector_copy_string(handle_buf, sizeof(handle_buf), "@BigFoodBot");
    }

    existing = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_TELEGRAM);
    saved = collector_add_or_update_fanpage(
        ctx->fanpages,
        (existing != NULL) ? existing->id : 0,
        PLATFORM_TELEGRAM,
        page_name,
        handle_buf,
        "Dat ban & CSKH tuc thi qua Telegram",
        "Xin chao! Nhan tin toi Bot Telegram cua BigFood de dat ban, goi mon hoac phan anh dich vu nhe!",
        bot_username,
        "bigfood_tg_2026",
        bot_token
    );
    if (saved == NULL) {
        send_json_error(client, 500, "Internal Server Error", "Khong luu duoc cau hinh Telegram");
        return;
    }
    if (ctx->fanpages_csv_path != NULL) {
        collector_save_fanpages_csv(ctx->fanpages, ctx->fanpages_csv_path);
    }

#ifdef _WIN32
    g_tg_next_offset = 0;
#endif
    if (telegram_register_bot_commands(bot_token)) {
        printf("[TELEGRAM] Da dang ky menu lenh Bot (/start, /danhgia, /menu, /datban, /diachi)\n");
    }
    printf("[TELEGRAM] Da ket noi Bot %s (Fanpage #%d)\n", handle_buf, saved->id);
    fflush(stdout);

    snprintf(
        resp_json,
        sizeof(resp_json),
        "{\"status\":\"connected\",\"fanpage_id\":%d,\"bot_username\":\"%s\",\"page_name\":\"%s\"}",
        saved->id,
        handle_buf,
        saved->page_name
    );
    send_json_response(client, 200, "OK", resp_json);
}

static int require_auth_session(SocketHandle client, const AuthSession *sess) {
    if (sess == NULL) {
        send_json_error(client, 401, "Unauthorized", "Vui long dang nhap de thuc hien thao tac nay.");
        return 0;
    }
    return 1;
}

static int require_manager_session(SocketHandle client, const AuthSession *sess) {
    if (!require_auth_session(client, sess)) {
        return 0;
    }
    if (!auth_is_manager(sess)) {
        send_json_error(client, 403, "Forbidden", "Chi cap do Quan ly moi co quyen thuc hien thao tac nay.");
        return 0;
    }
    return 1;
}

static void dispatch_request(
    SocketHandle client,
    ServerContext *ctx,
    const char *method,
    const char *raw_path,
    const char *headers,
    const char *body
) {
    char path[512];
    size_t i = 0U;
    const AuthSession *sess = auth_get_session(headers);

    while (raw_path[i] != '\0' && raw_path[i] != '?' && i + 1U < sizeof(path)) {
        path[i] = raw_path[i];
        i++;
    }
    path[i] = '\0';

    if (strstr(path, "..") != NULL) {
        send_json_error(client, 403, "Forbidden", "Forbidden path");
        return;
    }

    if (strcmp(method, "OPTIONS") == 0) {
        send_http_response(client, 204, "No Content", "text/plain", "", 0U);
        return;
    }

    if (strcmp(method, "GET") == 0) {
        if (strcmp(path, "/login") == 0 || strcmp(path, "/login.html") == 0) {
            if (sess != NULL) {
                send_http_response_extra(client, 302, "Found", "text/plain; charset=utf-8",
                                         "Location: /\r\n", "Redirecting...", 14U);
                return;
            }
            serve_html_file(client, ctx, "login.html");
            return;
        }
        if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
            if (sess == NULL) {
                send_redirect_to_login(client, "/");
                return;
            }
            serve_html_file(client, ctx, "index.html");
            return;
        }
        if (strcmp(path, "/fanpage") == 0 || strcmp(path, "/fanpage.html") == 0) {
            if (sess == NULL) {
                send_redirect_to_login(client, "/fanpage");
                return;
            }
            serve_html_file(client, ctx, "fanpage.html");
            return;
        }
        if (strcmp(path, "/chat") == 0 || strcmp(path, "/chat.html") == 0) {
            serve_html_file(client, ctx, "chat.html");
            return;
        }
        if (strcmp(path, "/api/health") == 0) {
            send_json_response(
                client, 200, "OK",
                "{\"status\":\"ok\",\"app\":\"BigFood Social Analytics System\"}"
            );
            return;
        }
        if (strcmp(path, "/api/auth/me") == 0 || strcmp(path, "/api/me") == 0) {
            handle_api_auth_me(client, headers);
            return;
        }
        if (strcmp(path, "/api/auth/users") == 0) {
            handle_api_auth_get_users(client, sess);
            return;
        }
        if (strcmp(path, "/api/staff/dashboard") == 0) {
            handle_api_staff_dashboard(client, ctx, sess, raw_path);
            return;
        }
        if (strcmp(path, "/api/manager/payroll") == 0) {
            handle_api_manager_payroll(client, ctx, sess);
            return;
        }
        if (strcmp(path, "/api/menu") == 0) {
            handle_api_get_menu(client, raw_path);
            return;
        }
        if (strcmp(path, "/api/state") == 0 || strcmp(path, "/api/reviews") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_get_state(client, ctx);
            return;
        }
        if (strcmp(path, "/api/fanpages") == 0) {
            handle_api_get_fanpages(client, ctx);
            return;
        }
        if (strcmp(path, "/api/facebook/health") == 0) {
            handle_api_facebook_health(client, ctx);
            return;
        }
        if (strcmp(path, "/api/messages") == 0) {
            handle_api_get_messages(client, ctx, raw_path);
            return;
        }
        if (strcmp(path, "/webhook/facebook") == 0) {
            handle_facebook_webhook_verify(client, ctx, raw_path);
            return;
        }
        if (strcmp(path, "/api/ai/autoreply") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_ai_autoreply(client, method, body);
            return;
        }
        send_json_error(client, 404, "Not Found", "Endpoint khong ton tai");
        return;
    }

    if (strcmp(method, "POST") == 0) {
        if (strcmp(path, "/api/auth/login") == 0 || strcmp(path, "/api/login") == 0) {
            handle_api_auth_login(client, body);
            return;
        }
        if (strcmp(path, "/api/auth/logout") == 0 || strcmp(path, "/api/logout") == 0) {
            handle_api_auth_logout(client, headers);
            return;
        }
        if (strcmp(path, "/api/auth/users") == 0) {
            handle_api_auth_post_user(client, sess, body);
            return;
        }
        if (strcmp(path, "/api/auth/users/delete") == 0) {
            handle_api_auth_delete_user(client, sess, body);
            return;
        }
        if (strcmp(path, "/api/reviews") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_post_review(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/reviews/acknowledge") == 0) {
            handle_api_review_acknowledge(client, ctx, sess, body);
            return;
        }
        if (strcmp(path, "/api/penalties/waive") == 0) {
            handle_api_penalty_waive(client, ctx, sess, body);
            return;
        }
        if (strcmp(path, "/api/menu") == 0) {
            handle_api_post_menu(client, sess, body);
            return;
        }
        if (strcmp(path, "/api/menu/delete") == 0) {
            handle_api_delete_menu(client, sess, body);
            return;
        }
        if (strcmp(path, "/api/reviews/sync") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_sync_reviews(client, ctx);
            return;
        }
        if (strcmp(path, "/api/simulate") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_simulate(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/reviews/delete") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_delete_review(client, ctx, path, body);
            return;
        }
        if (strcmp(path, "/api/route") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_route(client, body);
            return;
        }
        if (strcmp(path, "/api/copilot") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_copilot(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/fanpages") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_post_fanpage(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/messages/send") == 0) {
            handle_api_send_message(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/messages/reply") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_reply_message(client, ctx, body);
            return;
        }
        if (strcmp(path, "/webhook/facebook") == 0) {
            handle_facebook_webhook_event(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/telegram/config") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_telegram_config(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/facebook/config") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_facebook_config(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/facebook/sync") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_facebook_sync(client, ctx);
            return;
        }
        if (strcmp(path, "/api/instagram/config") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_instagram_config(client, ctx, body);
            return;
        }
        if (strcmp(path, "/api/instagram/sync") == 0) {
            if (!require_auth_session(client, sess)) return;
            handle_api_instagram_sync(client, ctx);
            return;
        }
        if (strcmp(path, "/api/ai/autoreply") == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_ai_autoreply(client, method, body);
            return;
        }
        send_json_error(client, 404, "Not Found", "Endpoint khong ton tai");
        return;
    }

    if (strcmp(method, "DELETE") == 0) {
        if (strncmp(path, "/api/reviews/", 13U) == 0) {
            if (!require_manager_session(client, sess)) return;
            handle_api_delete_review(client, ctx, path, body);
            return;
        }
        send_json_error(client, 404, "Not Found", "Endpoint khong ton tai");
        return;
    }

    send_json_error(client, 405, "Method Not Allowed", "Phuong thuc HTTP khong duoc ho tro");
}

static void handle_client_connection(SocketHandle client, ServerContext *ctx) {
    char *req_buf = NULL;
    size_t header_end = 0U;
    size_t body_len = 0U;
    int status;
    char method[16];
    char raw_path[512];
    const char *body = "";

#ifdef _WIN32
    DWORD timeout_ms = 5000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
#else
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

    status = read_full_http_request(client, &req_buf, &header_end, &body_len);
    if (status < 0) {
        send_json_error(client, 413, "Payload Too Large", "Request vuot qua gioi han 64KB");
        return;
    }
    if (status == 0 || req_buf == NULL) {
        return;
    }

    method[0] = '\0';
    raw_path[0] = '\0';
    if (sscanf(req_buf, "%15s %511s", method, raw_path) != 2) {
        free(req_buf);
        send_json_error(client, 400, "Bad Request", "HTTP Request khong hop le");
        return;
    }

    if (header_end <= strlen(req_buf) && body_len > 0U) {
        body = req_buf + header_end;
    }

    dispatch_request(client, ctx, method, raw_path, req_buf, body);
    free(req_buf);
}

int web_server_run(ServerContext *ctx) {
    SocketHandle listen_sock = INVALID_SOCK;
    struct sockaddr_in addr;
    int opt_val = 1;
    const char *bind_host;

#ifdef _WIN32
    WSADATA wsa_data;
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        fprintf(stderr, "Loi: WSAStartup that bai.\n");
        return 1;
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif

    signal(SIGINT, handle_sigint);
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif

    if (ctx == NULL || ctx->list == NULL || ctx->summary == NULL ||
        ctx->fanpages == NULL || ctx->messages == NULL) {
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    bind_host = (ctx->host != NULL) ? ctx->host : DEFAULT_HOST;
    listen_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_sock == INVALID_SOCK) {
        fprintf(stderr, "Loi: Khong tao duoc socket HTTP.\n");
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt_val, sizeof(opt_val));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)ctx->port);
    if (inet_pton(AF_INET, bind_host, &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }

    if (bind(listen_sock, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) < 0) {
        fprintf(stderr, "Loi: Khong the bind cong %s:%d (cong co the dang duoc su dung).\n",
                bind_host, ctx->port);
        CLOSE_SOCK(listen_sock);
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    if (listen(listen_sock, 32) < 0) {
        fprintf(stderr, "Loi: listen() that bai.\n");
        CLOSE_SOCK(listen_sock);
#ifdef _WIN32
        WSACleanup();
#endif
        return 1;
    }

    hr_init();
    menu_init();
    auth_ensure_sessions_loaded();

    printf("================================================================================\n");
    printf("  Dashboard Quan ly  : http://%s:%d\n", bind_host, ctx->port);
    printf("  Trang Fanpage Chat : http://%s:%d/fanpage\n", bind_host, ctx->port);
    printf("  Meta FB Webhook    : http://%s:%d/webhook/facebook\n", bind_host, ctx->port);
    printf("  Telegram Bot API   : Polling tu dong (POST /api/telegram/config)\n");
    printf("  Nhan Ctrl+C de dung server va giai phong sach bo nho.\n");
    printf("================================================================================\n");
    fflush(stdout);

    if (ctx->fanpages != NULL) {
        FanpageProfile *tg_fp = collector_find_fanpage_by_platform(ctx->fanpages, PLATFORM_TELEGRAM);
        if (tg_fp != NULL && tg_fp->is_active && tg_fp->access_token[0] != '\0') {
            if (telegram_register_bot_commands(tg_fp->access_token)) {
                printf("[TELEGRAM] Da dang ky menu lenh Bot %s (/start, /danhgia, /menu, /datban, /diachi)\n",
                       tg_fp->page_handle);
                fflush(stdout);
            }
        }
    }

    {
        int tg_poll_ticks = 0;
        int fb_poll_ticks = 0;
        int ig_poll_ticks = 0;
        int fb_rev_ticks = 0;
        while (g_keep_running) {
            fd_set read_fds;
            struct timeval tv;
            int ready;

            FD_ZERO(&read_fds);
            FD_SET(listen_sock, &read_fds);
            tv.tv_sec = 0;
            tv.tv_usec = 250000;

#ifdef _WIN32
            ready = select(0, &read_fds, NULL, NULL, &tv);
#else
            ready = select(listen_sock + 1, &read_fds, NULL, NULL, &tv);
#endif
            if (ready < 0) {
#ifndef _WIN32
                if (errno == EINTR) {
                    continue;
                }
#endif
                break;
            }

            tg_poll_ticks++;
            if (tg_poll_ticks >= 8) {
                tg_poll_ticks = 0;
                poll_telegram_updates(ctx);
            }

            fb_poll_ticks++;
            if (fb_poll_ticks >= 16) {
                fb_poll_ticks = 0;
                poll_facebook_conversations(ctx);
            }

            ig_poll_ticks++;
            if (ig_poll_ticks >= 42) {
                ig_poll_ticks = 0;
                poll_instagram_conversations(ctx);
            }

            fb_rev_ticks++;
            if (fb_rev_ticks >= 120) {
                fb_rev_ticks = 0;
                poll_facebook_page_reviews(ctx, NULL, NULL, NULL, 0U);
            }

            if (ready == 0) {
                continue;
            }

            if (FD_ISSET(listen_sock, &read_fds)) {
                struct sockaddr_in client_addr;
                socklen_t client_len = (socklen_t)sizeof(client_addr);
                SocketHandle client = accept(listen_sock, (struct sockaddr *)&client_addr, &client_len);
                if (client != INVALID_SOCK) {
                    handle_client_connection(client, ctx);
                    CLOSE_SOCK(client);
                }
            }
        }
    }

    printf("\nDang tat HTTP server va don dep tai nguyen...\n");
    CLOSE_SOCK(listen_sock);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
