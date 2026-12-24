#include "analyzer.h"
#include "collector.h"
#include "sorter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct SentimentLexeme {
    const char *phrase;
    double delta;
    int exact_utf8;
} SentimentLexeme;

static int match_lexeme(const char *text, const SentimentLexeme *lex) {
    if (lex->exact_utf8) {
        return sorter_text_contains_exact(text, lex->phrase);
    }
    return sorter_text_contains_keyword(text, lex->phrase);
}

double analyzer_compute_sentiment(double star_rating, const char *content, const char *hashtags) {
    static const SentimentLexeme pos_lexemes[] = {
        {"tuyet voi", 0.35, 0}, {"xuat sac", 0.35, 0}, {"ngon", 0.25, 0}, {"rat ngon", 0.35, 0},
        {"hao hang", 0.26, 0}, {"gion", 0.18, 0}, {"nong hoi", 0.22, 0}, {"thom", 0.18, 0},
        {"hai long", 0.30, 0}, {"nhiet tinh", 0.28, 0}, {"than thien", 0.25, 0},
        {"chu dao", 0.25, 0}, {"sach se", 0.22, 0}, {"đẹp", 0.20, 1}, {"cuc dep", 0.24, 0},
        {"am cung", 0.22, 0}, {"dang tien", 0.24, 0}, {"hop ly", 0.18, 0},
        {"yeu thich", 0.24, 0}, {"quay lai", 0.26, 0}, {"10 diem", 0.35, 0}
    };

    static const SentimentLexeme neg_lexemes[] = {
        {"tệ", -0.36, 1}, {"qua te", -0.48, 0}, {"te hai", -0.50, 0}, {"kinh khung", -0.50, 0}, {"that vong", -0.42, 0},
        {"nguội", -0.34, 1}, {"bi nguoi", -0.36, 0}, {"nguoi ngat", -0.42, 0},
        {"chậm", -0.32, 1}, {"qua cham", -0.40, 0}, {"cham chap", -0.42, 0}, {"le me", -0.45, 0},
        {"doi lau", -0.38, 0}, {"cho lau", -0.38, 0}, {"bat cho", -0.42, 0}, {"bat doi", -0.42, 0},
        {"qua lau", -0.40, 0}, {"lau qua", -0.40, 0},
        {"khong ngon", -0.45, 0}, {"dở", -0.40, 1}, {"do qua", -0.45, 0}, {"do te", -0.50, 0},
        {"kém", -0.36, 1}, {"chán", -0.35, 1}, {"chan qua", -0.40, 0}, {"nhat nheo", -0.35, 0},
        {"tanh", -0.40, 0}, {"khét", -0.40, 1}, {"cháy", -0.35, 1}, {"sống", -0.35, 1},
        {"lanh nhat", -0.36, 0}, {"tho o", -0.40, 0}, {"bat lich su", -0.45, 0}, {"mat lich su", -0.45, 0},
        {"cuc suc", -0.48, 0}, {"thai do", -0.32, 0}, {"kho chiu", -0.38, 0},
        {"khong quay lai", -0.50, 0}, {"phi tien", -0.45, 0},
        {"khieu nai", -0.40, 0}, {"tinh nham", -0.42, 0}, {"sai bill", -0.40, 0}, {"tinh du", -0.38, 0},
        {"đắt", -0.22, 1}, {"gia cao", -0.24, 0}, {"hoi cao", -0.20, 0}, {"mắc", -0.22, 1},
        {"ngo doc", -0.65, 0}, {"dau bung", -0.60, 0},
        {"tóc", -0.45, 1}, {"soi toc", -0.45, 0},
        {"ruồi", -0.55, 1}, {"gián", -0.55, 1}, {"oi thiu", -0.60, 0},
        {"bẩn", -0.34, 1}, {"dơ", -0.38, 1}, {"on ao", -0.28, 0}, {"nong buc", -0.30, 0},
        {"hoan tien", -0.42, 0}, {"buc minh", -0.38, 0},
        {"quen mon", -0.36, 0}, {"sai mon", -0.36, 0}, {"thieu mon", -0.38, 0}, {"nham mon", -0.36, 0},
        {"giao tre", -0.36, 0}
    };

    char combined[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 8];
    double base_score;
    double lexical_shift = 0.0;
    size_t i;

    if (star_rating <= 1.0) {
        base_score = -0.72;
    } else if (star_rating <= 2.0) {
        base_score = -0.72 + (star_rating - 1.0) * 0.37;
    } else if (star_rating <= 3.0) {
        base_score = -0.35 + (star_rating - 2.0) * 0.35;
    } else if (star_rating <= 4.0) {
        base_score = (star_rating - 3.0) * 0.42;
    } else if (star_rating <= 5.0) {
        base_score = 0.42 + (star_rating - 4.0) * 0.36;
    } else {
        base_score = 0.78;
    }

    snprintf(
        combined,
        sizeof(combined),
        "%s %s",
        content != NULL ? content : "",
        hashtags != NULL ? hashtags : ""
    );

    for (i = 0U; i < sizeof(pos_lexemes) / sizeof(pos_lexemes[0]); i++) {
        if (match_lexeme(combined, &pos_lexemes[i])) {
            lexical_shift += pos_lexemes[i].delta;
        }
    }

    for (i = 0U; i < sizeof(neg_lexemes) / sizeof(neg_lexemes[0]); i++) {
        if (match_lexeme(combined, &neg_lexemes[i])) {
            lexical_shift += neg_lexemes[i].delta;
        }
    }

    if (lexical_shift > 0.45) {
        lexical_shift = 0.45;
    }
    if (lexical_shift < -0.60) {
        lexical_shift = -0.60;
    }

    base_score += lexical_shift;
    if (base_score > 1.0) {
        base_score = 1.0;
    }
    if (base_score < -1.0) {
        base_score = -1.0;
    }
    return base_score;
}

