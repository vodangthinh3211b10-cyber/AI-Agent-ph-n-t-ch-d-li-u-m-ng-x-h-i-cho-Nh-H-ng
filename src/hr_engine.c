#include "hr_engine.h"
#include "collector.h"
#include "sorter.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static HRStaffUser g_users[HR_MAX_USERS];
static int g_user_count = 0;

static HRShiftLog g_shifts[HR_MAX_SHIFTS];
static int g_shift_count = 0;

static HRPenaltyLog g_penalties[HR_MAX_PENALTIES];
static int g_penalty_count = 0;
static int g_next_penalty_id = 1;

static int g_hr_initialized = 0;

/* ==================== LOCAL JSON BUILDER ==================== */

typedef struct HrJsonBuf {
    char *data;
    size_t len;
    size_t cap;
    int err;
} HrJsonBuf;

static void hjb_init(HrJsonBuf *b, size_t cap) {
    b->len = 0U;
    b->cap = cap > 512U ? cap : 512U;
    b->err = 0;
    b->data = (char *)malloc(b->cap);
    if (b->data == NULL) {
        b->cap = 0U;
        b->err = 1;
        return;
    }
    b->data[0] = '\0';
}

static void hjb_free(HrJsonBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0U;
    b->cap = 0U;
}

static int hjb_grow(HrJsonBuf *b, size_t extra) {
    size_t need;
    size_t ncap;
    char *tmp;
    if (b->err) return 0;
    need = b->len + extra + 1U;
    if (need <= b->cap) return 1;
    ncap = b->cap;
    while (ncap < need) ncap *= 2U;
    tmp = (char *)realloc(b->data, ncap);
    if (tmp == NULL) {
        hjb_free(b);
        b->err = 1;
        return 0;
    }
    b->data = tmp;
    b->cap = ncap;
    return 1;
}

static void hjb_raw(HrJsonBuf *b, const char *s) {
    size_t n;
    if (b->err || s == NULL) return;
    n = strlen(s);
    if (!hjb_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void hjb_fmt(HrJsonBuf *b, const char *fmt, ...) {
    va_list ap;
    va_list cp;
    int need;
    if (b->err || fmt == NULL) return;
    va_start(ap, fmt);
    va_copy(cp, ap);
    need = vsnprintf(NULL, 0U, fmt, cp);
    va_end(cp);
    if (need < 0 || !hjb_grow(b, (size_t)need)) {
        va_end(ap);
        return;
    }
    vsnprintf(b->data + b->len, (size_t)need + 1U, fmt, ap);
    va_end(ap);
    b->len += (size_t)need;
}

static void hjb_str(HrJsonBuf *b, const char *s) {
    hjb_raw(b, "\"");
    if (s != NULL) {
        for (size_t i = 0U; s[i] != '\0' && !b->err; i++) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"') hjb_raw(b, "\\\"");
            else if (c == '\\') hjb_raw(b, "\\\\");
            else if (c == '\n') hjb_raw(b, "\\n");
            else if (c == '\r') hjb_raw(b, "\\r");
            else if (c == '\t') hjb_raw(b, "\\t");
            else if (c >= 0x20U) {
                char ch[2];
                ch[0] = (char)c;
                ch[1] = '\0';
                hjb_raw(b, ch);
            }
        }
    }
    hjb_raw(b, "\"");
}

/* ==================== CSV HELPERS ==================== */

static int hr_parse_csv_line(const char *line, char fields[][256], int max_fields) {
    int fi = 0;
    size_t oi = 0U;
    size_t i = 0U;
    int in_q = 0;

    if (line == NULL || max_fields <= 0) return 0;
    fields[0][0] = '\0';

    while (line[i] != '\0') {
        char c = line[i];
        if ((c == '\r' || c == '\n') && !in_q) break;
        if (in_q) {
            if (c == '"') {
                if (line[i + 1U] == '"') {
                    if (oi + 1U < 256U) fields[fi][oi++] = '"';
                    i += 2U;
                    continue;
                }
                in_q = 0;
            } else {
                if (oi + 1U < 256U) fields[fi][oi++] = c;
            }
        } else {
            if (c == '"' && oi == 0U) {
                in_q = 1;
            } else if (c == ',') {
                fields[fi][oi] = '\0';
                fi++;
                if (fi >= max_fields) return fi;
                oi = 0U;
                fields[fi][0] = '\0';
            } else {
                if (oi + 1U < 256U) fields[fi][oi++] = c;
            }
        }
        i++;
    }
    fields[fi][oi] = '\0';
    return fi + 1;
}

static void hr_write_csv_str(FILE *fp, const char *s) {
    fputc('"', fp);
    if (s != NULL) {
        for (size_t i = 0U; s[i] != '\0'; i++) {
            if (s[i] == '"') fputc('"', fp);
            if (s[i] == '\r' || s[i] == '\n') fputc(' ', fp);
            else fputc(s[i], fp);
        }
    }
    fputc('"', fp);
}

static void hr_today_date(char *out_buf, size_t cap) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    if (tm_info == NULL || strftime(out_buf, cap, "%Y-%m-%d", tm_info) == 0U) {
        collector_copy_string(out_buf, cap, "2026-12-01");
    }
}

static void hr_format_vnd(long long amount, char *out, size_t cap) {
    char raw[48];
    char rev[64];
    size_t rlen;
    size_t oi = 0U;
    int neg = 0;
    long long v = amount;

    if (v < 0) {
        neg = 1;
        v = -v;
    }
    snprintf(raw, sizeof(raw), "%lld", v);
    rlen = strlen(raw);
    for (size_t i = 0U; i < rlen && oi + 2U < sizeof(rev); i++) {
        if (i > 0U && (i % 3U) == 0U) {
            rev[oi++] = '.';
        }
        rev[oi++] = raw[rlen - 1U - i];
    }
    if (neg && oi + 2U < sizeof(rev)) {
        rev[oi++] = '-';
    }
    {
        size_t pos = 0U;
        while (oi > 0U && pos + 2U < cap) {
            out[pos++] = rev[--oi];
        }
        if (pos + 4U < cap) {
            out[pos++] = '\xC4';
            out[pos++] = '\x91'; /* UTF-8 'đ' */
        }
        out[pos] = '\0';
    }
}

