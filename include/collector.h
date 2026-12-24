#ifndef COLLECTOR_H
#define COLLECTOR_H

#include "config.h"

void collector_copy_string(char *dst, size_t dst_size, const char *src);
void collector_sanitize_text(const char *src, char *dst, size_t dst_size);
int collector_normalize_platform(const char *input, char *out_platform, size_t out_size);
void collector_normalize_post_type(const char *input, char *out_type, size_t out_size);
void collector_format_hashtags(const char *input, char *out_hashtags, size_t out_size);
void collector_current_timestamp(char *out_buf, size_t out_size);

/* Review linked list operations */
void collector_init_list(ReviewList *list);
void collector_free_list(ReviewList *list);
SocialPost *collector_create_node(
    int id,
    const char *platform,
    const char *post_type,
    double star_rating,
    const char *content,
    const char *hashtags,
    const char *created_at
);
int collector_append_node(ReviewList *list, SocialPost *node);
SocialPost *collector_add_review(
    ReviewList *list,
    const char *platform,
    const char *post_type,
    double star_rating,
    const char *content,
    const char *hashtags,
    const char *created_at
);
SocialPost *collector_find_by_id(const ReviewList *list, int id);
int collector_delete_by_id(ReviewList *list, int id);
int collector_load_csv(ReviewList *list, const char *csv_path);
int collector_save_csv(const ReviewList *list, const char *csv_path);
SocialPost *collector_simulate_review(ReviewList *list, const char *preferred_platform);

/* Fanpage profile linked list operations */
void collector_init_fanpages(FanpageList *pages);
void collector_free_fanpages(FanpageList *pages);
FanpageProfile *collector_find_fanpage_by_id(const FanpageList *pages, int id);
FanpageProfile *collector_find_fanpage_by_platform(const FanpageList *pages, const char *platform);
FanpageProfile *collector_find_fanpage_by_verify_token(const FanpageList *pages, const char *token);
FanpageProfile *collector_find_fanpage_by_ext_id(const FanpageList *pages, const char *ext_id);
FanpageProfile *collector_add_or_update_fanpage(
    FanpageList *pages,
    int id,
    const char *platform,
    const char *page_name,
    const char *page_handle,
    const char *category_desc,
    const char *welcome_msg,
    const char *external_page_id,
    const char *verify_token,
    const char *access_token
);
int collector_load_fanpages_csv(FanpageList *pages, const char *csv_path);
int collector_save_fanpages_csv(const FanpageList *pages, const char *csv_path);
void collector_seed_default_fanpages(FanpageList *pages);

/* Direct Message linked list operations */
void collector_init_messages(MessageList *msgs);
void collector_free_messages(MessageList *msgs);
DirectMessage *collector_add_message(
    MessageList *msgs,
    int fanpage_id,
    const char *platform,
    const char *sender_id,
    const char *sender_name,
    const char *direction,
    const char *message_text,
    const char *created_at,
    int is_external_fb
);
int collector_load_messages_csv(MessageList *msgs, const char *csv_path);
int collector_save_messages_csv(const MessageList *msgs, const char *csv_path);
void collector_seed_default_messages(MessageList *msgs, const FanpageList *pages);

#endif /* COLLECTOR_H */