const char *analyzer_sentiment_label(const SocialPost *post) {
    if (post == NULL) {
        return SENTIMENT_NEU_LABEL;
    }
    if (post->raw_sentiment_score >= 0.20 ||
        (post->star_rating >= 4 && post->raw_sentiment_score >= 0.05)) {
        return SENTIMENT_POS_LABEL;
    }
    if (post->raw_sentiment_score <= -0.15 ||
        (post->star_rating <= 2 && post->raw_sentiment_score <= 0.15)) {
        return SENTIMENT_NEG_LABEL;
    }
    return SENTIMENT_NEU_LABEL;
}

typedef struct IssueRule {
    const char *phrase;
    int exact_utf8;
} IssueRule;

typedef struct IssueCatalogItem {
    const char *label;
    const char *category;
    const char *target_dept;
    IssueRule rules[4];
    double base_weight;
} IssueCatalogItem;

static int match_issue_item(const char *combined, const IssueCatalogItem *item) {
    for (int k = 0; k < 4; k++) {
        const char *p = item->rules[k].phrase;
        if (p == NULL || p[0] == '\0') {
            continue;
        }
        if (item->rules[k].exact_utf8) {
            if (sorter_text_contains_exact(combined, p)) {
                return 1;
            }
        } else {
            if (sorter_text_contains_keyword(combined, p)) {
                return 1;
            }
        }
    }
    return 0;
}

static int platform_index(const char *platform) {
    if (strcmp(platform, PLATFORM_FACEBOOK) == 0) {
        return 0;
    }
    if (strcmp(platform, PLATFORM_INSTAGRAM) == 0) {
        return 1;
    }
    return 2;
}

static int dept_index(const char *dept) {
    if (strcmp(dept, DEPT_KITCHEN) == 0) return 0;
    if (strcmp(dept, DEPT_SERVICE) == 0) return 1;
    if (strcmp(dept, DEPT_FINANCE) == 0) return 2;
    if (strcmp(dept, DEPT_AMBIANCE) == 0) return 3;
    return 4;
}