static int hr_token_list_contains(const char *list, const char *token) {
    const char *p;
    size_t tlen;
    if (list == NULL || token == NULL || token[0] == '\0') return 0;
    tlen = strlen(token);
    p = list;
    while (*p != '\0') {
        while (*p == ';' || *p == ',' || *p == ' ') p++;
        if (*p == '\0') break;
        {
            const char *start = p;
            size_t len = 0U;
            while (*p != '\0' && *p != ';' && *p != ',' && *p != ' ') {
                p++;
                len++;
            }
            if (len == tlen && strncmp(start, token, tlen) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static void hr_append_unique_id(char *dst, size_t cap, const char *uid) {
    size_t cur;
    if (dst == NULL || uid == NULL || uid[0] == '\0') return;
    if (hr_token_list_contains(dst, uid)) return;
    cur = strlen(dst);
    snprintf(dst + cur, cap - cur, "%s%s", cur > 0U ? ";" : "", uid);
}

/* ==================== SEED & PERSISTENCE ==================== */

static void hr_seed_default_users(void) {
    typedef struct SeedUser {
        const char *uid;
        const char *user;
        const char *pass;
        const char *name;
        const char *role;
        const char *dept;
        const char *pos;
        const char *emp_type;
        long long base;
        long long hourly;
        int hours;
        const char *spec;
    } SeedUser;

    static const SeedUser seeds[] = {
        {"U01", "admin", "admin123", "Nguyễn Hoàng Long", "MANAGER", "Ban Quản Lý",
         "Quản lý nhà hàng", "FULL_TIME", 25000000LL, 0LL, 160, "Điều hành tổng"},
        {"U02", "bep1", "123456", "Trần Minh Đức", "STAFF", DEPT_KITCHEN,
         "Bếp trưởng ca", "FULL_TIME", 20000000LL, 0LL, 160, "Lẩu;Pizza Bò Xào;Bánh Mỳ;Món nóng"},
        {"U03", "phucvu_ft", "123456", "Lê Thu Hà", "STAFF", DEPT_SERVICE,
         "Nhân viên Phục vụ", "FULL_TIME", 8500000LL, 0LL, 160, "B01;B03;B05"},
        {"U04", "phucvu_pt", "123456", "Phạm Gia Bảo", "STAFF", DEPT_SERVICE,
         "Phục vụ Part-time", "PART_TIME", 0LL, 30000LL, 100, "B02;B04"},
        {"U05", "thungan1", "123456", "Nguyễn Thị Mai", "STAFF", DEPT_FINANCE,
         "Thu ngân ca", "FULL_TIME", 11000000LL, 0LL, 160, "POS;Hóa đơn;Thanh toán"},
        {"U06", "ketoan1", "123456", "Đỗ Quỳnh Anh", "STAFF", DEPT_FINANCE,
         "Kế toán Tài chính", "FULL_TIME", 17000000LL, 0LL, 160, "Bảng giá;VAT;Đối soát"},
        {"U07", "vanhanh1", "123456", "Hoàng Văn Nam", "STAFF", DEPT_AMBIANCE,
         "NV Vệ sinh & Vận hành", "FULL_TIME", 10000000LL, 0LL, 160, "Nhà vệ sinh;Vệ sinh;Điều hòa;Bàn ghế"},
        {"U08", "booking1", "123456", "Vũ Thảo Linh", "STAFF", DEPT_BOOKING,
         "Trực Page & Điều phối đơn", "FULL_TIME", 12000000LL, 0LL, 160, "Đặt bàn;Giao hàng;Facebook;Telegram"},
        {"U09", "vodangthinh", "Thinh@00@", "Võ Đăng Thịnh", "MANAGER", "Ban Quản Lý",
         "Chủ nhà hàng", "FULL_TIME", 30000000LL, 0LL, 160, "Quản trị cấp cao"},
        {"U10", "vophuthinh", "Thinh@00@", "Võ Phú Thịnh", "STAFF", DEPT_SERVICE,
         "Nhân viên CSKH", "FULL_TIME", 8000000LL, 0LL, 160, "CSKH;Hỗ trợ bàn"}
    };

    g_user_count = 0;
    for (size_t i = 0U; i < sizeof(seeds) / sizeof(seeds[0]) && g_user_count < HR_MAX_USERS; i++) {
        HRStaffUser *u = &g_users[g_user_count++];
        memset(u, 0, sizeof(*u));
        collector_copy_string(u->user_id, sizeof(u->user_id), seeds[i].uid);
        collector_copy_string(u->username, sizeof(u->username), seeds[i].user);
        collector_copy_string(u->password, sizeof(u->password), seeds[i].pass);
        collector_copy_string(u->full_name, sizeof(u->full_name), seeds[i].name);
        collector_copy_string(u->role, sizeof(u->role), seeds[i].role);
        collector_copy_string(u->department, sizeof(u->department), seeds[i].dept);
        collector_copy_string(u->position, sizeof(u->position), seeds[i].pos);
        collector_copy_string(u->employment_type, sizeof(u->employment_type), seeds[i].emp_type);
        u->base_salary = seeds[i].base;
        u->hourly_rate = seeds[i].hourly;
        u->worked_hours = seeds[i].hours;
        u->positive_points = 100;
        collector_copy_string(u->specialty, sizeof(u->specialty), seeds[i].spec);
        u->is_active = 1;
    }
}

int hr_save_users_csv(void) {
    FILE *fp = fopen(DEFAULT_USERS_CSV, "w");
    if (fp == NULL) return 0;
    fprintf(fp, "user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty\n");
    for (int i = 0; i < g_user_count; i++) {
        const HRStaffUser *u = &g_users[i];
        if (!u->is_active) continue;
        hr_write_csv_str(fp, u->user_id); fputc(',', fp);
        hr_write_csv_str(fp, u->username); fputc(',', fp);
        hr_write_csv_str(fp, u->password); fputc(',', fp);
        hr_write_csv_str(fp, u->full_name); fputc(',', fp);
        hr_write_csv_str(fp, u->role); fputc(',', fp);
        hr_write_csv_str(fp, u->department); fputc(',', fp);
        hr_write_csv_str(fp, u->position); fputc(',', fp);
        hr_write_csv_str(fp, u->employment_type); fputc(',', fp);
        fprintf(fp, "%lld,%lld,%d,%d,",
                u->base_salary, u->hourly_rate, u->worked_hours, u->positive_points);
        hr_write_csv_str(fp, u->specialty);
        fputc('\n', fp);
    }
    fclose(fp);
    return 1;
}

static void hr_load_users_csv(void) {
    FILE *fp = fopen(DEFAULT_USERS_CSV, "r");
    char line[2048];
    char fields[16][256];
    int has_new_schema = 0;

    if (fp == NULL) {
        hr_seed_default_users();
        hr_save_users_csv();
        return;
    }

    g_user_count = 0;
    if (fgets(line, (int)sizeof(line), fp) != NULL) {
        if (strstr(line, "employment_type") != NULL && strstr(line, "positive_points") != NULL) {
            has_new_schema = 1;
        }
    }

    if (!has_new_schema) {
        fclose(fp);
        hr_seed_default_users();
        hr_save_users_csv();
        return;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL && g_user_count < HR_MAX_USERS) {
        int cols = hr_parse_csv_line(line, fields, 16);
        if (cols < 12 || fields[0][0] == '\0' || fields[1][0] == '\0') continue;
        HRStaffUser *u = &g_users[g_user_count++];
        memset(u, 0, sizeof(*u));
        collector_copy_string(u->user_id, sizeof(u->user_id), fields[0]);
        collector_copy_string(u->username, sizeof(u->username), fields[1]);
        collector_copy_string(u->password, sizeof(u->password), fields[2]);
        collector_copy_string(u->full_name, sizeof(u->full_name), fields[3]);
        collector_copy_string(u->role, sizeof(u->role), fields[4]);
        collector_copy_string(u->department, sizeof(u->department), fields[5]);
        collector_copy_string(u->position, sizeof(u->position), fields[6]);
        collector_copy_string(u->employment_type, sizeof(u->employment_type),
                              strcmp(fields[7], "PART_TIME") == 0 ? "PART_TIME" : "FULL_TIME");
        u->base_salary = strtoll(fields[8], NULL, 10);
        u->hourly_rate = strtoll(fields[9], NULL, 10);
        u->worked_hours = atoi(fields[10]);
        u->positive_points = atoi(fields[11]);
        if (u->positive_points < 0) u->positive_points = 0;
        if (u->positive_points > 100) u->positive_points = 100;
        if (cols >= 13) {
            collector_copy_string(u->specialty, sizeof(u->specialty), fields[12]);
        }
        u->is_active = 1;
    }
    fclose(fp);

    if (g_user_count == 0) {
        hr_seed_default_users();
        hr_save_users_csv();
    }
}

static void hr_seed_default_shifts(void) {
    char today[16];
    static const char *tables[5] = {"B01", "B02", "B03", "B04", "B05"};
    static const char *waiters[5] = {"U03", "U04", "U03", "U04", "U03"};

    hr_today_date(today, sizeof(today));
    g_shift_count = 0;
    for (int i = 0; i < 5; i++) {
        HRShiftLog *s = &g_shifts[g_shift_count++];
        memset(s, 0, sizeof(*s));
        collector_copy_string(s->date, sizeof(s->date), today);
        collector_copy_string(s->shift, sizeof(s->shift), "CA_CHINH");
        collector_copy_string(s->table_id, sizeof(s->table_id), tables[i]);
        collector_copy_string(s->waiter_id, sizeof(s->waiter_id), waiters[i]);
        collector_copy_string(s->chef_ids, sizeof(s->chef_ids), "U02");
        collector_copy_string(s->ops_ids, sizeof(s->ops_ids), "U07");
        collector_copy_string(s->cashier_id, sizeof(s->cashier_id), "U05");
        collector_copy_string(s->booking_id, sizeof(s->booking_id), "U08");
    }
}

static int hr_save_shifts_csv(void) {
    FILE *fp = fopen(DEFAULT_SHIFTS_CSV, "w");
    if (fp == NULL) return 0;
    fprintf(fp, "date,shift,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id\n");
    for (int i = 0; i < g_shift_count; i++) {
        const HRShiftLog *s = &g_shifts[i];
        fprintf(fp, "%s,%s,%s,%s,%s,%s,%s,%s\n",
                s->date, s->shift, s->table_id, s->waiter_id,
                s->chef_ids, s->ops_ids, s->cashier_id, s->booking_id);
    }
    fclose(fp);
    return 1;
}

static void hr_load_shifts_csv(void) {
    FILE *fp = fopen(DEFAULT_SHIFTS_CSV, "r");
    char line[1024];
    char fields[10][256];

    if (fp == NULL) {
        hr_seed_default_shifts();
        hr_save_shifts_csv();
        return;
    }
    g_shift_count = 0;
    if (fgets(line, (int)sizeof(line), fp) != NULL) {
        while (fgets(line, (int)sizeof(line), fp) != NULL && g_shift_count < HR_MAX_SHIFTS) {
            int cols = hr_parse_csv_line(line, fields, 10);
            if (cols < 8 || fields[0][0] == '\0') continue;
            HRShiftLog *s = &g_shifts[g_shift_count++];
            memset(s, 0, sizeof(*s));
            collector_copy_string(s->date, sizeof(s->date), fields[0]);
            collector_copy_string(s->shift, sizeof(s->shift), fields[1]);
            collector_copy_string(s->table_id, sizeof(s->table_id), fields[2]);
            collector_copy_string(s->waiter_id, sizeof(s->waiter_id), fields[3]);
            collector_copy_string(s->chef_ids, sizeof(s->chef_ids), fields[4]);
            collector_copy_string(s->ops_ids, sizeof(s->ops_ids), fields[5]);
            collector_copy_string(s->cashier_id, sizeof(s->cashier_id), fields[6]);
            collector_copy_string(s->booking_id, sizeof(s->booking_id), fields[7]);
        }
    }
    fclose(fp);
    if (g_shift_count == 0) {
        hr_seed_default_shifts();
        hr_save_shifts_csv();
    }
}

static int hr_save_penalties_csv(void) {
    FILE *fp = fopen(DEFAULT_PENALTIES_CSV, "w");
    if (fp == NULL) return 0;
    fprintf(fp, "log_id,review_id,user_id,date,rating,severity_level,points_delta,salary_deduction,reason,status\n");
    for (int i = 0; i < g_penalty_count; i++) {
        const HRPenaltyLog *p = &g_penalties[i];
        fprintf(fp, "%d,%d,", p->log_id, p->review_id);
        hr_write_csv_str(fp, p->user_id); fputc(',', fp);
        hr_write_csv_str(fp, p->date);
        fprintf(fp, ",%.1f,", p->rating);
        hr_write_csv_str(fp, p->severity_level);
        fprintf(fp, ",%d,%lld,", p->points_delta, p->salary_deduction);
        hr_write_csv_str(fp, p->reason); fputc(',', fp);
        hr_write_csv_str(fp, p->status);
        fputc('\n', fp);
    }
    fclose(fp);
    return 1;
}

static void hr_load_penalties_csv(void) {
    FILE *fp = fopen(DEFAULT_PENALTIES_CSV, "r");
    char line[2048];
    char fields[12][256];

    g_penalty_count = 0;
    g_next_penalty_id = 1;
    if (fp == NULL) {
        hr_save_penalties_csv();
        return;
    }
    if (fgets(line, (int)sizeof(line), fp) != NULL) {
        while (fgets(line, (int)sizeof(line), fp) != NULL && g_penalty_count < HR_MAX_PENALTIES) {
            int cols = hr_parse_csv_line(line, fields, 12);
            if (cols < 10) continue;
            HRPenaltyLog *p = &g_penalties[g_penalty_count++];
            memset(p, 0, sizeof(*p));
            p->log_id = atoi(fields[0]);
            p->review_id = atoi(fields[1]);
            collector_copy_string(p->user_id, sizeof(p->user_id), fields[2]);
            collector_copy_string(p->date, sizeof(p->date), fields[3]);
            p->rating = strtod(fields[4], NULL);
            collector_copy_string(p->severity_level, sizeof(p->severity_level), fields[5]);
            p->points_delta = atoi(fields[6]);
            p->salary_deduction = strtoll(fields[7], NULL, 10);
            collector_copy_string(p->reason, sizeof(p->reason), fields[8]);
            collector_copy_string(p->status, sizeof(p->status),
                                  strcmp(fields[9], "WAIVED") == 0 ? "WAIVED" : "APPLIED");
            if (p->log_id >= g_next_penalty_id) {
                g_next_penalty_id = p->log_id + 1;
            }
        }
    }
    fclose(fp);
}

void hr_init(void) {
    if (g_hr_initialized) return;
    g_hr_initialized = 1;
    hr_load_users_csv();
    hr_load_shifts_csv();
    hr_load_penalties_csv();
    hr_recalculate_all_points();
}

/* ==================== USER LOOKUP & MANAGEMENT ==================== */

HRStaffUser *hr_authenticate(const char *username, const char *password) {
    hr_init();
    if (username == NULL || password == NULL) return NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_active &&
            strcmp(g_users[i].username, username) == 0 &&
            strcmp(g_users[i].password, password) == 0) {
            return &g_users[i];
        }
    }
    return NULL;
}

HRStaffUser *hr_find_user_by_id(const char *user_id) {
    hr_init();
    if (user_id == NULL || user_id[0] == '\0') return NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_active && strcmp(g_users[i].user_id, user_id) == 0) {
            return &g_users[i];
        }
    }
    return NULL;
}

