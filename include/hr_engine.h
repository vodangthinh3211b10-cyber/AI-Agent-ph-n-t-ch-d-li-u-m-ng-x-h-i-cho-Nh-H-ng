#ifndef HR_ENGINE_H
#define HR_ENGINE_H

#include "config.h"

#define HR_MAX_USERS 64
#define HR_MAX_SHIFTS 256
#define HR_MAX_PENALTIES 2048

typedef struct HRStaffUser {
    char user_id[16];
    char username[48];
    char password[64];
    char full_name[96];
    char role[16];            /* "MANAGER" or "STAFF" */
    char department[64];
    char position[64];
    char employment_type[16]; /* "FULL_TIME" or "PART_TIME" */
    long long base_salary;    /* VND/month for FULL_TIME */
    long long hourly_rate;    /* VND/hour for PART_TIME (e.g. 30000) */
    int worked_hours;         /* hours/month for PART_TIME */
    int positive_points;      /* 0..100, default 100 */
    char specialty[128];
    int is_active;
} HRStaffUser;

typedef struct HRShiftLog {
    char date[16];       /* YYYY-MM-DD */
    char shift[16];      /* SANG / CHIEU / TOI / FULL */
    char table_id[16];   /* B01..B05 */
    char waiter_id[16];
    char chef_ids[64];   /* semicolon-separated */
    char ops_ids[64];    /* semicolon-separated */
    char cashier_id[16];
    char booking_id[16];
} HRShiftLog;

typedef struct HRPenaltyLog {
    int log_id;
    int review_id;
    char user_id[16];
    char date[16];
    double rating;
    char severity_level[32];
    int points_delta;
    long long salary_deduction;
    char reason[256];
    char status[16]; /* "APPLIED" or "WAIVED" */
} HRPenaltyLog;

typedef struct HRRoutedEntry {
    char user_id[16];
    char full_name[96];
    char department[64];
    char employment_type[16];
    int log_id;
    int points_delta;
    long long salary_deduction;
    int new_points;
    long long net_salary;
} HRRoutedEntry;

typedef struct HRRoutingSummary {
    int count;
    HRRoutedEntry entries[8];
} HRRoutingSummary;

void hr_init(void);

/* User management */
HRStaffUser *hr_authenticate(const char *username, const char *password);
HRStaffUser *hr_find_user_by_id(const char *user_id);
HRStaffUser *hr_find_user_by_username(const char *username);
const HRStaffUser *hr_get_all_users(int *out_count);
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
);
int hr_delete_user(const char *username, char *out_err, size_t err_size);
int hr_save_users_csv(void);

/* Salary & points helpers */
long long hr_calc_gross_salary(const HRStaffUser *u);
long long hr_calc_net_salary(const HRStaffUser *u);
const char *hr_point_status_badge(int points);
const char *hr_point_status_level(int points);
void hr_recalculate_all_points(void);

/* Auto-routing & penalty engine */
void hr_route_and_penalize_review(SocialPost *post, HRRoutingSummary *out_summary);
int hr_waive_penalty(
    int log_id,
    int review_id_fallback,
    const char *user_id_fallback,
    ReviewList *reviews,
    const char *reviews_csv_path,
    HRPenaltyLog *out_log,
    HRStaffUser *out_user
);

/* Review enrichment helper for state JSON */
void hr_format_review_routing_label(const SocialPost *post, char *out_buf, size_t buf_size);

/* JSON API builders (caller must free() returned strings) */
char *hr_build_staff_dashboard_json(const char *user_id, const ReviewList *reviews);
char *hr_build_manager_payroll_json(const ReviewList *reviews);
char *hr_build_users_list_json(void);
char *hr_build_routing_summary_json(const HRRoutingSummary *summary);

#endif /* HR_ENGINE_H */
