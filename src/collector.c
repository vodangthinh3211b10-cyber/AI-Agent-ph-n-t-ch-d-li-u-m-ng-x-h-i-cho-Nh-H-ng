#include "collector.h"
#include "analyzer.h"
#include "sorter.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void to_lower_ascii(const char *src, char *dst, size_t dst_size) {
    size_t i = 0U;
    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1U < dst_size) {
        unsigned char uc = (unsigned char)src[i];
        dst[i] = (char)tolower(uc);
        i++;
    }
    dst[i] = '\0';
}

void collector_copy_string(char *dst, size_t dst_size, const char *src) {
    size_t i = 0U;
    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1U < dst_size) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void collector_sanitize_text(const char *src, char *dst, size_t dst_size) {
    size_t out_idx = 0U;
    int prev_was_space = 1;

    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    for (size_t i = 0U; src[i] != '\0' && out_idx + 1U < dst_size; i++) {
        unsigned char uc = (unsigned char)src[i];
        if (uc == '\r' || uc == '\n' || uc == '\t' || uc == ' ') {
            if (!prev_was_space) {
                dst[out_idx++] = ' ';
                prev_was_space = 1;
            }
        } else if (uc < 0x20U || uc == 0x7FU) {
            continue;
        } else {
            dst[out_idx++] = (char)uc;
            prev_was_space = 0;
        }
    }

    while (out_idx > 0U && dst[out_idx - 1U] == ' ') {
        out_idx--;
    }
    dst[out_idx] = '\0';
}

int collector_normalize_platform(const char *input, char *out_platform, size_t out_size) {
    char cleaned[PLATFORM_MAX_LEN];
    char lower[PLATFORM_MAX_LEN];

    if (input == NULL || out_platform == NULL || out_size == 0U) {
        return 0;
    }
    collector_sanitize_text(input, cleaned, sizeof(cleaned));
    to_lower_ascii(cleaned, lower, sizeof(lower));

    if (strcmp(lower, "facebook") == 0 || strcmp(lower, "fb") == 0 ||
        strcmp(lower, "fanpage") == 0 || strcmp(lower, "messenger") == 0) {
        collector_copy_string(out_platform, out_size, PLATFORM_FACEBOOK);
        return 1;
    }
    if (strcmp(lower, "instagram") == 0 || strcmp(lower, "ig") == 0 ||
        strcmp(lower, "insta") == 0 || strcmp(lower, "ig dm") == 0) {
        collector_copy_string(out_platform, out_size, PLATFORM_INSTAGRAM);
        return 1;
    }
    if (strcmp(lower, "telegram") == 0 || strcmp(lower, "tg") == 0 ||
        strcmp(lower, "tele") == 0) {
        collector_copy_string(out_platform, out_size, PLATFORM_TELEGRAM);
        return 1;
    }

    return 0;
}

void collector_normalize_post_type(const char *input, char *out_type, size_t out_size) {
    char cleaned[POST_TYPE_MAX_LEN];
    char lower[POST_TYPE_MAX_LEN];

    if (out_type == NULL || out_size == 0U) {
        return;
    }
    if (input == NULL || input[0] == '\0') {
        collector_copy_string(out_type, out_size, "Đánh giá sao");
        return;
    }

    collector_sanitize_text(input, cleaned, sizeof(cleaned));
    to_lower_ascii(cleaned, lower, sizeof(lower));

    if (strstr(lower, "check") != NULL) {
        collector_copy_string(out_type, out_size, "Check-in");
    } else if (strstr(lower, "binh") != NULL || strstr(lower, "bình") != NULL ||
               strstr(lower, "comment") != NULL) {
        collector_copy_string(out_type, out_size, "Bình luận");
    } else if (cleaned[0] != '\0') {
        collector_copy_string(out_type, out_size, cleaned);
    } else {
        collector_copy_string(out_type, out_size, "Đánh giá sao");
    }
}

void collector_format_hashtags(const char *input, char *out_hashtags, size_t out_size) {
    char cleaned[HASHTAGS_MAX_LEN];
    size_t out_idx = 0U;
    size_t i = 0U;

    if (out_hashtags == NULL || out_size == 0U) {
        return;
    }
    if (input == NULL) {
        out_hashtags[0] = '\0';
        return;
    }

    collector_sanitize_text(input, cleaned, sizeof(cleaned));
    if (cleaned[0] == '\0') {
        collector_copy_string(out_hashtags, out_size, "#BigFood");
        return;
    }

    while (cleaned[i] != '\0' && out_idx + 2U < out_size) {
        while (cleaned[i] == ' ' || cleaned[i] == ',') {
            i++;
        }
        if (cleaned[i] == '\0') {
            break;
        }
        if (out_idx > 0U && out_idx + 1U < out_size) {
            out_hashtags[out_idx++] = ' ';
        }
        if (cleaned[i] != '#' && out_idx + 1U < out_size) {
            out_hashtags[out_idx++] = '#';
        }
        while (cleaned[i] != '\0' && cleaned[i] != ' ' && cleaned[i] != ',' &&
               out_idx + 1U < out_size) {
            out_hashtags[out_idx++] = cleaned[i++];
        }
    }
    out_hashtags[out_idx] = '\0';
}

