#include "reporter.h"
#include "analyzer.h"
#include "collector.h"
#include "hr_engine.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

typedef struct JsonBuilder {
    char *data;
    size_t len;
    size_t cap;
    int error;
} JsonBuilder;

static void jb_init(JsonBuilder *jb, size_t initial_cap) {
    jb->len = 0U;
    jb->cap = initial_cap > 256U ? initial_cap : 256U;
    jb->error = 0;
    jb->data = (char *)malloc(jb->cap);
    if (jb->data == NULL) {
        jb->cap = 0U;
        jb->error = 1;
        return;
    }
    jb->data[0] = '\0';
}

static void jb_free(JsonBuilder *jb) {
    if (jb->data != NULL) {
        free(jb->data);
        jb->data = NULL;
    }
    jb->len = 0U;
    jb->cap = 0U;
}

static int jb_ensure(JsonBuilder *jb, size_t extra) {
    size_t needed;
    size_t new_cap;
    char *resized;

    if (jb->error) {
        return 0;
    }
    needed = jb->len + extra + 1U;
    if (needed <= jb->cap) {
        return 1;
    }
    new_cap = jb->cap;
    while (new_cap < needed) {
        new_cap *= 2U;
    }
    resized = (char *)realloc(jb->data, new_cap);
    if (resized == NULL) {
        jb_free(jb);
        jb->error = 1;
        return 0;
    }
    jb->data = resized;
    jb->cap = new_cap;
    return 1;
}

static void jb_append_raw(JsonBuilder *jb, const char *str) {
    size_t slen;
    if (jb->error || str == NULL) {
        return;
    }
    slen = strlen(str);
    if (!jb_ensure(jb, slen)) {
        return;
    }
    memcpy(jb->data + jb->len, str, slen);
    jb->len += slen;
    jb->data[jb->len] = '\0';
}

static void jb_appendf(JsonBuilder *jb, const char *fmt, ...) {
    va_list args;
    va_list args_copy;
    int needed;

    if (jb->error || fmt == NULL) {
        return;
    }
    va_start(args, fmt);
    va_copy(args_copy, args);
    needed = vsnprintf(NULL, 0U, fmt, args_copy);
    va_end(args_copy);

    if (needed < 0) {
        va_end(args);
        jb_free(jb);
        jb->error = 1;
        return;
    }
    if (!jb_ensure(jb, (size_t)needed)) {
        va_end(args);
        return;
    }
    vsnprintf(jb->data + jb->len, (size_t)needed + 1U, fmt, args);
    va_end(args);
    jb->len += (size_t)needed;
}

static void jb_append_json_str(JsonBuilder *jb, const char *str) {
    size_t i;
    jb_append_raw(jb, "\"");
    if (str != NULL) {
        for (i = 0U; str[i] != '\0' && !jb->error; i++) {
            unsigned char uc = (unsigned char)str[i];
            switch (uc) {
                case '"': jb_append_raw(jb, "\\\""); break;
                case '\\': jb_append_raw(jb, "\\\\"); break;
                case '\b': jb_append_raw(jb, "\\b"); break;
                case '\f': jb_append_raw(jb, "\\f"); break;
                case '\n': jb_append_raw(jb, "\\n"); break;
                case '\r': jb_append_raw(jb, "\\r"); break;
                case '\t': jb_append_raw(jb, "\\t"); break;
                default:
                    if (uc < 0x20U) {
                        jb_appendf(jb, "\\u%04x", (unsigned int)uc);
                    } else {
                        char ch_buf[2];
                        ch_buf[0] = (char)uc;
                        ch_buf[1] = '\0';
                        jb_append_raw(jb, ch_buf);
                    }
                    break;
            }
        }
    }
    jb_append_raw(jb, "\"");
}