void analyzer_compute(const ReviewList *list, AnalyticsSummary *summary) {
    static const IssueCatalogItem catalog[] = {
        {
            "Nguy cơ an toàn vệ sinh thực phẩm (dị vật / đồ không tươi)",
            CAT_FOOD_QUALITY, DEPT_KITCHEN,
            {{"tóc", 1}, {"ruồi", 1}, {"gián", 1}, {"ngo doc", 0}},
            35.0
        },
        {
            "Món ăn phục vụ bị nguội / chất lượng chế biến chưa đồng đều",
            CAT_FOOD_QUALITY, DEPT_KITCHEN,
            {{"nguội", 1}, {"bi nguoi", 0}, {"cứng", 1}, {"mặn", 1}},
            22.0
        },
        {
            "Thời gian lên món & phục vụ khách chậm giờ cao điểm",
            CAT_STAFF_SERVICE, DEPT_SERVICE,
            {{"chậm", 1}, {"le me", 0}, {"bat cho", 0}, {"qua lau", 0}},
            24.0
        },
        {
            "Thái độ nhân viên phục vụ & CSKH chưa nhiệt tình",
            CAT_STAFF_SERVICE, DEPT_SERVICE,
            {{"thai do", 0}, {"lanh nhat", 0}, {"tho o", 0}, {"bat lich su", 0}},
            26.0
        },
        {
            "Sai sót tính tiền hóa đơn & áp dụng khuyến mãi chưa chuẩn",
            CAT_PRICING, DEPT_FINANCE,
            {{"hoa don", 0}, {"tinh nham", 0}, {"tinh du", 0}, {"sai bill", 0}},
            25.0
        },
        {
            "Không gian ồn ào, điều hòa nóng hoặc bàn ghế chưa sạch",
            CAT_AMBIANCE, DEPT_AMBIANCE,
            {{"may lanh", 0}, {"dieu hoa", 0}, {"ồn", 1}, {"nong buc", 0}},
            20.0
        },
        {
            "Đặt bàn trước & giao hàng online phản hồi chậm / trễ hẹn",
            CAT_BOOKING_SOCIAL, DEPT_BOOKING,
            {{"dat ban", 0}, {"giao tre", 0}, {"nham don", 0}, {"giu cho", 0}},
            21.0
        },
        {
            "Giá món ăn & phụ thu chưa tương xứng kỳ vọng khách hàng",
            CAT_PRICING, DEPT_FINANCE,
            {{"đắt", 1}, {"gia cao", 0}, {"hoi cao", 0}, {"phu thu", 0}},
            16.0
        }
    };

    const size_t catalog_len = sizeof(catalog) / sizeof(catalog[0]);
    int issue_counts[8] = {0};
    double issue_scores[8] = {0.0};
    double platform_star_sum[PLATFORM_COUNT] = {0.0};
    double dept_star_sum[DEPT_COUNT] = {0.0};
    double total_stars = 0.0;
    double total_sentiment = 0.0;
    SocialPost *curr;

    if (summary == NULL) {
        return;
    }
    memset(summary, 0, sizeof(*summary));

    collector_copy_string(summary->platforms[0].platform, PLATFORM_MAX_LEN, PLATFORM_FACEBOOK);
    collector_copy_string(summary->platforms[1].platform, PLATFORM_MAX_LEN, PLATFORM_INSTAGRAM);
    collector_copy_string(summary->platforms[2].platform, PLATFORM_MAX_LEN, PLATFORM_TELEGRAM);

    collector_copy_string(summary->departments[0].department, DEPT_MAX_LEN, DEPT_KITCHEN);
    collector_copy_string(summary->departments[0].category, CATEGORY_MAX_LEN, CAT_FOOD_QUALITY);

    collector_copy_string(summary->departments[1].department, DEPT_MAX_LEN, DEPT_SERVICE);
    collector_copy_string(summary->departments[1].category, CATEGORY_MAX_LEN, CAT_STAFF_SERVICE);

    collector_copy_string(summary->departments[2].department, DEPT_MAX_LEN, DEPT_FINANCE);
    collector_copy_string(summary->departments[2].category, CATEGORY_MAX_LEN, CAT_PRICING);

    collector_copy_string(summary->departments[3].department, DEPT_MAX_LEN, DEPT_AMBIANCE);
    collector_copy_string(summary->departments[3].category, CATEGORY_MAX_LEN, CAT_AMBIANCE);

    collector_copy_string(summary->departments[4].department, DEPT_MAX_LEN, DEPT_BOOKING);
    collector_copy_string(summary->departments[4].category, CATEGORY_MAX_LEN, CAT_BOOKING_SOCIAL);

    if (list == NULL || list->head == NULL) {
        return;
    }

    curr = list->head;
    while (curr != NULL) {
        const char *sent_label = analyzer_sentiment_label(curr);
        int p_idx = platform_index(curr->platform);
        int d_idx = dept_index(curr->target_dept);
        int is_pos = (strcmp(sent_label, SENTIMENT_POS_LABEL) == 0);
        int is_neg = (strcmp(sent_label, SENTIMENT_NEG_LABEL) == 0);

        summary->total_posts++;
        total_stars += (double)curr->star_rating;
        total_sentiment += curr->raw_sentiment_score;
        if (curr->is_complaint) {
            summary->complaint_count++;
        }

        if (is_pos) {
            summary->positive_count++;
            summary->platforms[p_idx].positive_count++;
        } else if (is_neg) {
            summary->negative_count++;
            summary->platforms[p_idx].negative_count++;
        } else {
            summary->neutral_count++;
            summary->platforms[p_idx].neutral_count++;
        }

        summary->platforms[p_idx].total_posts++;
        platform_star_sum[p_idx] += (double)curr->star_rating;
        if (curr->is_complaint) {
            summary->platforms[p_idx].complaint_count++;
        }

        summary->departments[d_idx].total_posts++;
        dept_star_sum[d_idx] += (double)curr->star_rating;
        if (is_neg) {
            summary->departments[d_idx].negative_count++;
        }
        if (curr->priority_score >= 45.0 || curr->is_complaint) {
            summary->departments[d_idx].urgent_count++;
        }

        if (is_neg || curr->is_complaint || curr->star_rating <= 3) {
            char combined[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 8];
            int any_hit = 0;

            snprintf(combined, sizeof(combined), "%s %s", curr->content, curr->hashtags);
            for (size_t i = 0U; i < catalog_len; i++) {
                if (match_issue_item(combined, &catalog[i])) {
                    double severity = catalog[i].base_weight +
                                      (6.0 - (double)curr->star_rating) * 8.0 +
                                      curr->priority_score * 0.35;
                    issue_counts[i]++;
                    issue_scores[i] += severity;
                    any_hit = 1;
                }
            }

            if (!any_hit) {
                size_t fallback_idx = 1U;
                if (d_idx == 0) fallback_idx = 1U;
                else if (d_idx == 1) fallback_idx = 2U;
                else if (d_idx == 2) fallback_idx = 4U;
                else if (d_idx == 3) fallback_idx = 5U;
                else fallback_idx = 6U;

                issue_counts[fallback_idx]++;
                issue_scores[fallback_idx] += (6.0 - (double)curr->star_rating) * 7.0 +
                                              curr->priority_score * 0.25;
            }
        }

        curr = curr->next;
    }

    if (summary->total_posts > 0) {
        double n = (double)summary->total_posts;
        summary->avg_star_rating = total_stars / n;
        summary->avg_sentiment_score = total_sentiment / n;
        summary->positive_pct = (double)summary->positive_count * 100.0 / n;
        summary->neutral_pct = (double)summary->neutral_count * 100.0 / n;
        summary->negative_pct = (double)summary->negative_count * 100.0 / n;
    }

    for (int p = 0; p < PLATFORM_COUNT; p++) {
        if (summary->platforms[p].total_posts > 0) {
            summary->platforms[p].avg_rating =
                platform_star_sum[p] / (double)summary->platforms[p].total_posts;
        }
    }

    for (int d = 0; d < DEPT_COUNT; d++) {
        if (summary->departments[d].total_posts > 0) {
            summary->departments[d].avg_rating =
                dept_star_sum[d] / (double)summary->departments[d].total_posts;
        }
    }

    {
        int used[8] = {0};
        summary->top_issue_count = 0;
        for (int rank = 0; rank < TOP_ISSUES_MAX; rank++) {
            int best_i = -1;
            double best_s = 0.0;
            for (size_t i = 0U; i < catalog_len; i++) {
                if (!used[i] && issue_counts[i] > 0 && issue_scores[i] > best_s) {
                    best_s = issue_scores[i];
                    best_i = (int)i;
                }
            }
            if (best_i < 0) {
                break;
            }
            used[best_i] = 1;
            collector_copy_string(
                summary->top_issues[summary->top_issue_count].issue,
                ISSUE_TEXT_MAX_LEN,
                catalog[best_i].label
            );
            collector_copy_string(
                summary->top_issues[summary->top_issue_count].category,
                CATEGORY_MAX_LEN,
                catalog[best_i].category
            );
            collector_copy_string(
                summary->top_issues[summary->top_issue_count].target_dept,
                DEPT_MAX_LEN,
                catalog[best_i].target_dept
            );
            summary->top_issues[summary->top_issue_count].mention_count = issue_counts[best_i];
            summary->top_issues[summary->top_issue_count].severity_score = issue_scores[best_i];
            summary->top_issue_count++;
        }
    }
}