void collector_current_timestamp(char *out_buf, size_t out_size) {
    time_t now;
    struct tm *tm_info;

    if (out_buf == NULL || out_size == 0U) {
        return;
    }
    now = time(NULL);
    tm_info = localtime(&now);
    if (tm_info == NULL) {
        collector_copy_string(out_buf, out_size, "2026-01-01 00:00:00");
        return;
    }
    if (strftime(out_buf, out_size, "%Y-%m-%d %H:%M:%S", tm_info) == 0U) {
        collector_copy_string(out_buf, out_size, "2026-01-01 00:00:00");
    }
}

void collector_init_list(ReviewList *list) {
    if (list == NULL) {
        return;
    }
    list->head = NULL;
    list->count = 0;
    list->next_id = 1;
}

void collector_free_list(ReviewList *list) {
    SocialPost *curr;
    SocialPost *next_node;

    if (list == NULL) {
        return;
    }
    curr = list->head;
    while (curr != NULL) {
        next_node = curr->next;
        free(curr);
        curr = next_node;
    }
    list->head = NULL;
    list->count = 0;
    list->next_id = 1;
}

SocialPost *collector_create_node(
    int id,
    const char *platform,
    const char *post_type,
    double star_rating,
    const char *content,
    const char *hashtags,
    const char *created_at
) {
    char norm_platform[PLATFORM_MAX_LEN];
    char clean_content[CONTENT_MAX_LEN];
    SocialPost *node;

    if (!collector_normalize_platform(platform, norm_platform, sizeof(norm_platform))) {
        return NULL;
    }
    if (star_rating < 0.5 || star_rating > 5.0) {
        return NULL;
    }
    collector_sanitize_text(content, clean_content, sizeof(clean_content));
    if (clean_content[0] == '\0') {
        return NULL;
    }

    node = (SocialPost *)calloc(1U, sizeof(SocialPost));
    if (node == NULL) {
        return NULL;
    }

    node->id = id;
    collector_copy_string(node->platform, sizeof(node->platform), norm_platform);
    collector_normalize_post_type(post_type, node->post_type, sizeof(node->post_type));
    node->star_rating = star_rating;
    collector_copy_string(node->content, sizeof(node->content), clean_content);
    collector_format_hashtags(hashtags, node->hashtags, sizeof(node->hashtags));

    if (created_at != NULL && created_at[0] != '\0') {
        char clean_time[TIMESTAMP_MAX_LEN];
        collector_sanitize_text(created_at, clean_time, sizeof(clean_time));
        collector_copy_string(node->created_at, sizeof(node->created_at), clean_time);
    } else {
        collector_current_timestamp(node->created_at, sizeof(node->created_at));
    }

    node->raw_sentiment_score = 0.0;
    node->priority_score = 0.0;
    collector_copy_string(node->category, sizeof(node->category), CAT_FOOD_QUALITY);
    collector_copy_string(node->target_dept, sizeof(node->target_dept), DEPT_KITCHEN);
    node->is_complaint = 0;
    if (strlen(node->created_at) >= 10U) {
        memcpy(node->review_date, node->created_at, 10U);
        node->review_date[10] = '\0';
    }
    node->table_id[0] = '\0';
    node->dish_name[0] = '\0';
    node->matched_depts[0] = '\0';
    node->assigned_user_ids[0] = '\0';
    node->is_urgent = (star_rating <= 3.0) ? 1 : 0;
    collector_copy_string(node->staff_status, sizeof(node->staff_status), "UNREAD");
    node->staff_note[0] = '\0';
    node->next = NULL;

    return node;
}

int collector_append_node(ReviewList *list, SocialPost *node) {
    SocialPost *tail;

    if (list == NULL || node == NULL) {
        return 0;
    }
    node->next = NULL;
    if (list->head == NULL) {
        list->head = node;
    } else {
        tail = list->head;
        while (tail->next != NULL) {
            tail = tail->next;
        }
        tail->next = node;
    }
    list->count++;
    if (node->id >= list->next_id) {
        list->next_id = node->id + 1;
    }
    return 1;
}

SocialPost *collector_add_review(
    ReviewList *list,
    const char *platform,
    const char *post_type,
    double star_rating,
    const char *content,
    const char *hashtags,
    const char *created_at
) {
    SocialPost *node;
    int new_id;

    if (list == NULL) {
        return NULL;
    }
    new_id = list->next_id;
    node = collector_create_node(
        new_id,
        platform,
        post_type,
        star_rating,
        content,
        hashtags,
        created_at
    );
    if (node == NULL) {
        return NULL;
    }
    if (!collector_append_node(list, node)) {
        free(node);
        return NULL;
    }
    return node;
}