static void jb_append_post_object(JsonBuilder *jb, const SocialPost *post) {
    const char *sent_label = analyzer_sentiment_label(post);

    jb_append_raw(jb, "{");
    jb_appendf(jb, "\"id\":%d,", post->id);
    jb_append_raw(jb, "\"platform\":");
    jb_append_json_str(jb, post->platform);
    jb_append_raw(jb, ",\"post_type\":");
    jb_append_json_str(jb, post->post_type);
    {
        double rounded = (double)((int)(post->star_rating + 0.5));
        double diff = post->star_rating - rounded;
        if (diff < 0.0) diff = -diff;
        if (diff < 0.05) {
            jb_appendf(jb, ",\"star_rating\":%d,", (int)(post->star_rating + 0.5));
        } else {
            jb_appendf(jb, ",\"star_rating\":%.1f,", post->star_rating);
        }
    }
    jb_append_raw(jb, "\"content\":");
    jb_append_json_str(jb, post->content);
    jb_append_raw(jb, ",\"hashtags\":");
    jb_append_json_str(jb, post->hashtags);
    jb_append_raw(jb, ",\"created_at\":");
    jb_append_json_str(jb, post->created_at);
    jb_appendf(jb, ",\"raw_sentiment_score\":%.3f,", post->raw_sentiment_score);
    jb_appendf(jb, "\"priority_score\":%.2f,", post->priority_score);
    jb_append_raw(jb, "\"sentiment_label\":");
    jb_append_json_str(jb, sent_label);
    jb_append_raw(jb, ",\"category\":");
    jb_append_json_str(jb, post->category);
    jb_append_raw(jb, ",\"target_dept\":");
    jb_append_json_str(jb, post->target_dept);
    jb_appendf(jb, ",\"is_complaint\":%s", post->is_complaint ? "true" : "false");
    jb_append_raw(jb, ",\"review_date\":");
    jb_append_json_str(jb, post->review_date);
    jb_append_raw(jb, ",\"table_id\":");
    jb_append_json_str(jb, post->table_id);
    jb_append_raw(jb, ",\"dish_name\":");
    jb_append_json_str(jb, post->dish_name);
    jb_append_raw(jb, ",\"matched_depts\":");
    jb_append_json_str(jb, post->matched_depts[0] ? post->matched_depts : post->target_dept);
    jb_append_raw(jb, ",\"assigned_user_ids\":");
    jb_append_json_str(jb, post->assigned_user_ids);
    jb_appendf(jb, ",\"is_urgent\":%s", post->is_urgent ? "true" : "false");
    jb_append_raw(jb, ",\"staff_status\":");
    jb_append_json_str(jb, post->staff_status[0] ? post->staff_status : "UNREAD");
    jb_append_raw(jb, ",\"staff_note\":");
    jb_append_json_str(jb, post->staff_note);
    {
        char rlabel[256];
        hr_format_review_routing_label(post, rlabel, sizeof(rlabel));
        jb_append_raw(jb, ",\"routing_label\":");
        jb_append_json_str(jb, rlabel);
    }
    jb_append_raw(jb, "}");
}

