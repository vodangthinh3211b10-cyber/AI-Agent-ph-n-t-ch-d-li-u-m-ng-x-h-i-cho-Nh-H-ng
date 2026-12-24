#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>

#define APP_NAME "BigFood Social Media Analytics System"
#define APP_VERSION "2.0.0"

#define DEFAULT_HOST "127.0.0.1"
#define DEFAULT_PORT 8080
#define DEFAULT_CSV_PATH "data/social_reviews.csv"
#define DEFAULT_FANPAGES_CSV "data/fanpages.csv"
#define DEFAULT_MESSAGES_CSV "data/messages.csv"
#define DEFAULT_USERS_CSV "data/users.csv"
#define DEFAULT_SHIFTS_CSV "data/shift_logs.csv"
#define DEFAULT_PENALTIES_CSV "data/penalty_logs.csv"
#define DEFAULT_MENU_CSV "data/menu.csv"
#define DEFAULT_REPORT_PATH "build/latest_report.json"
#define DEFAULT_WEB_ROOT "web"

#define PLATFORM_MAX_LEN 32
#define POST_TYPE_MAX_LEN 32
#define CONTENT_MAX_LEN 1024
#define HASHTAGS_MAX_LEN 256
#define TIMESTAMP_MAX_LEN 32
#define CATEGORY_MAX_LEN 64
#define DEPT_MAX_LEN 64
#define ISSUE_TEXT_MAX_LEN 160
#define REASON_MAX_LEN 512

#define SENDER_MAX_LEN 96
#define EXTERNAL_ID_MAX_LEN 64
#define PAGE_NAME_MAX_LEN 128
#define TOKEN_MAX_LEN 512

#define PLATFORM_COUNT 3
#define DEPT_COUNT 5
#define TOP_ISSUES_MAX 3

#define PLATFORM_FACEBOOK "Facebook"
#define PLATFORM_INSTAGRAM "Instagram"
#define PLATFORM_TELEGRAM "Telegram"

#define CAT_FOOD_QUALITY "Food quality"
#define CAT_STAFF_SERVICE "Staff service"
#define CAT_PRICING "Pricing"
#define CAT_AMBIANCE "Ambiance"
#define CAT_BOOKING_SOCIAL "Booking & Social"

#define DEPT_KITCHEN "Bếp & An toàn thực phẩm"
#define DEPT_SERVICE "Phục vụ & CSKH"
#define DEPT_FINANCE "Tài chính & Giá cả"
#define DEPT_AMBIANCE "Không gian & Vận hành"
#define DEPT_BOOKING "Đặt bàn, Giao hàng & Truyền thông"

#define SENTIMENT_POS_LABEL "Tích cực"
#define SENTIMENT_NEU_LABEL "Trung lập"
#define SENTIMENT_NEG_LABEL "Tiêu cực"

typedef struct SocialPost {
    int id;
    char platform[PLATFORM_MAX_LEN];
    char post_type[POST_TYPE_MAX_LEN];
    double star_rating;
    char content[CONTENT_MAX_LEN];
    char hashtags[HASHTAGS_MAX_LEN];
    char created_at[TIMESTAMP_MAX_LEN];
    double raw_sentiment_score;
    double priority_score;
    char category[CATEGORY_MAX_LEN];
    char target_dept[DEPT_MAX_LEN];
    int is_complaint;
    char review_date[16];
    char table_id[16];
    char dish_name[96];
    char matched_depts[256];
    char assigned_user_ids[128];
    int is_urgent;
    char staff_status[24];
    char staff_note[256];
    struct SocialPost *next;
} SocialPost;

typedef struct ReviewList {
    SocialPost *head;
    int count;
    int next_id;
} ReviewList;

typedef struct FanpageProfile {
    int id;
    char platform[PLATFORM_MAX_LEN];
    char page_name[PAGE_NAME_MAX_LEN];
    char page_handle[PAGE_NAME_MAX_LEN];
    char category_desc[128];
    char welcome_msg[CONTENT_MAX_LEN];
    char external_page_id[EXTERNAL_ID_MAX_LEN];
    char verify_token[128];
    char access_token[TOKEN_MAX_LEN];
    int is_active;
    struct FanpageProfile *next;
} FanpageProfile;

typedef struct FanpageList {
    FanpageProfile *head;
    int count;
    int next_id;
} FanpageList;

typedef struct DirectMessage {
    int id;
    int fanpage_id;
    char platform[PLATFORM_MAX_LEN];
    char sender_id[EXTERNAL_ID_MAX_LEN];
    char sender_name[SENDER_MAX_LEN];
    char direction[16]; /* "INBOUND" or "OUTBOUND" */
    char message_text[CONTENT_MAX_LEN];
    char created_at[TIMESTAMP_MAX_LEN];
    char category[CATEGORY_MAX_LEN];
    char target_dept[DEPT_MAX_LEN];
    char urgency[32];
    double sentiment_score;
    int is_external_fb;
    struct DirectMessage *next;
} DirectMessage;

typedef struct MessageList {
    DirectMessage *head;
    int count;
    int next_id;
} MessageList;

typedef struct PlatformStats {
    char platform[PLATFORM_MAX_LEN];
    int total_posts;
    double avg_rating;
    int positive_count;
    int neutral_count;
    int negative_count;
    int complaint_count;
} PlatformStats;

typedef struct DeptStats {
    char department[DEPT_MAX_LEN];
    char category[CATEGORY_MAX_LEN];
    int total_posts;
    int urgent_count;
    int negative_count;
    double avg_rating;
} DeptStats;

typedef struct TopIssue {
    char issue[ISSUE_TEXT_MAX_LEN];
    char category[CATEGORY_MAX_LEN];
    char target_dept[DEPT_MAX_LEN];
    int mention_count;
    double severity_score;
} TopIssue;

typedef struct AnalyticsSummary {
    int total_posts;
    int positive_count;
    int neutral_count;
    int negative_count;
    int complaint_count;
    double positive_pct;
    double neutral_pct;
    double negative_pct;
    double avg_star_rating;
    double avg_sentiment_score;
    PlatformStats platforms[PLATFORM_COUNT];
    DeptStats departments[DEPT_COUNT];
    TopIssue top_issues[TOP_ISSUES_MAX];
    int top_issue_count;
} AnalyticsSummary;

typedef struct RouteResult {
    char query[CONTENT_MAX_LEN];
    char category[CATEGORY_MAX_LEN];
    char target_dept[DEPT_MAX_LEN];
    char urgency[32];
    double confidence;
    char matched_keywords[256];
    char reason[REASON_MAX_LEN];
    char action_plan[REASON_MAX_LEN];
} RouteResult;

#endif /* CONFIG_H */