HRStaffUser *hr_find_user_by_username(const char *username) {
    hr_init();
    if (username == NULL || username[0] == '\0') return NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_active && strcmp(g_users[i].username, username) == 0) {
            return &g_users[i];
        }
    }
    return NULL;
}

const HRStaffUser *hr_get_all_users(int *out_count) {
    hr_init();
    if (out_count != NULL) *out_count = g_user_count;
    return g_users;
}

int hr_upsert_user(
    const char *username,
    const char *password,
    const char *full_name,
    const char *role,
    const char *department,
    const char *position,
    const char *employment_type,
    long long base_salary,
    long long hourly_rate,
    int worked_hours,
    const char *specialty,
    char *out_err,
    size_t err_size
) {
    HRStaffUser *existing;
    hr_init();
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    if (username == NULL || username[0] == '\0' || full_name == NULL || full_name[0] == '\0') {
        if (out_err != NULL) collector_copy_string(out_err, err_size, "Vui long nhap username va ho ten.");
        return 0;
    }

    existing = hr_find_user_by_username(username);
    if (existing != NULL) {
        collector_copy_string(existing->full_name, sizeof(existing->full_name), full_name);
        if (role != NULL && role[0] != '\0') {
            collector_copy_string(existing->role, sizeof(existing->role),
                                  strcmp(role, "MANAGER") == 0 ? "MANAGER" : "STAFF");
        }
        if (department != NULL && department[0] != '\0') {
            collector_copy_string(existing->department, sizeof(existing->department), department);
        }
        if (position != NULL && position[0] != '\0') {
            collector_copy_string(existing->position, sizeof(existing->position), position);
        }
        if (employment_type != NULL && employment_type[0] != '\0') {
            collector_copy_string(existing->employment_type, sizeof(existing->employment_type),
                                  strcmp(employment_type, "PART_TIME") == 0 ? "PART_TIME" : "FULL_TIME");
        }
        if (base_salary > 0) existing->base_salary = base_salary;
        if (hourly_rate > 0) existing->hourly_rate = hourly_rate;
        if (worked_hours > 0) existing->worked_hours = worked_hours;
        if (specialty != NULL && specialty[0] != '\0') {
            collector_copy_string(existing->specialty, sizeof(existing->specialty), specialty);
        }
        if (password != NULL && password[0] != '\0') {
            collector_copy_string(existing->password, sizeof(existing->password), password);
        }
        hr_save_users_csv();
        return 1;
    }

    if (password == NULL || password[0] == '\0') {
        if (out_err != NULL) collector_copy_string(out_err, err_size, "Vui long nhap mat khau cho tai khoan moi.");
        return 0;
    }
    if (g_user_count >= HR_MAX_USERS) {
        if (out_err != NULL) collector_copy_string(out_err, err_size, "Da dat gioi han so luong tai khoan.");
        return 0;
    }

    {
        int max_num = 0;
        for (int i = 0; i < g_user_count; i++) {
            int n = atoi(g_users[i].user_id + (g_users[i].user_id[0] == 'U' ? 1 : 0));
            if (n > max_num) max_num = n;
        }
        HRStaffUser *u = &g_users[g_user_count++];
        memset(u, 0, sizeof(*u));
        snprintf(u->user_id, sizeof(u->user_id), "U%02d", max_num + 1);
        collector_copy_string(u->username, sizeof(u->username), username);
        collector_copy_string(u->password, sizeof(u->password), password);
        collector_copy_string(u->full_name, sizeof(u->full_name), full_name);
        collector_copy_string(u->role, sizeof(u->role),
                              (role != NULL && strcmp(role, "MANAGER") == 0) ? "MANAGER" : "STAFF");
        collector_copy_string(u->department, sizeof(u->department),
                              (department != NULL && department[0] != '\0') ? department : DEPT_SERVICE);
        collector_copy_string(u->position, sizeof(u->position),
                              (position != NULL && position[0] != '\0') ? position : "Nhan vien");
        collector_copy_string(u->employment_type, sizeof(u->employment_type),
                              (employment_type != NULL && strcmp(employment_type, "PART_TIME") == 0)
                                  ? "PART_TIME" : "FULL_TIME");
        if (strcmp(u->employment_type, "PART_TIME") == 0) {
            u->base_salary = 0LL;
            u->hourly_rate = hourly_rate > 0 ? hourly_rate : 30000LL;
            u->worked_hours = worked_hours > 0 ? worked_hours : 100;
        } else {
            u->base_salary = base_salary > 0 ? base_salary : 8500000LL;
            u->hourly_rate = 0LL;
            u->worked_hours = worked_hours > 0 ? worked_hours : 160;
        }
        u->positive_points = 100;
        collector_copy_string(u->specialty, sizeof(u->specialty), specialty != NULL ? specialty : "");
        u->is_active = 1;
    }

    hr_save_users_csv();
    return 1;
}