SocialPost *collector_find_by_id(const ReviewList *list, int id) {
    SocialPost *curr;

    if (list == NULL || id <= 0) {
        return NULL;
    }
    curr = list->head;
    while (curr != NULL) {
        if (curr->id == id) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

int collector_delete_by_id(ReviewList *list, int id) {
    SocialPost *curr;
    SocialPost *prev = NULL;

    if (list == NULL || id <= 0) {
        return 0;
    }
    curr = list->head;
    while (curr != NULL) {
        if (curr->id == id) {
            if (prev == NULL) {
                list->head = curr->next;
            } else {
                prev->next = curr->next;
            }
            free(curr);
            list->count--;
            return 1;
        }
        prev = curr;
        curr = curr->next;
    }
    return 0;
}

static int parse_csv_line(
    const char *line,
    char fields[][CONTENT_MAX_LEN],
    int max_fields
) {
    int field_idx = 0;
    size_t out_idx = 0U;
    size_t i = 0U;
    int in_quotes = 0;

    if (line == NULL || max_fields <= 0) {
        return 0;
    }
    fields[0][0] = '\0';

    while (line[i] != '\0') {
        char c = line[i];
        if (c == '\r' || c == '\n') {
            if (!in_quotes) {
                break;
            }
        }
        if (in_quotes) {
            if (c == '"') {
                if (line[i + 1U] == '"') {
                    if (out_idx + 1U < CONTENT_MAX_LEN) {
                        fields[field_idx][out_idx++] = '"';
                    }
                    i += 2U;
                    continue;
                } else {
                    in_quotes = 0;
                }
            } else {
                if (out_idx + 1U < CONTENT_MAX_LEN) {
                    fields[field_idx][out_idx++] = c;
                }
            }
        } else {
            if (c == '"' && out_idx == 0U) {
                in_quotes = 1;
            } else if (c == ',') {
                fields[field_idx][out_idx] = '\0';
                field_idx++;
                if (field_idx >= max_fields) {
                    return field_idx;
                }
                out_idx = 0U;
                fields[field_idx][0] = '\0';
            } else {
                if (out_idx + 1U < CONTENT_MAX_LEN) {
                    fields[field_idx][out_idx++] = c;
                }
            }
        }
        i++;
    }

    fields[field_idx][out_idx] = '\0';
    return field_idx + 1;
}

static void write_csv_escaped_field(FILE *fp, const char *str) {
    size_t i;
    fputc('"', fp);
    if (str != NULL) {
        for (i = 0U; str[i] != '\0'; i++) {
            if (str[i] == '"') {
                fputc('"', fp);
            }
            fputc(str[i], fp);
        }
    }
    fputc('"', fp);
}

int collector_load_csv(ReviewList *list, const char *csv_path) {
    FILE *fp;
    char line[4096];
    char fields[16][CONTENT_MAX_LEN];
    int loaded = 0;
    int line_num = 0;

    if (list == NULL || csv_path == NULL) {
        return -1;
    }

    fp = fopen(csv_path, "r");
    if (fp == NULL) {
        return -1;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        int col_count;
        int parsed_id;
        double stars;
        const char *platform_col;
        const char *type_col;
        const char *star_col;
        const char *content_col;
        const char *hashtags_col;
        const char *time_col;
        SocialPost *node;

        line_num++;
        if (line[0] == '\n' || line[0] == '\r' || line[0] == '\0') {
            continue;
        }

        col_count = parse_csv_line(line, fields, 16);
        if (col_count < 5) {
            continue;
        }

        if (line_num == 1 &&
            (strcmp(fields[0], "id") == 0 || strcmp(fields[0], "ID") == 0 ||
             strcmp(fields[1], "platform") == 0)) {
            continue;
        }

        parsed_id = atoi(fields[0]);
        if (parsed_id <= 0 || collector_find_by_id(list, parsed_id) != NULL) {
            parsed_id = list->next_id;
        }

        if (col_count >= 7) {
            platform_col = fields[1];
            type_col = fields[2];
            star_col = fields[3];
            content_col = fields[4];
            hashtags_col = fields[5];
            time_col = fields[6];
        } else {
            platform_col = fields[1];
            type_col = "Đánh giá sao";
            star_col = fields[2];
            content_col = fields[3];
            hashtags_col = fields[4];
            time_col = (col_count == 6) ? fields[5] : "";
        }

        stars = strtod(star_col, NULL);
        node = collector_create_node(
            parsed_id,
            platform_col,
            type_col,
            stars,
            content_col,
            hashtags_col,
            time_col
        );
        if (node != NULL) {
            if (col_count >= 8 && fields[7][0] != '\0') {
                collector_copy_string(node->review_date, sizeof(node->review_date), fields[7]);
            }
            if (col_count >= 9) {
                collector_copy_string(node->table_id, sizeof(node->table_id), fields[8]);
            }
            if (col_count >= 10) {
                collector_copy_string(node->dish_name, sizeof(node->dish_name), fields[9]);
            }
            if (col_count >= 11) {
                collector_copy_string(node->assigned_user_ids, sizeof(node->assigned_user_ids), fields[10]);
            }
            if (col_count >= 12 && fields[11][0] != '\0') {
                node->is_urgent = atoi(fields[11]) != 0 ? 1 : 0;
            }
            if (col_count >= 13 && fields[12][0] != '\0') {
                collector_copy_string(node->staff_status, sizeof(node->staff_status), fields[12]);
            }
            if (col_count >= 14) {
                collector_copy_string(node->staff_note, sizeof(node->staff_note), fields[13]);
            }
            if (collector_append_node(list, node)) {
                loaded++;
            } else {
                free(node);
            }
        }
    }

    if (fclose(fp) != 0) {
        return loaded > 0 ? loaded : -1;
    }
    return loaded;
}

int collector_save_csv(const ReviewList *list, const char *csv_path) {
    FILE *fp;
    SocialPost *curr;

    if (list == NULL || csv_path == NULL) {
        return 0;
    }

    fp = fopen(csv_path, "w");
    if (fp == NULL) {
        return 0;
    }

    if (fprintf(fp, "id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note\n") < 0) {
        fclose(fp);
        return 0;
    }

    curr = list->head;
    while (curr != NULL) {
        if (fprintf(fp, "%d,", curr->id) < 0) {
            fclose(fp);
            return 0;
        }
        write_csv_escaped_field(fp, curr->platform);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->post_type);
        {
            double rounded = (double)((int)(curr->star_rating + 0.5));
            double diff = curr->star_rating - rounded;
            if (diff < 0.0) diff = -diff;
            if (diff < 0.05) {
                if (fprintf(fp, ",%d,", (int)(curr->star_rating + 0.5)) < 0) {
                    fclose(fp);
                    return 0;
                }
            } else {
                if (fprintf(fp, ",%.1f,", curr->star_rating) < 0) {
                    fclose(fp);
                    return 0;
                }
            }
        }
        write_csv_escaped_field(fp, curr->content);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->hashtags);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->created_at);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->review_date);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->table_id);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->dish_name);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->assigned_user_ids);
        fprintf(fp, ",%d,", curr->is_urgent ? 1 : 0);
        write_csv_escaped_field(fp, curr->staff_status[0] ? curr->staff_status : "UNREAD");
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->staff_note);
        fputc('\n', fp);

        curr = curr->next;
    }

    if (fclose(fp) != 0) {
        return 0;
    }
    return 1;
}