static void jb_append_state_body(
    JsonBuilder *jb,
    const ReviewList *list,
    const AnalyticsSummary *summary
) {
    SocialPost *curr;
    int i;

    jb_append_raw(jb, "{");

    jb_append_raw(jb, "\"summary\":{");
    jb_appendf(jb, "\"total_posts\":%d,", summary->total_posts);
    jb_appendf(jb, "\"positive_count\":%d,", summary->positive_count);
    jb_appendf(jb, "\"neutral_count\":%d,", summary->neutral_count);
    jb_appendf(jb, "\"negative_count\":%d,", summary->negative_count);
    jb_appendf(jb, "\"complaint_count\":%d,", summary->complaint_count);
    jb_appendf(jb, "\"positive_pct\":%.1f,", summary->positive_pct);
    jb_appendf(jb, "\"neutral_pct\":%.1f,", summary->neutral_pct);
    jb_appendf(jb, "\"negative_pct\":%.1f,", summary->negative_pct);
    jb_appendf(jb, "\"avg_star_rating\":%.2f,", summary->avg_star_rating);
    jb_appendf(jb, "\"avg_sentiment_score\":%.3f", summary->avg_sentiment_score);
    jb_append_raw(jb, "},");

    jb_append_raw(jb, "\"platforms\":[");
    for (i = 0; i < PLATFORM_COUNT; i++) {
        if (i > 0) {
            jb_append_raw(jb, ",");
        }
        jb_append_raw(jb, "{\"platform\":");
        jb_append_json_str(jb, summary->platforms[i].platform);
        jb_appendf(jb, ",\"total_posts\":%d", summary->platforms[i].total_posts);
        jb_appendf(jb, ",\"avg_rating\":%.2f", summary->platforms[i].avg_rating);
        jb_appendf(jb, ",\"positive_count\":%d", summary->platforms[i].positive_count);
        jb_appendf(jb, ",\"neutral_count\":%d", summary->platforms[i].neutral_count);
        jb_appendf(jb, ",\"negative_count\":%d", summary->platforms[i].negative_count);
        jb_appendf(jb, ",\"complaint_count\":%d}", summary->platforms[i].complaint_count);
    }
    jb_append_raw(jb, "],");

    jb_append_raw(jb, "\"departments\":[");
    for (i = 0; i < DEPT_COUNT; i++) {
        if (i > 0) {
            jb_append_raw(jb, ",");
        }
        jb_append_raw(jb, "{\"department\":");
        jb_append_json_str(jb, summary->departments[i].department);
        jb_append_raw(jb, ",\"category\":");
        jb_append_json_str(jb, summary->departments[i].category);
        jb_appendf(jb, ",\"total_posts\":%d", summary->departments[i].total_posts);
        jb_appendf(jb, ",\"urgent_count\":%d", summary->departments[i].urgent_count);
        jb_appendf(jb, ",\"negative_count\":%d", summary->departments[i].negative_count);
        jb_appendf(jb, ",\"avg_rating\":%.2f}", summary->departments[i].avg_rating);
    }
    jb_append_raw(jb, "],");

    jb_append_raw(jb, "\"top_issues\":[");
    for (i = 0; i < summary->top_issue_count; i++) {
        if (i > 0) {
            jb_append_raw(jb, ",");
        }
        jb_append_raw(jb, "{\"issue\":");
        jb_append_json_str(jb, summary->top_issues[i].issue);
        jb_append_raw(jb, ",\"category\":");
        jb_append_json_str(jb, summary->top_issues[i].category);
        jb_append_raw(jb, ",\"target_dept\":");
        jb_append_json_str(jb, summary->top_issues[i].target_dept);
        jb_appendf(jb, ",\"mention_count\":%d", summary->top_issues[i].mention_count);
        jb_appendf(jb, ",\"severity_score\":%.1f}", summary->top_issues[i].severity_score);
    }
    jb_append_raw(jb, "],");

    jb_append_raw(jb, "\"reviews\":[");
    curr = (list != NULL) ? list->head : NULL;
    i = 0;
    while (curr != NULL) {
        if (i > 0) {
            jb_append_raw(jb, ",");
        }
        jb_append_post_object(jb, curr);
        curr = curr->next;
        i++;
    }
    jb_append_raw(jb, "]");

    jb_append_raw(jb, "}");
}