int hr_delete_user(const char *username, char *out_err, size_t err_size) {
    int idx = -1;
    int mgr_count = 0;
    hr_init();
    if (out_err != NULL && err_size > 0U) out_err[0] = '\0';
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_active && strcmp(g_users[i].role, "MANAGER") == 0) mgr_count++;
        if (g_users[i].is_active && strcmp(g_users[i].username, username) == 0) idx = i;
    }
    if (idx < 0) {
        if (out_err != NULL) collector_copy_string(out_err, err_size, "Khong tim thay tai khoan.");
        return 0;
    }
    if (strcmp(g_users[idx].role, "MANAGER") == 0 && mgr_count <= 1) {
        if (out_err != NULL) collector_copy_string(out_err, err_size, "Phai giu lai it nhat 1 tai khoan Quan ly.");
        return 0;
    }
    for (int i = idx; i + 1 < g_user_count; i++) {
        g_users[i] = g_users[i + 1];
    }
    g_user_count--;
    hr_save_users_csv();
    return 1;
}

/* ==================== SALARY & POINTS ENGINE ==================== */

long long hr_calc_gross_salary(const HRStaffUser *u) {
    if (u == NULL) return 0LL;
    if (strcmp(u->employment_type, "PART_TIME") == 0) {
        return u->hourly_rate * (long long)u->worked_hours;
    }
    return u->base_salary;
}

const char *hr_point_status_badge(int points) {
    if (points >= 90) return "An toàn";
    if (points >= 75) return "Nhắc nhở";
    if (points >= 50) return "Cảnh cáo";
    return "Báo động đỏ — Cần xử lý kỷ luật";
}

const char *hr_point_status_level(int points) {
    if (points >= 90) return "SAFE";
    if (points >= 75) return "REMIND";
    if (points >= 50) return "WARN";
    return "CRITICAL";
}

void hr_recalculate_all_points(void) {
    for (int i = 0; i < g_user_count; i++) {
        int pts = 100;
        for (int j = 0; j < g_penalty_count; j++) {
            if (strcmp(g_penalties[j].status, "APPLIED") == 0 &&
                strcmp(g_penalties[j].user_id, g_users[i].user_id) == 0) {
                pts += g_penalties[j].points_delta;
                if (pts > 100) pts = 100;
                if (pts < 0) pts = 0;
            }
        }
        g_users[i].positive_points = pts;
    }
}

static void hr_compute_user_payroll(
    const HRStaffUser *u,
    long long *out_gross,
    long long *out_raw_deduct,
    long long *out_eff_deduct,
    long long *out_net,
    int *out_violations,
    int *out_capped
) {
    long long gross = hr_calc_gross_salary(u);
    long long raw = 0LL;
    long long cap30 = (gross * 30LL) / 100LL;
    long long eff;
    int viol = 0;

    for (int i = 0; i < g_penalty_count; i++) {
        if (strcmp(g_penalties[i].status, "APPLIED") == 0 &&
            strcmp(g_penalties[i].user_id, u->user_id) == 0) {
            if (g_penalties[i].salary_deduction > 0LL) {
                raw += g_penalties[i].salary_deduction;
            }
            if (g_penalties[i].points_delta < 0) {
                viol++;
            }
        }
    }
    eff = (raw > cap30) ? cap30 : raw;
    if (out_gross) *out_gross = gross;
    if (out_raw_deduct) *out_raw_deduct = raw;
    if (out_eff_deduct) *out_eff_deduct = eff;
    if (out_net) *out_net = gross - eff;
    if (out_violations) *out_violations = viol;
    if (out_capped) *out_capped = (raw > cap30) ? 1 : 0;
}

long long hr_calc_net_salary(const HRStaffUser *u) {
    long long net = 0LL;
    if (u == NULL) return 0LL;
    hr_compute_user_payroll(u, NULL, NULL, NULL, &net, NULL, NULL);
    return net;
}

/* ==================== AUTO-ROUTING & PENALTY APPLICATION ==================== */

static const HRShiftLog *hr_lookup_shift(const char *review_date, const char *table_id) {
    const HRShiftLog *best_table_match = NULL;
    const HRShiftLog *best_date_match = NULL;

    for (int i = g_shift_count - 1; i >= 0; i--) {
        int date_ok = (review_date != NULL && review_date[0] != '\0' &&
                       strcmp(g_shifts[i].date, review_date) == 0);
        int table_ok = (table_id != NULL && table_id[0] != '\0' &&
                        strcmp(g_shifts[i].table_id, table_id) == 0);
        if (date_ok && table_ok) {
            return &g_shifts[i];
        }
        if (table_ok && best_table_match == NULL) {
            best_table_match = &g_shifts[i];
        }
        if (date_ok && best_date_match == NULL) {
            best_date_match = &g_shifts[i];
        }
    }
    if (best_table_match != NULL) return best_table_match;
    if (best_date_match != NULL) return best_date_match;
    return g_shift_count > 0 ? &g_shifts[0] : NULL;
}