SocialPost *collector_simulate_review(ReviewList *list, const char *preferred_platform) {
    typedef struct SimTemplate {
        const char *platform;
        const char *post_type;
        int stars;
        const char *content;
        const char *hashtags;
    } SimTemplate;

    static const SimTemplate templates[] = {
        {
            "Facebook", "Bình luận", 1,
            "Pizza bò xào giao ra bàn bị nguội ngắt, đế bánh hơi cứng và chờ gần 35 phút mới có món!",
            "#BigFood #PizzaBoXao #ReviewThat"
        },
        {
            "Instagram", "Check-in", 5,
            "Check-in góc bánh mỳ hảo hạng siêu giòn tại BigFood Restaurant, view ấm cúng chụp hình cực đẹp!",
            "#BigFood #BanhMyHaoHang #CheckInInstagram #FoodReview"
        },
        {
            "Telegram", "Đánh giá sao", 2,
            "Nhắn Telegram đặt bàn trước cho 6 người tối thứ 7 nhưng tới nơi vẫn phải chờ 20 phút chưa xếp chỗ.",
            "#BigFood #TelegramBot #DatBan"
        },
        {
            "Facebook", "Đánh giá sao", 2,
            "Hóa đơn thanh toán tính dư thêm 1 phần khoai tây và chưa áp dụng mã khuyến mãi thành viên.",
            "#BigFood #HoaDon #KhieuNai"
        },
        {
            "Instagram", "Bình luận", 1,
            "Nhân viên phục vụ khu tầng 2 thái độ hơi lạnh nhạt, gọi nước 3 lần mới mang ra.",
            "#BigFood #PhucVuCham #InstagramFood"
        },
        {
            "Telegram", "Check-in", 5,
            "Cả gia đình 5 người ăn cuối tuần rất hài lòng, nhân viên nhiệt tình và bánh mỳ nóng giòn thơm bơ tỏi.",
            "#BigFood #GiaDinh #CheckIn"
        },
        {
            "Facebook", "Bình luận", 2,
            "Khu vực gần cửa kính máy lạnh hơi yếu nên khá nóng và ồn vào giờ cao điểm buổi trưa.",
            "#BigFood #KhongGian #GopY"
        },
        {
            "Instagram", "Đánh giá sao", 5,
            "American Pizza phô mai kéo sợi béo ngậy, giao hàng nhanh đúng giờ còn nóng hổi!",
            "#BigFood #AmericanPizza #GiaoHangNhanh"
        },
        {
            "Telegram", "Bình luận", 1,
            "Phát hiện sợi tóc trong đĩa salad ăn kèm pizza, đề nghị bếp kiểm tra lại quy trình vệ sinh ngay!",
            "#BigFood #VeSinhThucPham #KhanCap"
        }
    };

    static size_t sim_cursor = 0U;
    char chosen_platform[PLATFORM_MAX_LEN];
    const SimTemplate *chosen = NULL;
    size_t total = sizeof(templates) / sizeof(templates[0]);
    int use_preferred = 0;

    if (list == NULL) {
        return NULL;
    }

    if (preferred_platform != NULL && preferred_platform[0] != '\0') {
        use_preferred = collector_normalize_platform(
            preferred_platform,
            chosen_platform,
            sizeof(chosen_platform)
        );
    }

    if (use_preferred) {
        for (size_t offset = 0U; offset < total; offset++) {
            size_t idx = (sim_cursor + offset) % total;
            if (strcmp(templates[idx].platform, chosen_platform) == 0) {
                chosen = &templates[idx];
                sim_cursor = (idx + 1U) % total;
                break;
            }
        }
    }

    if (chosen == NULL) {
        chosen = &templates[sim_cursor % total];
        sim_cursor = (sim_cursor + 1U) % total;
    }

    return collector_add_review(
        list,
        use_preferred ? chosen_platform : chosen->platform,
        chosen->post_type,
        chosen->stars,
        chosen->content,
        chosen->hashtags,
        NULL
    );
}