char *reporter_build_state_json(const ReviewList *list, const AnalyticsSummary *summary) {
    JsonBuilder jb;
    if (summary == NULL) {
        return NULL;
    }
    jb_init(&jb, 8192U);
    jb_append_state_body(&jb, list, summary);
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *reporter_build_route_json(const RouteResult *route) {
    JsonBuilder jb;
    if (route == NULL) {
        return NULL;
    }
    jb_init(&jb, 1024U);
    jb_append_raw(&jb, "{");
    jb_append_raw(&jb, "\"query\":");
    jb_append_json_str(&jb, route->query);
    jb_append_raw(&jb, ",\"category\":");
    jb_append_json_str(&jb, route->category);
    jb_append_raw(&jb, ",\"target_dept\":");
    jb_append_json_str(&jb, route->target_dept);
    jb_append_raw(&jb, ",\"urgency\":");
    jb_append_json_str(&jb, route->urgency);
    jb_appendf(&jb, ",\"confidence\":%.2f", route->confidence);
    jb_append_raw(&jb, ",\"matched_keywords\":");
    jb_append_json_str(&jb, route->matched_keywords);
    jb_append_raw(&jb, ",\"reason\":");
    jb_append_json_str(&jb, route->reason);
    jb_append_raw(&jb, ",\"action_plan\":");
    jb_append_json_str(&jb, route->action_plan);
    jb_append_raw(&jb, "}");
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *reporter_build_mutation_json(
    const char *status_text,
    const SocialPost *affected_post,
    const ReviewList *list,
    const AnalyticsSummary *summary
) {
    JsonBuilder jb;
    if (summary == NULL) {
        return NULL;
    }
    jb_init(&jb, 8192U);
    jb_append_raw(&jb, "{\"status\":");
    jb_append_json_str(&jb, status_text != NULL ? status_text : "ok");
    if (affected_post != NULL) {
        jb_append_raw(&jb, ",\"review\":");
        jb_append_post_object(&jb, affected_post);
    }
    jb_append_raw(&jb, ",\"state\":");
    jb_append_state_body(&jb, list, summary);
    jb_append_raw(&jb, "}");
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *reporter_build_error_json(const char *error_message) {
    JsonBuilder jb;
    jb_init(&jb, 256U);
    jb_append_raw(&jb, "{\"error\":");
    jb_append_json_str(&jb, error_message != NULL ? error_message : "Unknown error");
    jb_append_raw(&jb, "}");
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

/* ================= FANPAGE & DIRECT MESSAGE JSON BUILDERS ================= */

static void jb_append_fanpage_object(
    JsonBuilder *jb,
    const FanpageProfile *fp,
    int include_secrets_masked
) {
    jb_append_raw(jb, "{");
    jb_appendf(jb, "\"id\":%d,", fp->id);
    jb_append_raw(jb, "\"platform\":");
    jb_append_json_str(jb, fp->platform);
    jb_append_raw(jb, ",\"page_name\":");
    jb_append_json_str(jb, fp->page_name);
    jb_append_raw(jb, ",\"page_handle\":");
    jb_append_json_str(jb, fp->page_handle);
    jb_append_raw(jb, ",\"category_desc\":");
    jb_append_json_str(jb, fp->category_desc);
    jb_append_raw(jb, ",\"welcome_msg\":");
    jb_append_json_str(jb, fp->welcome_msg);
    jb_append_raw(jb, ",\"external_page_id\":");
    jb_append_json_str(jb, fp->external_page_id);
    jb_appendf(jb, ",\"has_access_token\":%s", fp->access_token[0] != '\0' ? "true" : "false");
    if (include_secrets_masked) {
        jb_append_raw(jb, ",\"verify_token\":");
        jb_append_json_str(jb, fp->verify_token);
    }
    jb_appendf(jb, ",\"is_active\":%s", fp->is_active ? "true" : "false");
    jb_append_raw(jb, "}");
}

static void jb_append_message_object(JsonBuilder *jb, const DirectMessage *msg) {
    jb_append_raw(jb, "{");
    jb_appendf(jb, "\"id\":%d,", msg->id);
    jb_appendf(jb, "\"fanpage_id\":%d,", msg->fanpage_id);
    jb_append_raw(jb, "\"platform\":");
    jb_append_json_str(jb, msg->platform);
    jb_append_raw(jb, ",\"sender_id\":");
    jb_append_json_str(jb, msg->sender_id);
    jb_append_raw(jb, ",\"sender_name\":");
    jb_append_json_str(jb, msg->sender_name);
    jb_append_raw(jb, ",\"direction\":");
    jb_append_json_str(jb, msg->direction);
    jb_append_raw(jb, ",\"message_text\":");
    jb_append_json_str(jb, msg->message_text);
    jb_append_raw(jb, ",\"created_at\":");
    jb_append_json_str(jb, msg->created_at);
    jb_append_raw(jb, ",\"category\":");
    jb_append_json_str(jb, msg->category);
    jb_append_raw(jb, ",\"target_dept\":");
    jb_append_json_str(jb, msg->target_dept);
    jb_append_raw(jb, ",\"urgency\":");
    jb_append_json_str(jb, msg->urgency);
    jb_appendf(jb, ",\"sentiment_score\":%.3f,", msg->sentiment_score);
    jb_appendf(jb, "\"is_external_fb\":%s", msg->is_external_fb ? "true" : "false");
    jb_append_raw(jb, "}");
}

char *reporter_build_fanpages_json(const FanpageList *pages, int include_secrets_masked) {
    JsonBuilder jb;
    FanpageProfile *curr;
    int i = 0;

    jb_init(&jb, 2048U);
    jb_append_raw(&jb, "{\"fanpages\":[");
    curr = (pages != NULL) ? pages->head : NULL;
    while (curr != NULL) {
        if (i > 0) {
            jb_append_raw(&jb, ",");
        }
        jb_append_fanpage_object(&jb, curr, include_secrets_masked);
        curr = curr->next;
        i++;
    }
    jb_append_raw(&jb, "]}");
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *reporter_build_messages_json(
    const MessageList *msgs,
    const FanpageList *pages,
    int filter_fanpage_id,
    const char *filter_sender_id
) {
    JsonBuilder jb;
    DirectMessage *curr;
    FanpageProfile *fp;
    int idx = 0;

    jb_init(&jb, 8192U);
    jb_append_raw(&jb, "{");

    jb_append_raw(&jb, "\"fanpages\":[");
    fp = (pages != NULL) ? pages->head : NULL;
    while (fp != NULL) {
        if (idx > 0) {
            jb_append_raw(&jb, ",");
        }
        jb_append_fanpage_object(&jb, fp, 0);
        fp = fp->next;
        idx++;
    }
    jb_append_raw(&jb, "],");

    jb_append_raw(&jb, "\"messages\":[");
    curr = (msgs != NULL) ? msgs->head : NULL;
    idx = 0;
    while (curr != NULL) {
        int fp_ok = (filter_fanpage_id <= 0 || curr->fanpage_id == filter_fanpage_id);
        int sender_ok = (filter_sender_id == NULL || filter_sender_id[0] == '\0' ||
                         strcmp(curr->sender_id, filter_sender_id) == 0);
        if (fp_ok && sender_ok) {
            if (idx > 0) {
                jb_append_raw(&jb, ",");
            }
            jb_append_message_object(&jb, curr);
            idx++;
        }
        curr = curr->next;
    }
    jb_append_raw(&jb, "]}");

    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *reporter_build_message_created_json(
    const char *status_text,
    const DirectMessage *msg,
    int facebook_api_sent,
    const char *api_note
) {
    JsonBuilder jb;
    jb_init(&jb, 1024U);
    jb_append_raw(&jb, "{\"status\":");
    jb_append_json_str(&jb, status_text != NULL ? status_text : "ok");
    jb_appendf(&jb, ",\"facebook_api_sent\":%s", facebook_api_sent ? "true" : "false");
    jb_append_raw(&jb, ",\"api_note\":");
    jb_append_json_str(&jb, api_note != NULL ? api_note : "");
    if (msg != NULL) {
        jb_append_raw(&jb, ",\"message\":");
        jb_append_message_object(&jb, msg);
    }
    jb_append_raw(&jb, "}");
    if (jb.error) {
        jb_free(&jb);
        return NULL;
    }
    return jb.data;
}

static void ensure_parent_dir(const char *filepath) {
    char dir_buf[512];
    const char *slash;
    const char *bslash;
    const char *last_sep;
    size_t len;

    if (filepath == NULL) {
        return;
    }
    slash = strrchr(filepath, '/');
    bslash = strrchr(filepath, '\\');
    last_sep = (slash > bslash) ? slash : bslash;
    if (last_sep == NULL) {
        return;
    }
    len = (size_t)(last_sep - filepath);
    if (len == 0U || len >= sizeof(dir_buf)) {
        return;
    }
    memcpy(dir_buf, filepath, len);
    dir_buf[len] = '\0';

#ifdef _WIN32
    _mkdir(dir_buf);
#else
    mkdir(dir_buf, 0755);
#endif
}

int reporter_write_json_file(
    const ReviewList *list,
    const AnalyticsSummary *summary,
    const char *filepath
) {
    char *json;
    FILE *fp;
    size_t json_len;
    size_t written;

    if (list == NULL || summary == NULL || filepath == NULL) {
        return 0;
    }
    json = reporter_build_state_json(list, summary);
    if (json == NULL) {
        return 0;
    }

    ensure_parent_dir(filepath);
    fp = fopen(filepath, "wb");
    if (fp == NULL) {
        free(json);
        return 0;
    }

    json_len = strlen(json);
    written = fwrite(json, 1U, json_len, fp);
    free(json);
    if (fclose(fp) != 0 || written != json_len) {
        return 0;
    }
    return 1;
}

static void utf8_safe_preview(const char *src, char *dst, size_t max_bytes) {
    size_t len;
    if (dst == NULL || max_bytes == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    len = strlen(src);
    if (len < max_bytes) {
        memcpy(dst, src, len + 1U);
        return;
    }
    if (max_bytes <= 4U) {
        dst[0] = '\0';
        return;
    }
    {
        size_t cut = max_bytes - 4U;
        while (cut > 0U && (((unsigned char)src[cut] & 0xC0U) == 0x80U)) {
            cut--;
        }
        memcpy(dst, src, cut);
        dst[cut] = '.';
        dst[cut + 1U] = '.';
        dst[cut + 2U] = '.';
        dst[cut + 3U] = '\0';
    }
}

void reporter_print_terminal(const ReviewList *list, const AnalyticsSummary *summary) {
    SocialPost *curr;
    int shown = 0;

    if (summary == NULL) {
        return;
    }

    printf("\n================================================================================\n");
    printf("  %s (v%s) - BAO CAO PHAN TICH DU LIEU MANG XA HOI\n", APP_NAME, APP_VERSION);
    printf("================================================================================\n");
    printf("  Tong danh gia : %-4d  | Diem sao TB : %.2f / 5.00  | Khieu nai : %d\n",
           summary->total_posts, summary->avg_star_rating, summary->complaint_count);
    printf("  Tich cuc      : %5.1f%% (%d) | Trung lap : %5.1f%% (%d) | Tieu cuc : %5.1f%% (%d)\n",
           summary->positive_pct, summary->positive_count,
           summary->neutral_pct, summary->neutral_count,
           summary->negative_pct, summary->negative_count);

    printf("\n--- THONG KE THEO KENH (Facebook / Instagram / Telegram) ----------------------------\n");
    printf("  %-12s | %-7s | %-8s | %-8s | %-9s | %-9s\n",
           "Kenh", "So bai", "Sao TB", "Tich cuc", "Tieu cuc", "Khieu nai");
    printf("  -------------+---------+----------+----------+-----------+----------\n");
    for (int i = 0; i < PLATFORM_COUNT; i++) {
        printf("  %-12s | %-7d | %-8.2f | %-8d | %-9d | %-9d\n",
               summary->platforms[i].platform,
               summary->platforms[i].total_posts,
               summary->platforms[i].avg_rating,
               summary->platforms[i].positive_count,
               summary->platforms[i].negative_count,
               summary->platforms[i].complaint_count);
    }

    printf("\n--- PHAN BO CONG VIEC 5 PHONG BAN NHA HANG -------------------------------------\n");
    for (int i = 0; i < DEPT_COUNT; i++) {
        printf("  [%d] %-36s | Tong: %-3d | Khan: %-3d | Sao TB: %.2f\n",
               i + 1,
               summary->departments[i].department,
               summary->departments[i].total_posts,
               summary->departments[i].urgent_count,
               summary->departments[i].avg_rating);
    }

    printf("\n--- TOP 3 VAN DE CAN CAI THIEN NGAY --------------------------------------------\n");
    if (summary->top_issue_count == 0) {
        printf("  Chua ghi nhan van de nghiem trong nao can xu ly gap.\n");
    } else {
        for (int i = 0; i < summary->top_issue_count; i++) {
            printf("  #%d [Muc do: %.1f | %d luot] %s\n",
                   i + 1,
                   summary->top_issues[i].severity_score,
                   summary->top_issues[i].mention_count,
                   summary->top_issues[i].issue);
            printf("     -> Phong ban phu trach: %s\n", summary->top_issues[i].target_dept);
        }
    }

    printf("\n--- DANH SACH UU TIEN XU LY (Top 6 bai dau tien) ------------------------------\n");
    curr = (list != NULL) ? list->head : NULL;
    while (curr != NULL && shown < 6) {
        char preview[72];
        utf8_safe_preview(curr->content, preview, sizeof(preview));
        printf("  #%-3d [Prio %5.1f | %3.1f* | %-8s] -> %-28s | %s\n",
               curr->id,
               curr->priority_score,
               curr->star_rating,
               curr->platform,
               curr->target_dept,
               preview);
        curr = curr->next;
        shown++;
    }
    printf("================================================================================\n\n");
}