static void hr_add_users_from_semicolon_list(
    const char *id_list,
    const char *dish_hint,
    char *assigned_buf,
    size_t buf_size
) {
    const char *p = id_list;
    char first_uid[16];
    char matched_uid[16];

    first_uid[0] = '\0';
    matched_uid[0] = '\0';
    if (id_list == NULL || id_list[0] == '\0') return;

    while (*p != '\0') {
        char uid[16];
        size_t len = 0U;
        while (*p == ';' || *p == ',' || *p == ' ') p++;
        if (*p == '\0') break;
        while (*p != '\0' && *p != ';' && *p != ',' && *p != ' ' && len + 1U < sizeof(uid)) {
            uid[len++] = *p++;
        }
        uid[len] = '\0';
        if (uid[0] == '\0') continue;

        if (dish_hint != NULL && dish_hint[0] != '\0') {
            HRStaffUser *u = hr_find_user_by_id(uid);
            if (first_uid[0] == '\0') collector_copy_string(first_uid, sizeof(first_uid), uid);
            if (u != NULL && u->specialty[0] != '\0' &&
                sorter_text_contains_keyword(dish_hint, u->specialty)) {
                collector_copy_string(matched_uid, sizeof(matched_uid), uid);
            }
        } else {
            hr_append_unique_id(assigned_buf, buf_size, uid);
        }
    }

    if (dish_hint != NULL && dish_hint[0] != '\0') {
        if (matched_uid[0] != '\0') {
            hr_append_unique_id(assigned_buf, buf_size, matched_uid);
        } else if (first_uid[0] != '\0') {
            hr_append_unique_id(assigned_buf, buf_size, first_uid);
        }
    }
}

static void hr_fallback_first_staff_in_dept(const char *dept, char *assigned_buf, size_t buf_size) {
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].is_active &&
            strcmp(g_users[i].role, "STAFF") == 0 &&
            strcmp(g_users[i].department, dept) == 0) {
            hr_append_unique_id(assigned_buf, buf_size, g_users[i].user_id);
            return;
        }
    }
}

void hr_route_and_penalize_review(SocialPost *post, HRRoutingSummary *out_summary) {
    int dept_flags[DEPT_COUNT] = {0, 0, 0, 0, 0};
    const HRShiftLog *shift;
    char assigned[128];
    const char *p;

    hr_init();
    if (out_summary != NULL) memset(out_summary, 0, sizeof(*out_summary));
    if (post == NULL) return;

    if (post->review_date[0] == '\0') {
        if (strlen(post->created_at) >= 10U) {
            memcpy(post->review_date, post->created_at, 10U);
            post->review_date[10] = '\0';
        } else {
            hr_today_date(post->review_date, sizeof(post->review_date));
        }
    }

    sorter_detect_departments(post->content, post->dish_name, dept_flags,
                              post->matched_depts, sizeof(post->matched_depts));

    shift = hr_lookup_shift(post->review_date, post->table_id);
    assigned[0] = '\0';

    /* Route to responsible staff for EACH flagged department */
    if (dept_flags[0]) { /* Kitchen */
        if (shift != NULL && shift->chef_ids[0] != '\0') {
            hr_add_users_from_semicolon_list(shift->chef_ids, post->dish_name, assigned, sizeof(assigned));
        } else {
            hr_fallback_first_staff_in_dept(DEPT_KITCHEN, assigned, sizeof(assigned));
        }
    }
    if (dept_flags[1]) { /* Service */
        if (shift != NULL && shift->waiter_id[0] != '\0') {
            hr_append_unique_id(assigned, sizeof(assigned), shift->waiter_id);
        } else {
            hr_fallback_first_staff_in_dept(DEPT_SERVICE, assigned, sizeof(assigned));
        }
    }
    if (dept_flags[2]) { /* Finance / Cashier */
        if (sorter_text_contains_keyword(post->content, "bang gia") ||
            sorter_text_contains_keyword(post->content, "ke toan") ||
            sorter_text_contains_exact(post->content, "vat")) {
            HRStaffUser *kt = hr_find_user_by_username("ketoan1");
            if (kt != NULL) {
                hr_append_unique_id(assigned, sizeof(assigned), kt->user_id);
            } else if (shift != NULL && shift->cashier_id[0] != '\0') {
                hr_append_unique_id(assigned, sizeof(assigned), shift->cashier_id);
            } else {
                hr_fallback_first_staff_in_dept(DEPT_FINANCE, assigned, sizeof(assigned));
            }
        } else if (shift != NULL && shift->cashier_id[0] != '\0') {
            hr_append_unique_id(assigned, sizeof(assigned), shift->cashier_id);
        } else {
            hr_fallback_first_staff_in_dept(DEPT_FINANCE, assigned, sizeof(assigned));
        }
    }
    if (dept_flags[3]) { /* Ambiance / Ops */
        if (shift != NULL && shift->ops_ids[0] != '\0') {
            hr_add_users_from_semicolon_list(shift->ops_ids, NULL, assigned, sizeof(assigned));
        } else {
            hr_fallback_first_staff_in_dept(DEPT_AMBIANCE, assigned, sizeof(assigned));
        }
    }
    if (dept_flags[4]) { /* Booking & Social */
        if (shift != NULL && shift->booking_id[0] != '\0') {
            hr_append_unique_id(assigned, sizeof(assigned), shift->booking_id);
        } else {
            hr_fallback_first_staff_in_dept(DEPT_BOOKING, assigned, sizeof(assigned));
        }
    }

    collector_copy_string(post->assigned_user_ids, sizeof(post->assigned_user_ids), assigned);
    if (post->staff_status[0] == '\0') {
        collector_copy_string(post->staff_status, sizeof(post->staff_status), "UNREAD");
    }
    post->is_urgent = (post->star_rating <= 3.0 || post->is_complaint) ? 1 : 0;

    /* Apply point & salary rules per assigned staff user */
    p = assigned;
    while (*p != '\0') {
        char uid[16];
        size_t len = 0U;
        HRStaffUser *u;
        int pts_delta = 0;
        long long deduct = 0LL;
        const char *sev = "Khong phat";
        int log_id = 0;

        while (*p == ';' || *p == ' ') p++;
        if (*p == '\0') break;
        while (*p != '\0' && *p != ';' && *p != ' ' && len + 1U < sizeof(uid)) {
            uid[len++] = *p++;
        }
        uid[len] = '\0';
        u = hr_find_user_by_id(uid);
        if (u == NULL || strcmp(u->role, "MANAGER") == 0) continue;

        {
            long long gross = hr_calc_gross_salary(u);
            int is_pt = (strcmp(u->employment_type, "PART_TIME") == 0);
            if (post->star_rating <= 1.5) {
                pts_delta = -20;
                deduct = is_pt ? (u->hourly_rate * 4LL) : ((gross * 5LL) / 100LL);
                sev = "Mức 3 - Nghiêm trọng";
            } else if (post->star_rating <= 2.5) {
                pts_delta = -10;
                deduct = is_pt ? (u->hourly_rate * 2LL) : ((gross * 2LL) / 100LL);
                sev = "Mức 2 - Trung bình";
            } else if (post->star_rating <= 3.5) {
                pts_delta = -5;
                deduct = is_pt ? (u->hourly_rate * 1LL) : ((gross * 1LL) / 100LL);
                sev = "Mức 1 - Nhẹ";
            } else if (post->star_rating >= 4.5) {
                pts_delta = 2;
                deduct = 0LL;
                sev = "Khen thưởng 5 sao";
            }
        }

        if ((pts_delta != 0 || deduct > 0LL) && g_penalty_count < HR_MAX_PENALTIES) {
            HRPenaltyLog *pl = &g_penalties[g_penalty_count++];
            memset(pl, 0, sizeof(*pl));
            pl->log_id = g_next_penalty_id++;
            log_id = pl->log_id;
            pl->review_id = post->id;
            collector_copy_string(pl->user_id, sizeof(pl->user_id), u->user_id);
            collector_copy_string(pl->date, sizeof(pl->date), post->review_date);
            pl->rating = post->star_rating;
            collector_copy_string(pl->severity_level, sizeof(pl->severity_level), sev);
            pl->points_delta = pts_delta;
            pl->salary_deduction = deduct;
            if (post->table_id[0] != '\0') {
                snprintf(pl->reason, sizeof(pl->reason), "Bàn %.12s | %.190s",
                         post->table_id, post->content);
            } else {
                snprintf(pl->reason, sizeof(pl->reason), "%.220s", post->content);
            }
            collector_copy_string(pl->status, sizeof(pl->status), "APPLIED");
        }

        hr_recalculate_all_points();

        if (out_summary != NULL && out_summary->count < 8) {
            HRRoutedEntry *e = &out_summary->entries[out_summary->count++];
            long long net_sal = 0LL;
            hr_compute_user_payroll(u, NULL, NULL, NULL, &net_sal, NULL, NULL);
            collector_copy_string(e->user_id, sizeof(e->user_id), u->user_id);
            collector_copy_string(e->full_name, sizeof(e->full_name), u->full_name);
            collector_copy_string(e->department, sizeof(e->department), u->department);
            collector_copy_string(e->employment_type, sizeof(e->employment_type), u->employment_type);
            e->log_id = log_id;
            e->points_delta = pts_delta;
            e->salary_deduction = deduct;
            e->new_points = u->positive_points;
            e->net_salary = net_sal;
        }
    }

    hr_save_penalties_csv();
    hr_save_users_csv();
}