/* ================= FANPAGE PROFILE MANAGEMENT ================= */

void collector_init_fanpages(FanpageList *pages) {
    if (pages == NULL) {
        return;
    }
    pages->head = NULL;
    pages->count = 0;
    pages->next_id = 1;
}

void collector_free_fanpages(FanpageList *pages) {
    FanpageProfile *curr;
    FanpageProfile *nxt;
    if (pages == NULL) {
        return;
    }
    curr = pages->head;
    while (curr != NULL) {
        nxt = curr->next;
        free(curr);
        curr = nxt;
    }
    pages->head = NULL;
    pages->count = 0;
    pages->next_id = 1;
}

FanpageProfile *collector_find_fanpage_by_id(const FanpageList *pages, int id) {
    FanpageProfile *curr;
    if (pages == NULL || id <= 0) {
        return NULL;
    }
    curr = pages->head;
    while (curr != NULL) {
        if (curr->id == id) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

FanpageProfile *collector_find_fanpage_by_platform(const FanpageList *pages, const char *platform) {
    char norm[PLATFORM_MAX_LEN];
    FanpageProfile *curr;
    if (pages == NULL || !collector_normalize_platform(platform, norm, sizeof(norm))) {
        return NULL;
    }
    curr = pages->head;
    while (curr != NULL) {
        if (strcmp(curr->platform, norm) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

FanpageProfile *collector_find_fanpage_by_verify_token(const FanpageList *pages, const char *token) {
    FanpageProfile *curr;
    if (pages == NULL || token == NULL || token[0] == '\0') {
        return NULL;
    }
    curr = pages->head;
    while (curr != NULL) {
        if (curr->verify_token[0] != '\0' && strcmp(curr->verify_token, token) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

FanpageProfile *collector_find_fanpage_by_ext_id(const FanpageList *pages, const char *ext_id) {
    FanpageProfile *curr;
    if (pages == NULL || ext_id == NULL || ext_id[0] == '\0') {
        return NULL;
    }
    curr = pages->head;
    while (curr != NULL) {
        if (curr->external_page_id[0] != '\0' &&
            strcmp(curr->external_page_id, ext_id) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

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
) {
    char norm_platform[PLATFORM_MAX_LEN];
    char clean_name[PAGE_NAME_MAX_LEN];
    FanpageProfile *target = NULL;

    if (pages == NULL || !collector_normalize_platform(platform, norm_platform, sizeof(norm_platform))) {
        return NULL;
    }
    collector_sanitize_text(page_name, clean_name, sizeof(clean_name));
    if (clean_name[0] == '\0') {
        return NULL;
    }

    if (id > 0) {
        target = collector_find_fanpage_by_id(pages, id);
    }

    if (target == NULL) {
        target = (FanpageProfile *)calloc(1U, sizeof(FanpageProfile));
        if (target == NULL) {
            return NULL;
        }
        target->id = (id > 0) ? id : pages->next_id;
        target->is_active = 1;
        target->next = NULL;

        if (pages->head == NULL) {
            pages->head = target;
        } else {
            FanpageProfile *tail = pages->head;
            while (tail->next != NULL) {
                tail = tail->next;
            }
            tail->next = target;
        }
        pages->count++;
        if (target->id >= pages->next_id) {
            pages->next_id = target->id + 1;
        }
    }

    collector_copy_string(target->platform, sizeof(target->platform), norm_platform);
    collector_copy_string(target->page_name, sizeof(target->page_name), clean_name);

    if (page_handle != NULL && page_handle[0] != '\0') {
        collector_sanitize_text(page_handle, target->page_handle, sizeof(target->page_handle));
    } else {
        collector_copy_string(target->page_handle, sizeof(target->page_handle), "@bigfood.official");
    }

    if (category_desc != NULL && category_desc[0] != '\0') {
        collector_sanitize_text(category_desc, target->category_desc, sizeof(target->category_desc));
    } else {
        collector_copy_string(target->category_desc, sizeof(target->category_desc), "Nhà hàng & Ẩm thực");
    }

    if (welcome_msg != NULL && welcome_msg[0] != '\0') {
        collector_sanitize_text(welcome_msg, target->welcome_msg, sizeof(target->welcome_msg));
    } else {
        collector_copy_string(
            target->welcome_msg,
            sizeof(target->welcome_msg),
            "Xin chào! BigFood Restaurant sẵn sàng hỗ trợ đặt bàn và giải đáp ngay cho bạn."
        );
    }

    if (external_page_id != NULL) {
        collector_sanitize_text(external_page_id, target->external_page_id, sizeof(target->external_page_id));
    }
    if (verify_token != NULL && verify_token[0] != '\0') {
        collector_sanitize_text(verify_token, target->verify_token, sizeof(target->verify_token));
    } else if (target->verify_token[0] == '\0') {
        collector_copy_string(target->verify_token, sizeof(target->verify_token), "bigfood_verify_2026");
    }
    if (access_token != NULL && access_token[0] != '\0') {
        collector_sanitize_text(access_token, target->access_token, sizeof(target->access_token));
    }

    return target;
}

void collector_seed_default_fanpages(FanpageList *pages) {
    if (pages == NULL || pages->count > 0) {
        return;
    }
    collector_add_or_update_fanpage(
        pages, 1, PLATFORM_FACEBOOK,
        "BigFood Restaurant - Fanpage Chính Thức",
        "@bigfood.restaurant.vn",
        "Nhà hàng American Pizza & Bánh Mỳ Hảo Hạng",
        "Chào bạn đến với Fanpage BigFood Restaurant! Nhắn tin trực tiếp để đặt bàn, gọi món hoặc phản ánh chất lượng dịch vụ nhé!",
        "", "bigfood_verify_2026", ""
    );
    collector_add_or_update_fanpage(
        pages, 2, PLATFORM_INSTAGRAM,
        "BigFood Instagram Official",
        "@bigfood.instagram",
        "Nhắn tin DM Instagram & Ưu đãi Check-in",
        "Hello bạn từ Instagram! Nhắn tin DM cho BigFood để đặt bàn, hỏi menu hoặc nhận ưu đãi check-in nhé!",
        "", "bigfood_ig_verify_2026", ""
    );
    collector_add_or_update_fanpage(
        pages, 3, PLATFORM_TELEGRAM,
        "BigFood Telegram Bot",
        "@BigFood_NhaHang_bot",
        "Đặt bàn & CSKH tức thì qua Telegram",
        "Xin chào! Nhắn tin tới Bot Telegram của BigFood để đặt bàn, gọi món hoặc phản ánh dịch vụ nhé!",
        "BigFood_NhaHang_bot", "bigfood_tg_2026", ""
    );
}

int collector_load_fanpages_csv(FanpageList *pages, const char *csv_path) {
    FILE *fp;
    char line[4096];
    char fields[11][CONTENT_MAX_LEN];
    int loaded = 0;
    int line_num = 0;

    if (pages == NULL || csv_path == NULL) {
        return -1;
    }
    fp = fopen(csv_path, "r");
    if (fp == NULL) {
        return -1;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        int col_count;
        int parsed_id;
        FanpageProfile *fp_node;

        line_num++;
        if (line[0] == '\n' || line[0] == '\r' || line[0] == '\0') {
            continue;
        }
        col_count = parse_csv_line(line, fields, 11);
        if (col_count < 6) {
            continue;
        }
        if (line_num == 1 && strcmp(fields[0], "id") == 0) {
            continue;
        }
        parsed_id = atoi(fields[0]);
        fp_node = collector_add_or_update_fanpage(
            pages,
            parsed_id,
            fields[1],
            fields[2],
            fields[3],
            fields[4],
            fields[5],
            (col_count > 6) ? fields[6] : "",
            (col_count > 7) ? fields[7] : "",
            (col_count > 8) ? fields[8] : ""
        );
        if (fp_node != NULL) {
            if (col_count > 9) {
                fp_node->is_active = atoi(fields[9]) != 0 ? 1 : 0;
            }
            loaded++;
        }
    }
    fclose(fp);
    return loaded;
}

int collector_save_fanpages_csv(const FanpageList *pages, const char *csv_path) {
    FILE *fp;
    FanpageProfile *curr;

    if (pages == NULL || csv_path == NULL) {
        return 0;
    }
    fp = fopen(csv_path, "w");
    if (fp == NULL) {
        return 0;
    }
    if (fprintf(fp, "id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active\n") < 0) {
        fclose(fp);
        return 0;
    }
    curr = pages->head;
    while (curr != NULL) {
        fprintf(fp, "%d,", curr->id);
        write_csv_escaped_field(fp, curr->platform);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->page_name);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->page_handle);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->category_desc);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->welcome_msg);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->external_page_id);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->verify_token);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->access_token);
        fprintf(fp, ",%d\n", curr->is_active);
        curr = curr->next;
    }
    return fclose(fp) == 0;
}

/* ================= DIRECT MESSAGING (OMNICHANNEL INBOX) ================= */

void collector_init_messages(MessageList *msgs) {
    if (msgs == NULL) {
        return;
    }
    msgs->head = NULL;
    msgs->count = 0;
    msgs->next_id = 1;
}

void collector_free_messages(MessageList *msgs) {
    DirectMessage *curr;
    DirectMessage *nxt;
    if (msgs == NULL) {
        return;
    }
    curr = msgs->head;
    while (curr != NULL) {
        nxt = curr->next;
        free(curr);
        curr = nxt;
    }
    msgs->head = NULL;
    msgs->count = 0;
    msgs->next_id = 1;
}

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
) {
    char norm_platform[PLATFORM_MAX_LEN];
    char clean_msg[CONTENT_MAX_LEN];
    char clean_sender_id[EXTERNAL_ID_MAX_LEN];
    char clean_sender_name[SENDER_MAX_LEN];
    DirectMessage *node;
    RouteResult route;

    if (msgs == NULL || !collector_normalize_platform(platform, norm_platform, sizeof(norm_platform))) {
        return NULL;
    }
    collector_sanitize_text(message_text, clean_msg, sizeof(clean_msg));
    if (clean_msg[0] == '\0') {
        return NULL;
    }
    collector_sanitize_text(sender_id, clean_sender_id, sizeof(clean_sender_id));
    if (clean_sender_id[0] == '\0') {
        collector_copy_string(clean_sender_id, sizeof(clean_sender_id), "guest_fb_1");
    }
    collector_sanitize_text(sender_name, clean_sender_name, sizeof(clean_sender_name));
    if (clean_sender_name[0] == '\0') {
        collector_copy_string(clean_sender_name, sizeof(clean_sender_name), clean_sender_id);
    }

    node = (DirectMessage *)calloc(1U, sizeof(DirectMessage));
    if (node == NULL) {
        return NULL;
    }

    node->id = msgs->next_id;
    node->fanpage_id = (fanpage_id > 0) ? fanpage_id : 1;
    collector_copy_string(node->platform, sizeof(node->platform), norm_platform);
    collector_copy_string(node->sender_id, sizeof(node->sender_id), clean_sender_id);
    collector_copy_string(node->sender_name, sizeof(node->sender_name), clean_sender_name);

    if (direction != NULL && strcmp(direction, "OUTBOUND") == 0) {
        collector_copy_string(node->direction, sizeof(node->direction), "OUTBOUND");
        collector_copy_string(node->category, sizeof(node->category), CAT_BOOKING_SOCIAL);
        collector_copy_string(node->target_dept, sizeof(node->target_dept), DEPT_SERVICE);
        collector_copy_string(node->urgency, sizeof(node->urgency), "Đã phản hồi");
        node->sentiment_score = 0.60;
    } else {
        collector_copy_string(node->direction, sizeof(node->direction), "INBOUND");
        sorter_route_request(clean_msg, &route);
        collector_copy_string(node->category, sizeof(node->category), route.category);
        collector_copy_string(node->target_dept, sizeof(node->target_dept), route.target_dept);
        collector_copy_string(node->urgency, sizeof(node->urgency), route.urgency);
        node->sentiment_score = analyzer_compute_sentiment(3, clean_msg, "");
    }

    collector_copy_string(node->message_text, sizeof(node->message_text), clean_msg);
    if (created_at != NULL && created_at[0] != '\0') {
        char clean_t[TIMESTAMP_MAX_LEN];
        collector_sanitize_text(created_at, clean_t, sizeof(clean_t));
        collector_copy_string(node->created_at, sizeof(node->created_at), clean_t);
    } else {
        collector_current_timestamp(node->created_at, sizeof(node->created_at));
    }

    node->is_external_fb = is_external_fb ? 1 : 0;
    node->next = NULL;

    if (msgs->head == NULL) {
        msgs->head = node;
    } else {
        DirectMessage *tail = msgs->head;
        while (tail->next != NULL) {
            tail = tail->next;
        }
        tail->next = node;
    }
    msgs->count++;
    msgs->next_id++;
    return node;
}

void collector_seed_default_messages(MessageList *msgs, const FanpageList *pages) {
    FanpageProfile *fb = collector_find_fanpage_by_platform(pages, PLATFORM_FACEBOOK);
    FanpageProfile *ig = collector_find_fanpage_by_platform(pages, PLATFORM_INSTAGRAM);
    int fb_id = (fb != NULL) ? fb->id : 1;
    int ig_id = (ig != NULL) ? ig->id : 2;

    if (msgs == NULL || msgs->count > 0) {
        return;
    }
    collector_add_message(
        msgs, fb_id, PLATFORM_FACEBOOK,
        "fb_acc_minhtuan", "Nguyễn Minh Tuấn (Acc FB #2)",
        "INBOUND",
        "Chào Fanpage BigFood, tối nay 19h30 mình cần đặt bàn cho 6 người khu yên tĩnh được không ạ?",
        "2026-11-27 13:50:00", 0
    );
    collector_add_message(
        msgs, fb_id, PLATFORM_FACEBOOK,
        "fb_acc_minhtuan", "Nguyễn Minh Tuấn (Acc FB #2)",
        "OUTBOUND",
        "Chào bạn Minh Tuấn! Bộ phận Đặt bàn BigFood đã giữ bàn VIP 6 người lúc 19h30 tối nay cho bạn rồi ạ.",
        "2026-11-27 13:52:00", 0
    );
    collector_add_message(
        msgs, ig_id, PLATFORM_INSTAGRAM,
        "ig_acc_lananh", "Trần Lan Anh (Instagram)",
        "INBOUND",
        "Shop ơi đơn giao Pizza bò xào mã #BF209 vừa nhận bị nguội và thiếu 1 phần nước ngọt!",
        "2026-11-27 14:02:00", 0
    );
}

int collector_load_messages_csv(MessageList *msgs, const char *csv_path) {
    FILE *fp;
    char line[4096];
    char fields[11][CONTENT_MAX_LEN];
    int loaded = 0;
    int line_num = 0;

    if (msgs == NULL || csv_path == NULL) {
        return -1;
    }
    fp = fopen(csv_path, "r");
    if (fp == NULL) {
        return -1;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        int col_count;
        int parsed_id;
        int fp_id;
        int ext_fb;
        DirectMessage *node;

        line_num++;
        if (line[0] == '\n' || line[0] == '\r' || line[0] == '\0') {
            continue;
        }
        col_count = parse_csv_line(line, fields, 11);
        if (col_count < 8) {
            continue;
        }
        if (line_num == 1 && strcmp(fields[0], "id") == 0) {
            continue;
        }
        parsed_id = atoi(fields[0]);
        fp_id = atoi(fields[1]);
        ext_fb = (col_count > 8) ? atoi(fields[8]) : 0;

        node = collector_add_message(
            msgs,
            fp_id,
            fields[2],
            fields[3],
            fields[4],
            fields[5],
            fields[6],
            fields[7],
            ext_fb
        );
        if (node != NULL) {
            if (parsed_id > 0) {
                node->id = parsed_id;
                if (parsed_id >= msgs->next_id) {
                    msgs->next_id = parsed_id + 1;
                }
            }
            loaded++;
        }
    }
    fclose(fp);
    return loaded;
}

int collector_save_messages_csv(const MessageList *msgs, const char *csv_path) {
    FILE *fp;
    DirectMessage *curr;

    if (msgs == NULL || csv_path == NULL) {
        return 0;
    }
    fp = fopen(csv_path, "w");
    if (fp == NULL) {
        return 0;
    }
    if (fprintf(fp, "id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb\n") < 0) {
        fclose(fp);
        return 0;
    }
    curr = msgs->head;
    while (curr != NULL) {
        fprintf(fp, "%d,%d,", curr->id, curr->fanpage_id);
        write_csv_escaped_field(fp, curr->platform);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->sender_id);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->sender_name);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->direction);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->message_text);
        fputc(',', fp);
        write_csv_escaped_field(fp, curr->created_at);
        fprintf(fp, ",%d\n", curr->is_external_fb);
        curr = curr->next;
    }
    return fclose(fp) == 0;
}