int hr_waive_penalty(
    int log_id,
    int review_id_fallback,
    const char *user_id_fallback,
    ReviewList *reviews,
    const char *reviews_csv_path,
    HRPenaltyLog *out_log,
    HRStaffUser *out_user
) {
    int idx = -1;
    HRStaffUser *u;

    hr_init();
    for (int i = 0; i < g_penalty_count; i++) {
        if (log_id > 0 && g_penalties[i].log_id == log_id) {
            idx = i;
            break;
        }
        if (log_id <= 0 && review_id_fallback > 0 &&
            g_penalties[i].review_id == review_id_fallback &&
            strcmp(g_penalties[i].status, "APPLIED") == 0 &&
            (user_id_fallback == NULL || user_id_fallback[0] == '\0' ||
             strcmp(g_penalties[i].user_id, user_id_fallback) == 0)) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return 0;

    collector_copy_string(g_penalties[idx].status, sizeof(g_penalties[idx].status), "WAIVED");
    hr_recalculate_all_points();
    hr_save_penalties_csv();
    hr_save_users_csv();

    u = hr_find_user_by_id(g_penalties[idx].user_id);
    if (out_log != NULL) *out_log = g_penalties[idx];
    if (out_user != NULL && u != NULL) *out_user = *u;

    if (reviews != NULL && g_penalties[idx].review_id > 0) {
        SocialPost *rv = collector_find_by_id(reviews, g_penalties[idx].review_id);
        if (rv != NULL) {
            int any_applied = 0;
            for (int k = 0; k < g_penalty_count; k++) {
                if (g_penalties[k].review_id == rv->id &&
                    g_penalties[k].points_delta < 0 &&
                    strcmp(g_penalties[k].status, "APPLIED") == 0) {
                    any_applied = 1;
                    break;
                }
            }
            if (!any_applied) {
                collector_copy_string(rv->staff_status, sizeof(rv->staff_status), "RESOLVED");
                if (reviews_csv_path != NULL) {
                    collector_save_csv(reviews, reviews_csv_path);
                }
            }
        }
    }
    return 1;
}

void hr_format_review_routing_label(const SocialPost *post, char *out_buf, size_t buf_size) {
    char names[160];
    int total_pts = 0;
    long long total_ded = 0LL;
    int any_applied = 0;
    int any_waived = 0;

    if (out_buf == NULL || buf_size == 0U) return;
    out_buf[0] = '\0';
    if (post == NULL) return;
    hr_init();

    names[0] = '\0';
    if (post->assigned_user_ids[0] != '\0') {
        const char *p = post->assigned_user_ids;
        while (*p != '\0') {
            char uid[16];
            size_t len = 0U;
            HRStaffUser *u;
            while (*p == ';' || *p == ' ') p++;
            if (*p == '\0') break;
            while (*p != '\0' && *p != ';' && *p != ' ' && len + 1U < sizeof(uid)) {
                uid[len++] = *p++;
            }
            uid[len] = '\0';
            u = hr_find_user_by_id(uid);
            if (u != NULL) {
                size_t cur = strlen(names);
                snprintf(names + cur, sizeof(names) - cur, "%s%.48s", cur > 0U ? ", " : "", u->full_name);
            }
        }
    }

    for (int i = 0; i < g_penalty_count; i++) {
        if (g_penalties[i].review_id == post->id) {
            if (strcmp(g_penalties[i].status, "APPLIED") == 0) {
                any_applied = 1;
                total_pts += g_penalties[i].points_delta;
                total_ded += g_penalties[i].salary_deduction;
            } else if (strcmp(g_penalties[i].status, "WAIVED") == 0) {
                any_waived = 1;
            }
        }
    }

    if (names[0] == '\0') return;
    if (any_applied && total_pts < 0) {
        char vnd[48];
        hr_format_vnd(total_ded, vnd, sizeof(vnd));
        snprintf(out_buf, buf_size, "Đã chuyển tới: %.110s | Phạt: %d điểm & -%s",
                 names, total_pts, vnd);
    } else if (any_applied && total_pts > 0) {
        snprintf(out_buf, buf_size, "Đã chuyển tới: %.110s | Thưởng: +%d điểm",
                 names, total_pts);
    } else if (any_waived) {
        snprintf(out_buf, buf_size, "Đã chuyển tới: %.110s | Quản lý đã miễn phạt & hoàn điểm",
                 names);
    } else {
        snprintf(out_buf, buf_size, "Đã chuyển tới: %.140s", names);
    }
}

/* ==================== JSON BUILDERS ==================== */

char *hr_build_staff_dashboard_json(const char *user_id, const ReviewList *reviews) {
    HRStaffUser *u;
    HrJsonBuf jb;
    long long gross = 0LL, raw_ded = 0LL, eff_ded = 0LL, net_sal = 0LL;
    int viol_cnt = 0, capped = 0;
    int rev_count = 0, unread_neg = 0;
    double star_sum = 0.0;

    hr_init();
    u = hr_find_user_by_id(user_id);
    if (u == NULL) return NULL;

    hr_recalculate_all_points();
    hr_compute_user_payroll(u, &gross, &raw_ded, &eff_ded, &net_sal, &viol_cnt, &capped);

    if (reviews != NULL) {
        const SocialPost *c = reviews->head;
        while (c != NULL) {
            if (hr_token_list_contains(c->assigned_user_ids, u->user_id)) {
                rev_count++;
                star_sum += c->star_rating;
                if (c->star_rating <= 3.0 &&
                    (c->staff_status[0] == '\0' || strcmp(c->staff_status, "UNREAD") == 0)) {
                    unread_neg++;
                }
            }
            c = c->next;
        }
    }

    hjb_init(&jb, 8192U);
    hjb_raw(&jb, "{\"user\":{");
    hjb_raw(&jb, "\"user_id\":"); hjb_str(&jb, u->user_id);
    hjb_raw(&jb, ",\"username\":"); hjb_str(&jb, u->username);
    hjb_raw(&jb, ",\"full_name\":"); hjb_str(&jb, u->full_name);
    hjb_raw(&jb, ",\"role\":"); hjb_str(&jb, u->role);
    hjb_raw(&jb, ",\"department\":"); hjb_str(&jb, u->department);
    hjb_raw(&jb, ",\"position\":"); hjb_str(&jb, u->position);
    hjb_raw(&jb, ",\"employment_type\":"); hjb_str(&jb, u->employment_type);
    hjb_raw(&jb, ",\"specialty\":"); hjb_str(&jb, u->specialty);
    hjb_raw(&jb, "},\"salary\":{");
    hjb_raw(&jb, "\"employment_type\":"); hjb_str(&jb, u->employment_type);
    hjb_fmt(&jb, ",\"base_salary\":%lld,\"hourly_rate\":%lld,\"worked_hours\":%d",
            u->base_salary, u->hourly_rate, u->worked_hours);
    hjb_fmt(&jb, ",\"gross_salary\":%lld,\"total_deduction_raw\":%lld,\"total_deduction\":%lld",
            gross, raw_ded, eff_ded);
    hjb_fmt(&jb, ",\"max_deduction\":%lld,\"net_salary\":%lld,\"capped\":%s",
            (gross * 30LL) / 100LL, net_sal, capped ? "true" : "false");
    hjb_raw(&jb, "},\"score\":{");
    hjb_fmt(&jb, "\"positive_points\":%d,\"status_badge\":", u->positive_points);
    hjb_str(&jb, hr_point_status_badge(u->positive_points));
    hjb_raw(&jb, ",\"status_level\":");
    hjb_str(&jb, hr_point_status_level(u->positive_points));
    hjb_fmt(&jb, ",\"avg_rating\":%.2f,\"unread_negative_count\":%d,\"total_assigned_reviews\":%d,\"violation_count\":%d",
            rev_count > 0 ? (star_sum / (double)rev_count) : 5.0,
            unread_neg, rev_count, viol_cnt);
    hjb_raw(&jb, "},\"reviews\":[");

    if (reviews != NULL) {
        const SocialPost *c = reviews->head;
        int first = 1;
        while (c != NULL) {
            if (hr_token_list_contains(c->assigned_user_ids, u->user_id)) {
                int p_log_id = 0;
                int p_delta = 0;
                long long p_ded = 0LL;
                const char *p_stat = "";
                for (int k = 0; k < g_penalty_count; k++) {
                    if (g_penalties[k].review_id == c->id &&
                        strcmp(g_penalties[k].user_id, u->user_id) == 0) {
                        p_log_id = g_penalties[k].log_id;
                        p_delta = g_penalties[k].points_delta;
                        p_ded = g_penalties[k].salary_deduction;
                        p_stat = g_penalties[k].status;
                        break;
                    }
                }
                if (!first) hjb_raw(&jb, ",");
                first = 0;
                hjb_fmt(&jb, "{\"id\":%d,\"platform\":", c->id);
                hjb_str(&jb, c->platform);
                hjb_fmt(&jb, ",\"star_rating\":%.1f,\"content\":", c->star_rating);
                hjb_str(&jb, c->content);
                hjb_raw(&jb, ",\"review_date\":"); hjb_str(&jb, c->review_date);
                hjb_raw(&jb, ",\"created_at\":"); hjb_str(&jb, c->created_at);
                hjb_raw(&jb, ",\"table_id\":"); hjb_str(&jb, c->table_id);
                hjb_raw(&jb, ",\"dish_name\":"); hjb_str(&jb, c->dish_name);
                hjb_raw(&jb, ",\"target_dept\":"); hjb_str(&jb, c->target_dept);
                hjb_raw(&jb, ",\"matched_depts\":"); hjb_str(&jb, c->matched_depts);
                hjb_fmt(&jb, ",\"is_urgent\":%s,\"staff_status\":", c->is_urgent ? "true" : "false");
                hjb_str(&jb, c->staff_status[0] ? c->staff_status : "UNREAD");
                hjb_raw(&jb, ",\"staff_note\":"); hjb_str(&jb, c->staff_note);
                hjb_fmt(&jb, ",\"penalty_log_id\":%d,\"points_delta\":%d,\"salary_deduction\":%lld,\"penalty_status\":",
                        p_log_id, p_delta, p_ded);
                hjb_str(&jb, p_stat);
                hjb_raw(&jb, "}");
            }
            c = c->next;
        }
    }

    hjb_raw(&jb, "],\"penalty_logs\":[");
    {
        int first = 1;
        for (int i = g_penalty_count - 1; i >= 0; i--) {
            const HRPenaltyLog *pl = &g_penalties[i];
            if (strcmp(pl->user_id, u->user_id) != 0) continue;
            if (!first) hjb_raw(&jb, ",");
            first = 0;
            hjb_fmt(&jb, "{\"log_id\":%d,\"review_id\":%d,\"user_id\":", pl->log_id, pl->review_id);
            hjb_str(&jb, pl->user_id);
            hjb_raw(&jb, ",\"date\":"); hjb_str(&jb, pl->date);
            hjb_fmt(&jb, ",\"rating\":%.1f,\"severity_level\":", pl->rating);
            hjb_str(&jb, pl->severity_level);
            hjb_fmt(&jb, ",\"points_delta\":%d,\"salary_deduction\":%lld,\"reason\":",
                    pl->points_delta, pl->salary_deduction);
            hjb_str(&jb, pl->reason);
            hjb_raw(&jb, ",\"status\":"); hjb_str(&jb, pl->status);
            hjb_raw(&jb, "}");
        }
    }
    hjb_raw(&jb, "]}");

    if (jb.err) {
        hjb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *hr_build_manager_payroll_json(const ReviewList *reviews) {
    HrJsonBuf jb;
    long long sum_gross = 0LL, sum_ded = 0LL, sum_net = 0LL;
    int staff_cnt = 0;
    int alert_cnt = 0;

    hr_init();
    hr_recalculate_all_points();

    hjb_init(&jb, 12288U);
    hjb_raw(&jb, "{\"employees\":[");
    {
        int first = 1;
        for (int i = 0; i < g_user_count; i++) {
            const HRStaffUser *u = &g_users[i];
            long long gross = 0LL, raw_ded = 0LL, eff_ded = 0LL, net_sal = 0LL;
            int viol = 0, capped = 0, appeals = 0;

            if (!u->is_active || strcmp(u->role, "STAFF") != 0) continue;
            hr_compute_user_payroll(u, &gross, &raw_ded, &eff_ded, &net_sal, &viol, &capped);
            if (reviews != NULL) {
                const SocialPost *c = reviews->head;
                while (c != NULL) {
                    if (hr_token_list_contains(c->assigned_user_ids, u->user_id) &&
                        strcmp(c->staff_status, "APPEALED") == 0) {
                        appeals++;
                    }
                    c = c->next;
                }
            }
            staff_cnt++;
            sum_gross += gross;
            sum_ded += eff_ded;
            sum_net += net_sal;
            if (u->positive_points < 75) alert_cnt++;

            if (!first) hjb_raw(&jb, ",");
            first = 0;
            hjb_raw(&jb, "{\"user_id\":"); hjb_str(&jb, u->user_id);
            hjb_raw(&jb, ",\"username\":"); hjb_str(&jb, u->username);
            hjb_raw(&jb, ",\"full_name\":"); hjb_str(&jb, u->full_name);
            hjb_raw(&jb, ",\"department\":"); hjb_str(&jb, u->department);
            hjb_raw(&jb, ",\"position\":"); hjb_str(&jb, u->position);
            hjb_raw(&jb, ",\"employment_type\":"); hjb_str(&jb, u->employment_type);
            hjb_fmt(&jb, ",\"base_salary\":%lld,\"hourly_rate\":%lld,\"worked_hours\":%d",
                    u->base_salary, u->hourly_rate, u->worked_hours);
            hjb_fmt(&jb, ",\"gross_salary\":%lld,\"total_deduction_raw\":%lld,\"total_deduction\":%lld,\"net_salary\":%lld,\"capped\":%s",
                    gross, raw_ded, eff_ded, net_sal, capped ? "true" : "false");
            hjb_fmt(&jb, ",\"positive_points\":%d,\"status_badge\":", u->positive_points);
            hjb_str(&jb, hr_point_status_badge(u->positive_points));
            hjb_raw(&jb, ",\"status_level\":"); hjb_str(&jb, hr_point_status_level(u->positive_points));
            hjb_fmt(&jb, ",\"violation_count\":%d,\"appealed_count\":%d,\"specialty\":", viol, appeals);
            hjb_str(&jb, u->specialty);
            hjb_raw(&jb, "}");
        }
    }

    hjb_raw(&jb, "],\"summary\":{");
    hjb_fmt(&jb, "\"staff_count\":%d,\"total_gross_salary\":%lld,\"total_deduction\":%lld,\"total_net_salary\":%lld,\"alert_staff_count\":%d",
            staff_cnt, sum_gross, sum_ded, sum_net, alert_cnt);

    /* Include recent penalty logs & staff appeals for 1-click Manager waive */
    hjb_raw(&jb, "},\"penalty_logs\":[");
    {
        int first = 1;
        for (int i = g_penalty_count - 1; i >= 0; i--) {
            const HRPenaltyLog *pl = &g_penalties[i];
            HRStaffUser *u = hr_find_user_by_id(pl->user_id);
            const SocialPost *rv = (reviews != NULL) ? collector_find_by_id(reviews, pl->review_id) : NULL;
            if (!first) hjb_raw(&jb, ",");
            first = 0;
            hjb_fmt(&jb, "{\"log_id\":%d,\"review_id\":%d,\"user_id\":", pl->log_id, pl->review_id);
            hjb_str(&jb, pl->user_id);
            hjb_raw(&jb, ",\"staff_name\":"); hjb_str(&jb, u != NULL ? u->full_name : pl->user_id);
            hjb_raw(&jb, ",\"department\":"); hjb_str(&jb, u != NULL ? u->department : "");
            hjb_raw(&jb, ",\"date\":"); hjb_str(&jb, pl->date);
            hjb_fmt(&jb, ",\"rating\":%.1f,\"severity_level\":", pl->rating);
            hjb_str(&jb, pl->severity_level);
            hjb_fmt(&jb, ",\"points_delta\":%d,\"salary_deduction\":%lld,\"reason\":",
                    pl->points_delta, pl->salary_deduction);
            hjb_str(&jb, pl->reason);
            hjb_raw(&jb, ",\"status\":"); hjb_str(&jb, pl->status);
            hjb_raw(&jb, ",\"staff_status\":"); hjb_str(&jb, rv != NULL ? rv->staff_status : "");
            hjb_raw(&jb, ",\"staff_note\":"); hjb_str(&jb, rv != NULL ? rv->staff_note : "");
            hjb_raw(&jb, "}");
        }
    }

    hjb_raw(&jb, "],\"shifts\":[");
    for (int i = 0; i < g_shift_count; i++) {
        const HRShiftLog *s = &g_shifts[i];
        HRStaffUser *w = hr_find_user_by_id(s->waiter_id);
        HRStaffUser *c = hr_find_user_by_id(s->chef_ids);
        HRStaffUser *o = hr_find_user_by_id(s->ops_ids);
        HRStaffUser *ca = hr_find_user_by_id(s->cashier_id);
        HRStaffUser *bk = hr_find_user_by_id(s->booking_id);
        if (i > 0) hjb_raw(&jb, ",");
        hjb_raw(&jb, "{\"date\":"); hjb_str(&jb, s->date);
        hjb_raw(&jb, ",\"shift\":"); hjb_str(&jb, s->shift);
        hjb_raw(&jb, ",\"table_id\":"); hjb_str(&jb, s->table_id);
        hjb_raw(&jb, ",\"waiter_id\":"); hjb_str(&jb, s->waiter_id);
        hjb_raw(&jb, ",\"waiter_name\":"); hjb_str(&jb, w != NULL ? w->full_name : s->waiter_id);
        hjb_raw(&jb, ",\"waiter_type\":"); hjb_str(&jb, w != NULL ? w->employment_type : "");
        hjb_raw(&jb, ",\"chef_ids\":"); hjb_str(&jb, s->chef_ids);
        hjb_raw(&jb, ",\"chef_name\":"); hjb_str(&jb, c != NULL ? c->full_name : s->chef_ids);
        hjb_raw(&jb, ",\"ops_ids\":"); hjb_str(&jb, s->ops_ids);
        hjb_raw(&jb, ",\"ops_name\":"); hjb_str(&jb, o != NULL ? o->full_name : s->ops_ids);
        hjb_raw(&jb, ",\"cashier_id\":"); hjb_str(&jb, s->cashier_id);
        hjb_raw(&jb, ",\"cashier_name\":"); hjb_str(&jb, ca != NULL ? ca->full_name : s->cashier_id);
        hjb_raw(&jb, ",\"booking_id\":"); hjb_str(&jb, s->booking_id);
        hjb_raw(&jb, ",\"booking_name\":"); hjb_str(&jb, bk != NULL ? bk->full_name : s->booking_id);
        hjb_raw(&jb, "}");
    }
    hjb_raw(&jb, "]}");

    if (jb.err) {
        hjb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *hr_build_users_list_json(void) {
    HrJsonBuf jb;
    hr_init();
    hjb_init(&jb, 4096U);
    hjb_raw(&jb, "{\"users\":[");
    for (int i = 0; i < g_user_count; i++) {
        const HRStaffUser *u = &g_users[i];
        if (i > 0) hjb_raw(&jb, ",");
        hjb_raw(&jb, "{\"user_id\":"); hjb_str(&jb, u->user_id);
        hjb_raw(&jb, ",\"username\":"); hjb_str(&jb, u->username);
        hjb_raw(&jb, ",\"full_name\":"); hjb_str(&jb, u->full_name);
        hjb_raw(&jb, ",\"role\":"); hjb_str(&jb, u->role);
        hjb_raw(&jb, ",\"department\":"); hjb_str(&jb, u->department);
        hjb_raw(&jb, ",\"position\":"); hjb_str(&jb, u->position);
        hjb_raw(&jb, ",\"employment_type\":"); hjb_str(&jb, u->employment_type);
        hjb_fmt(&jb, ",\"base_salary\":%lld,\"hourly_rate\":%lld,\"worked_hours\":%d,\"positive_points\":%d}",
                u->base_salary, u->hourly_rate, u->worked_hours, u->positive_points);
    }
    hjb_raw(&jb, "]}");
    if (jb.err) {
        hjb_free(&jb);
        return NULL;
    }
    return jb.data;
}

char *hr_build_routing_summary_json(const HRRoutingSummary *summary) {
    HrJsonBuf jb;
    hjb_init(&jb, 1024U);
    hjb_raw(&jb, "[");
    if (summary != NULL) {
        for (int i = 0; i < summary->count; i++) {
            const HRRoutedEntry *e = &summary->entries[i];
            if (i > 0) hjb_raw(&jb, ",");
            hjb_raw(&jb, "{\"user_id\":"); hjb_str(&jb, e->user_id);
            hjb_raw(&jb, ",\"full_name\":"); hjb_str(&jb, e->full_name);
            hjb_raw(&jb, ",\"department\":"); hjb_str(&jb, e->department);
            hjb_raw(&jb, ",\"employment_type\":"); hjb_str(&jb, e->employment_type);
            hjb_fmt(&jb, ",\"log_id\":%d,\"points_delta\":%d,\"salary_deduction\":%lld,\"new_points\":%d,\"net_salary\":%lld}",
                    e->log_id, e->points_delta, e->salary_deduction, e->new_points, e->net_salary);
        }
    }
    hjb_raw(&jb, "]");
    if (jb.err) {
        hjb_free(&jb);
        return NULL;
    }
    return jb.data;
}
