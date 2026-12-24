#include "sorter.h"
#include "analyzer.h"
#include "collector.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t decode_utf8_next(const unsigned char **ptr) {
    const unsigned char *s = *ptr;
    uint32_t cp = 0U;

    if (s[0] < 0x80U) {
        cp = s[0];
        *ptr = s + 1;
        return cp;
    }
    if ((s[0] & 0xE0U) == 0xC0U && (s[1] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(s[0] & 0x1FU) << 6) | (uint32_t)(s[1] & 0x3FU);
        *ptr = s + 2;
        return cp;
    }
    if ((s[0] & 0xF0U) == 0xE0U &&
        (s[1] & 0xC0U) == 0x80U &&
        (s[2] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(s[0] & 0x0FU) << 12) |
             ((uint32_t)(s[1] & 0x3FU) << 6) |
             (uint32_t)(s[2] & 0x3FU);
        *ptr = s + 3;
        return cp;
    }
    if ((s[0] & 0xF8U) == 0xF0U &&
        (s[1] & 0xC0U) == 0x80U &&
        (s[2] & 0xC0U) == 0x80U &&
        (s[3] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(s[0] & 0x07U) << 18) |
             ((uint32_t)(s[1] & 0x3FU) << 12) |
             ((uint32_t)(s[2] & 0x3FU) << 6) |
             (uint32_t)(s[3] & 0x3FU);
        *ptr = s + 4;
        return cp;
    }

    *ptr = s + 1;
    return (uint32_t)s[0];
}

static uint32_t lower_unicode_cp(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') {
        return cp + ('a' - 'A');
    }
    /* Latin-1 Supplement uppercase: À-Ö (0xC0-0xD6), Ø-Þ (0xD8-0xDE) */
    if ((cp >= 0x00C0U && cp <= 0x00D6U) || (cp >= 0x00D8U && cp <= 0x00DEU)) {
        return cp + 0x20U;
    }
    /* Latin Extended-A/B Vietnamese uppercase pairs: Ă, Đ, Ĩ, Ũ, Ơ, Ư */
    if (cp == 0x0102U || cp == 0x0110U || cp == 0x0128U ||
        cp == 0x0168U || cp == 0x01A0U || cp == 0x01AFU) {
        return cp + 1U;
    }
    /* Vietnamese Extended Additional block (0x1EA0..0x1EF8: even = Upper, odd = Lower) */
    if (cp >= 0x1EA0U && cp <= 0x1EF8U && (cp % 2U == 0U)) {
        return cp + 1U;
    }
    return cp;
}

static int is_word_sep_cp(uint32_t cp) {
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
        (cp >= '0' && cp <= '9') || cp >= 0x00C0U) {
        return 0;
    }
    return 1;
}

static size_t decode_to_lower_cps(const char *src, uint32_t *out, size_t max_len) {
    const unsigned char *p;
    size_t len = 0U;
    int prev_space = 1;

    if (src == NULL || out == NULL || max_len == 0U) {
        return 0U;
    }
    p = (const unsigned char *)src;
    while (*p != '\0' && len < max_len) {
        uint32_t cp = lower_unicode_cp(decode_utf8_next(&p));
        if (is_word_sep_cp(cp)) {
            if (!prev_space) {
                out[len++] = ' ';
                prev_space = 1;
            }
        } else {
            out[len++] = cp;
            prev_space = 0;
        }
    }
    if (len > 0U && out[len - 1U] == ' ') {
        len--;
    }
    return len;
}

int sorter_text_contains_exact(const char *haystack, const char *needle) {
    uint32_t hay_cp[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 8];
    uint32_t ned_cp[128];
    size_t hay_len;
    size_t ned_len;

    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return 0;
    }
    hay_len = decode_to_lower_cps(haystack, hay_cp, sizeof(hay_cp) / sizeof(hay_cp[0]));
    ned_len = decode_to_lower_cps(needle, ned_cp, sizeof(ned_cp) / sizeof(ned_cp[0]));
    if (ned_len == 0U || hay_len < ned_len) {
        return 0;
    }

    for (size_t i = 0U; i + ned_len <= hay_len; i++) {
        int left_ok = (i == 0U || hay_cp[i - 1U] == ' ');
        int right_ok = (i + ned_len == hay_len || hay_cp[i + ned_len] == ' ');
        if (left_ok && right_ok) {
            size_t j = 0U;
            while (j < ned_len && hay_cp[i + j] == ned_cp[j]) {
                j++;
            }
            if (j == ned_len) {
                return 1;
            }
        }
    }
    return 0;
}

static char fold_codepoint_to_ascii(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') {
        return (char)(cp + ('a' - 'A'));
    }
    if (cp < 0x80U) {
        return (char)cp;
    }

    switch (cp) {
        case 0x00C0U: case 0x00C1U: case 0x00C2U: case 0x00C3U:
        case 0x00E0U: case 0x00E1U: case 0x00E2U: case 0x00E3U:
        case 0x0102U: case 0x0103U:
        case 0x1EA0U: case 0x1EA1U: case 0x1EA2U: case 0x1EA3U:
        case 0x1EA4U: case 0x1EA5U: case 0x1EA6U: case 0x1EA7U:
        case 0x1EA8U: case 0x1EA9U: case 0x1EAAU: case 0x1EABU:
        case 0x1EACU: case 0x1EADU: case 0x1EAEU: case 0x1EAFU:
        case 0x1EB0U: case 0x1EB1U: case 0x1EB2U: case 0x1EB3U:
        case 0x1EB4U: case 0x1EB5U: case 0x1EB6U: case 0x1EB7U:
            return 'a';

        case 0x0110U: case 0x0111U:
            return 'd';

        case 0x00C8U: case 0x00C9U: case 0x00CAU:
        case 0x00E8U: case 0x00E9U: case 0x00EAU:
        case 0x1EB8U: case 0x1EB9U: case 0x1EBAU: case 0x1EBBU:
        case 0x1EBCU: case 0x1EBDU: case 0x1EBEU: case 0x1EBFU:
        case 0x1EC0U: case 0x1EC1U: case 0x1EC2U: case 0x1EC3U:
        case 0x1EC4U: case 0x1EC5U: case 0x1EC6U: case 0x1EC7U:
            return 'e';

        case 0x00CCU: case 0x00CDU: case 0x00ECU: case 0x00EDU:
        case 0x0128U: case 0x0129U:
        case 0x1EC8U: case 0x1EC9U: case 0x1ECAU: case 0x1ECBU:
            return 'i';

        case 0x00D2U: case 0x00D3U: case 0x00D4U: case 0x00D5U:
        case 0x00F2U: case 0x00F3U: case 0x00F4U: case 0x00F5U:
        case 0x01A0U: case 0x01A1U:
        case 0x1ECCU: case 0x1ECDU: case 0x1ECEU: case 0x1ECFU:
        case 0x1ED0U: case 0x1ED1U: case 0x1ED2U: case 0x1ED3U:
        case 0x1ED4U: case 0x1ED5U: case 0x1ED6U: case 0x1ED7U:
        case 0x1ED8U: case 0x1ED9U: case 0x1EDAU: case 0x1EDBU:
        case 0x1EDCU: case 0x1EDDU: case 0x1EDEU: case 0x1EDFU:
        case 0x1EE0U: case 0x1EE1U: case 0x1EE2U: case 0x1EE3U:
            return 'o';

        case 0x00D9U: case 0x00DAU: case 0x00F9U: case 0x00FAU:
        case 0x0168U: case 0x0169U: case 0x01AFU: case 0x01B0U:
        case 0x1EE4U: case 0x1EE5U: case 0x1EE6U: case 0x1EE7U:
        case 0x1EE8U: case 0x1EE9U: case 0x1EEAU: case 0x1EEBU:
        case 0x1EECU: case 0x1EEDU: case 0x1EEEU: case 0x1EEFU:
        case 0x1EF0U: case 0x1EF1U:
            return 'u';

        case 0x00DDU: case 0x00FDU:
        case 0x1EF2U: case 0x1EF3U: case 0x1EF4U: case 0x1EF5U:
        case 0x1EF6U: case 0x1EF7U: case 0x1EF8U: case 0x1EF9U:
            return 'y';

        default:
            return ' ';
    }
}

static void fold_text_ascii(const char *src, char *dst, size_t dst_size) {
    const unsigned char *p;
    size_t out = 0U;
    int prev_space = 1;

    if (dst == NULL || dst_size == 0U) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    p = (const unsigned char *)src;
    while (*p != '\0' && out + 1U < dst_size) {
        uint32_t cp = decode_utf8_next(&p);
        char ch = fold_codepoint_to_ascii(cp);
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            dst[out++] = ch;
            prev_space = 0;
        } else {
            if (!prev_space) {
                dst[out++] = ' ';
                prev_space = 1;
            }
        }
    }
    if (out > 0U && dst[out - 1U] == ' ') {
        out--;
    }
    dst[out] = '\0';
}

int sorter_text_contains_keyword(const char *haystack, const char *needle) {
    char folded_hay[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 8];
    char folded_needle[128];
    char padded_hay[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 12];
    char padded_needle[136];

    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return 0;
    }

    fold_text_ascii(haystack, folded_hay, sizeof(folded_hay));
    fold_text_ascii(needle, folded_needle, sizeof(folded_needle));
    if (folded_hay[0] == '\0' || folded_needle[0] == '\0') {
        return 0;
    }

    snprintf(padded_hay, sizeof(padded_hay), " %s ", folded_hay);
    snprintf(padded_needle, sizeof(padded_needle), " %s ", folded_needle);
    if (strstr(padded_hay, padded_needle) != NULL) {
        return 1;
    }

    if (strlen(folded_needle) >= 6U && strstr(folded_hay, folded_needle) != NULL) {
        return 1;
    }

    return 0;
}

typedef struct KeywordRule {
    const char *phrase;
    double weight;
    int exact_utf8; /* 1 = exact diacritics required (distinguishes nguội/người, đắt/đặt, gián/gian) */
} KeywordRule;

static int match_rule(const char *text, const KeywordRule *rule) {
    if (rule->exact_utf8) {
        return sorter_text_contains_exact(text, rule->phrase);
    }
    return sorter_text_contains_keyword(text, rule->phrase);
}

static double score_keyword_list(
    const char *combined_text,
    const KeywordRule *rules,
    size_t rule_count,
    char *matched_buf,
    size_t matched_size
) {
    double score = 0.0;
    for (size_t i = 0U; i < rule_count; i++) {
        if (match_rule(combined_text, &rules[i])) {
            score += rules[i].weight;
            if (matched_buf != NULL && matched_size > 0U) {
                size_t cur_len = strlen(matched_buf);
                if (cur_len + strlen(rules[i].phrase) + 4U < matched_size) {
                    if (cur_len > 0U) {
                        strcat(matched_buf, ", ");
                    }
                    strcat(matched_buf, rules[i].phrase);
                }
            }
        }
    }
    return score;
}

static void evaluate_department_scores(
    const char *text,
    double out_scores[DEPT_COUNT],
    char matched_per_dept[DEPT_COUNT][256]
) {
    static const KeywordRule food_rules[] = {
        {"mon an", 2.6, 0}, {"do an", 2.6, 0}, {"pizza", 2.4, 0}, {"banh my", 2.4, 0},
        {"banh mi", 2.4, 0}, {"bo xao", 2.4, 0}, {"salad", 2.2, 0}, {"nuoc uong", 2.0, 0},
        {"lẩu", 3.4, 1}, {"mon lau", 3.8, 0}, {"hai san", 2.2, 0}, {"burger", 2.2, 0},
        {"nguội", 4.0, 1}, {"bi nguoi", 4.4, 0}, {"mon nguoi", 4.4, 0}, {"nguoi ngat", 4.6, 0},
        {"mặn", 3.4, 1}, {"qua man", 4.0, 0}, {"hoi man", 3.2, 0}, {"nhạt", 3.0, 1}, {"vi nhat", 3.0, 0},
        {"còn sống", 3.8, 1}, {"sống", 2.8, 1}, {"chua chin", 3.6, 0}, {"cháy", 3.0, 1}, {"khet", 3.2, 0},
        {"cứng", 2.8, 1}, {"hoi cung", 2.8, 0}, {"ngon", 2.2, 0}, {"hao hang", 2.0, 0},
        {"gion", 1.8, 0}, {"ngo doc", 5.5, 0}, {"dau bung", 5.2, 0},
        {"tóc", 4.5, 1}, {"soi toc", 4.5, 0}, {"ruồi", 4.8, 1}, {"con ruoi", 4.8, 0},
        {"gián", 4.8, 1}, {"con gian", 4.8, 0}, {"oi thiu", 5.0, 0},
        {"ve sinh thuc pham", 4.6, 0}, {"hop ve sinh", 3.6, 0}, {"attp", 4.6, 0},
        {"an toan thuc pham", 4.6, 0}, {"thuc pham", 3.6, 0}, {"khau vi", 2.6, 0},
        {"bep", 3.2, 0}, {"che bien", 3.0, 0}, {"dam vi", 2.2, 0}, {"cold food", 3.5, 0},
        {"ngo chien", 2.6, 0}, {"khoai chien", 2.6, 0}, {"banh bao chien", 2.6, 0}, {"khai vi", 2.4, 0},
        {"sup cua", 2.8, 0}, {"sup ca hoi", 2.8, 0}, {"sup hai san", 2.8, 0}, {"sup ga", 2.8, 0},
        {"sup luon", 2.8, 0}, {"sup rau", 2.6, 0}, {"súp", 2.6, 1},
        {"rau bo khai", 2.8, 0}, {"rau don", 2.8, 0}, {"rau ron", 2.8, 0}, {"rau bi", 2.6, 0},
        {"rau muong", 2.6, 0}, {"mung toi", 2.6, 0}, {"rau lang", 2.6, 0}, {"su su", 2.6, 0},
        {"nom ngo sen", 3.0, 0}, {"nom sua", 2.8, 0}, {"nom dua ca", 2.8, 0}, {"nom rau", 2.6, 0},
        {"hoa chuoi", 2.6, 0}, {"nộm", 2.8, 1}, {"salat", 2.4, 0}, {"ca ngu", 2.4, 0},
        {"ga ta", 3.0, 0}, {"ga den", 3.4, 0}, {"lau ga den", 3.8, 0}, {"ga tan", 3.2, 0},
        {"ngai cuu", 2.8, 0}, {"ga hap", 3.0, 0}, {"la chanh", 2.4, 0}, {"u muoi", 3.0, 0},
        {"ga nuong", 3.0, 0}, {"ga xao", 3.0, 0}, {"mam nhi", 2.6, 0}, {"goi ga", 3.0, 0},
        {"dau hao", 2.4, 0}, {"rang muoi", 2.8, 0}, {"rang gung", 2.8, 0}, {"canh ga", 2.8, 0},
        {"chien mam", 2.8, 0}, {"quay mat ong", 3.0, 0}, {"nam tuoi", 2.4, 0}, {"nam huong", 2.4, 0}
    };

    static const KeywordRule service_rules[] = {
        {"nhan vien", 3.4, 0}, {"phuc vu", 3.6, 0}, {"thai do", 4.0, 0}, {"thai do kem", 4.6, 0},
        {"lo khach", 4.4, 0}, {"chậm", 2.8, 1}, {"phuc vu cham", 4.6, 0}, {"len mon cham", 4.4, 0},
        {"len nuoc cham", 4.4, 0}, {"len nuoc", 3.2, 0}, {"bat cho", 3.8, 0}, {"le me", 3.6, 0},
        {"doi lau", 3.4, 0}, {"cho lau", 3.4, 0}, {"len mon", 2.6, 0},
        {"nhiet tinh", 2.8, 0}, {"than thien", 2.8, 0}, {"chu dao", 2.6, 0},
        {"tho o", 3.8, 0}, {"lanh nhat", 3.8, 0}, {"cau co", 3.8, 0}, {"bat lich su", 4.2, 0},
        {"cskh", 3.2, 0}, {"tiep tan", 2.8, 0}, {"le tan", 2.8, 0},
        {"goi nuoc", 2.8, 0}, {"quen mon", 3.8, 0}, {"sai mon", 3.8, 0},
        {"danh gia", 4.5, 0}, {"review", 3.8, 0}, {"gop y", 3.8, 0}, {"feedback", 3.8, 0},
        {"service", 2.5, 0}, {"staff", 2.5, 0}, {"waiter", 2.5, 0}
    };

    static const KeywordRule pricing_rules[] = {
        {"gia ca", 3.4, 0}, {"gia cao", 3.4, 0}, {"gia tien", 3.4, 0}, {"sai gia", 4.5, 0},
        {"bang gia", 3.4, 0}, {"muc gia", 3.2, 0}, {"gia mon", 3.2, 0},
        {"đắt", 3.2, 1}, {"dat do", 3.4, 0}, {"mắc", 3.0, 1}, {"hoi mac", 3.2, 0},
        {"hoa don", 4.4, 0}, {"tinh tien", 3.8, 0}, {"tinh nham", 4.8, 0}, {"tinh sai", 4.8, 0},
        {"tinh du", 4.5, 0}, {"sai bill", 4.6, 0}, {"bill", 3.6, 0}, {"thu ngan", 4.2, 0},
        {"thanh toan", 3.6, 0}, {"hoan tien", 4.4, 0}, {"khuyen mai", 2.8, 0},
        {"voucher", 2.8, 0}, {"giam gia", 2.6, 0}, {"phu thu", 3.6, 0},
        {"khieu nai hoa don", 5.2, 0}, {"price", 2.8, 0}, {"expensive", 3.0, 0}
    };

    static const KeywordRule ambiance_rules[] = {
        {"khong gian", 3.6, 0}, {"view", 2.6, 0}, {"may lanh", 4.2, 0}, {"dieu hoa", 4.2, 0},
        {"nóng", 2.6, 1}, {"nong buc", 3.4, 0}, {"oi buc", 3.4, 0},
        {"ồn", 3.0, 1}, {"on ao", 3.6, 0}, {"am thanh", 2.8, 0},
        {"ban ghe", 3.4, 0}, {"ban ban", 4.0, 0}, {"bàn bẩn", 4.4, 1},
        {"toilet", 4.2, 0}, {"nha ve sinh", 4.8, 0}, {"wc", 4.0, 0},
        {"bẩn", 3.8, 1}, {"dơ", 3.8, 1}, {"co mui", 4.2, 0}, {"mui hoi", 4.4, 0},
        {"do xe", 3.4, 0}, {"gui xe", 3.4, 0}, {"bai xe", 3.4, 0},
        {"anh sang", 2.4, 0}, {"am cung", 2.8, 0},
        {"cua so", 2.2, 0}, {"ambiance", 2.8, 0}, {"parking", 3.2, 0}
    };

    static const KeywordRule booking_rules[] = {
        {"dat ban", 4.5, 0}, {"sai lich", 4.5, 0}, {"book", 3.2, 0}, {"booking", 3.5, 0}, {"giu cho", 3.8, 0},
        {"xep cho", 3.5, 0}, {"giao hang", 4.2, 0}, {"giao cham", 4.4, 0}, {"ship", 3.6, 0}, {"delivery", 3.6, 0},
        {"grab", 2.6, 0}, {"shopeefood", 2.6, 0}, {"check in", 3.4, 0}, {"checkin", 3.4, 0},
        {"instagram dm", 3.6, 0}, {"fanpage", 3.2, 0}, {"truyen thong", 3.2, 0},
        {"cham phan hoi", 4.0, 0}, {"phan hoi tin nhan", 4.2, 0},
        {"sinh nhat", 3.0, 0}, {"ban tiec", 3.0, 0}, {"dat cho", 4.0, 0},
        {"giao tre", 4.2, 0}, {"nham don", 4.2, 0}, {"thieu mon giao", 4.2, 0},
        {"chup anh", 2.2, 0}, {"viral", 2.5, 0}
    };

    for (int i = 0; i < DEPT_COUNT; i++) {
        out_scores[i] = 0.0;
        matched_per_dept[i][0] = '\0';
    }

    out_scores[0] = score_keyword_list(
        text, food_rules, sizeof(food_rules) / sizeof(food_rules[0]),
        matched_per_dept[0], sizeof(matched_per_dept[0])
    );
    out_scores[1] = score_keyword_list(
        text, service_rules, sizeof(service_rules) / sizeof(service_rules[0]),
        matched_per_dept[1], sizeof(matched_per_dept[1])
    );
    out_scores[2] = score_keyword_list(
        text, pricing_rules, sizeof(pricing_rules) / sizeof(pricing_rules[0]),
        matched_per_dept[2], sizeof(matched_per_dept[2])
    );
    out_scores[3] = score_keyword_list(
        text, ambiance_rules, sizeof(ambiance_rules) / sizeof(ambiance_rules[0]),
        matched_per_dept[3], sizeof(matched_per_dept[3])
    );
    out_scores[4] = score_keyword_list(
        text, booking_rules, sizeof(booking_rules) / sizeof(booking_rules[0]),
        matched_per_dept[4], sizeof(matched_per_dept[4])
    );
}

static int dept_index_from_scores(const double scores[DEPT_COUNT], const char *post_type) {
    int best_idx = 0;
    double best_score = scores[0];

    for (int i = 1; i < DEPT_COUNT; i++) {
        if (scores[i] > best_score) {
            best_score = scores[i];
            best_idx = i;
        }
    }

    if (best_score <= 0.01) {
        if (post_type != NULL && strstr(post_type, "Check-in") != NULL) {
            return 4;
        }
        return 0;
    }
    return best_idx;
}

static void assign_dept_names(int dept_idx, char *out_cat, size_t cat_sz, char *out_dept, size_t dept_sz) {
    switch (dept_idx) {
        case 0:
            collector_copy_string(out_cat, cat_sz, CAT_FOOD_QUALITY);
            collector_copy_string(out_dept, dept_sz, DEPT_KITCHEN);
            break;
        case 1:
            collector_copy_string(out_cat, cat_sz, CAT_STAFF_SERVICE);
            collector_copy_string(out_dept, dept_sz, DEPT_SERVICE);
            break;
        case 2:
            collector_copy_string(out_cat, cat_sz, CAT_PRICING);
            collector_copy_string(out_dept, dept_sz, DEPT_FINANCE);
            break;
        case 3:
            collector_copy_string(out_cat, cat_sz, CAT_AMBIANCE);
            collector_copy_string(out_dept, dept_sz, DEPT_AMBIANCE);
            break;
        default:
            collector_copy_string(out_cat, cat_sz, CAT_BOOKING_SOCIAL);
            collector_copy_string(out_dept, dept_sz, DEPT_BOOKING);
            break;
    }
}

static double compute_urgent_keyword_boost(const char *text, int *is_urgent_flag) {
    static const KeywordRule urgent_rules[] = {
        {"ngo doc", 32.0, 0}, {"dau bung", 30.0, 0},
        {"tóc", 24.0, 1}, {"soi toc", 24.0, 0},
        {"ruồi", 26.0, 1}, {"con ruoi", 26.0, 0},
        {"gián", 26.0, 1}, {"con gian", 26.0, 0},
        {"oi thiu", 28.0, 0}, {"khieu nai", 18.0, 0}, {"hoan tien", 20.0, 0},
        {"tinh nham", 18.0, 0}, {"sai bill", 16.0, 0}, {"tinh du", 15.0, 0},
        {"thai do te", 18.0, 0}, {"bat lich su", 18.0, 0},
        {"nguội", 14.0, 1}, {"bi nguoi", 14.0, 0}, {"nguoi ngat", 16.0, 0},
        {"qua cham", 14.0, 0}, {"cham chap", 15.0, 0}, {"le me", 16.0, 0},
        {"doi lau", 13.0, 0}, {"cho lau", 13.0, 0}, {"bat cho", 15.0, 0}, {"qua lau", 14.0, 0},
        {"khong ngon", 14.0, 0}, {"do te", 18.0, 0}, {"te hai", 18.0, 0},
        {"cuc suc", 18.0, 0}, {"khong quay lai", 16.0, 0},
        {"khan cap", 22.0, 0}, {"that vong", 12.0, 0}, {"tay chay", 22.0, 0}
    };
    double boost = 0.0;
    size_t count = sizeof(urgent_rules) / sizeof(urgent_rules[0]);

    *is_urgent_flag = 0;
    for (size_t i = 0U; i < count; i++) {
        if (match_rule(text, &urgent_rules[i])) {
            boost += urgent_rules[i].weight;
            *is_urgent_flag = 1;
        }
    }
    if (boost > 38.0) {
        boost = 38.0;
    }
    return boost;
}

int sorter_detect_departments(
    const char *text,
    const char *dish_name,
    int out_dept_flags[DEPT_COUNT],
    char *matched_depts_buf,
    size_t buf_size
) {
    static const char *dept_names[DEPT_COUNT] = {
        DEPT_KITCHEN, DEPT_SERVICE, DEPT_FINANCE, DEPT_AMBIANCE, DEPT_BOOKING
    };
    double scores[DEPT_COUNT];
    char matched[DEPT_COUNT][256];
    char combined[CONTENT_MAX_LEN + 128];
    int primary;
    int count = 0;

    if (out_dept_flags != NULL) {
        for (int i = 0; i < DEPT_COUNT; i++) out_dept_flags[i] = 0;
    }
    if (matched_depts_buf != NULL && buf_size > 0U) {
        matched_depts_buf[0] = '\0';
    }

    /* Detect departments from review content first so specifying dish_name on a pure service/ambiance complaint never falsely penalizes Kitchen */
    evaluate_department_scores(text != NULL ? text : "", scores, matched);
    {
        double sum_sc = 0.0;
        for (int i = 0; i < DEPT_COUNT; i++) sum_sc += scores[i];
        if (sum_sc <= 0.01 && dish_name != NULL && dish_name[0] != '\0') {
            snprintf(combined, sizeof(combined), "%s %s",
                     text != NULL ? text : "", dish_name);
            evaluate_department_scores(combined, scores, matched);
        }
    }
    primary = dept_index_from_scores(scores, NULL);

    for (int i = 0; i < DEPT_COUNT; i++) {
        int hit = (i == primary) || (scores[i] >= 2.8);
        if (hit) {
            if (out_dept_flags != NULL) out_dept_flags[i] = 1;
            count++;
            if (matched_depts_buf != NULL && buf_size > 0U) {
                size_t cur = strlen(matched_depts_buf);
                snprintf(matched_depts_buf + cur, buf_size - cur, "%s%s",
                         cur > 0U ? ";" : "", dept_names[i]);
            }
        }
    }
    return count;
}

void sorter_classify_post(SocialPost *post) {
    char combined[CONTENT_MAX_LEN + HASHTAGS_MAX_LEN + 128];
    double dept_scores[DEPT_COUNT];
    char matched_per_dept[DEPT_COUNT][256];
    int dept_flags[DEPT_COUNT];
    int dept_idx;
    int urgent_kw = 0;
    double star_urgency;
    double sentiment_penalty;
    double urgent_boost;
    double channel_reach_bonus;

    if (post == NULL) {
        return;
    }

    snprintf(combined, sizeof(combined), "%s %s %s",
             post->content, post->dish_name, post->hashtags);
    post->raw_sentiment_score = analyzer_compute_sentiment(
        post->star_rating,
        post->content,
        post->hashtags
    );

    evaluate_department_scores(combined, dept_scores, matched_per_dept);
    dept_idx = dept_index_from_scores(dept_scores, post->post_type);
    assign_dept_names(
        dept_idx,
        post->category,
        sizeof(post->category),
        post->target_dept,
        sizeof(post->target_dept)
    );
    sorter_detect_departments(post->content, post->dish_name, dept_flags,
                              post->matched_depts, sizeof(post->matched_depts));

    urgent_boost = compute_urgent_keyword_boost(combined, &urgent_kw);

    post->is_complaint = (post->star_rating <= 2.5 ||
                          post->raw_sentiment_score <= -0.22 ||
                          urgent_kw != 0) ? 1 : 0;
    post->is_urgent = (post->is_complaint || post->star_rating <= 3.0) ? 1 : 0;

    if (post->star_rating <= 1.5) {
        star_urgency = 55.0;
    } else if (post->star_rating <= 2.5) {
        star_urgency = 40.0;
    } else if (post->star_rating <= 3.5) {
        star_urgency = 20.0;
    } else if (post->star_rating < 4.5) {
        star_urgency = 6.0;
    } else {
        star_urgency = 0.0;
    }

    sentiment_penalty = (post->raw_sentiment_score < 0.0)
        ? (-post->raw_sentiment_score * 22.0)
        : 0.0;

    channel_reach_bonus = 0.0;
    if (post->is_complaint) {
        if (strcmp(post->platform, PLATFORM_INSTAGRAM) == 0) {
            channel_reach_bonus = 4.0;
        } else if (strcmp(post->platform, PLATFORM_FACEBOOK) == 0) {
            channel_reach_bonus = 3.0;
        } else {
            channel_reach_bonus = 2.0;
        }
    }

    post->priority_score = star_urgency + sentiment_penalty +
                           (post->is_complaint ? 12.0 : 0.0) +
                           urgent_boost + channel_reach_bonus;

    if (post->priority_score > 100.0) {
        post->priority_score = 100.0;
    }
    if (post->priority_score < 0.0) {
        post->priority_score = 0.0;
    }
}

static int compare_posts_priority(const SocialPost *a, const SocialPost *b) {
    if (a->priority_score > b->priority_score + 0.001) {
        return -1;
    }
    if (a->priority_score < b->priority_score - 0.001) {
        return 1;
    }
    if (a->star_rating < b->star_rating) {
        return -1;
    }
    if (a->star_rating > b->star_rating) {
        return 1;
    }
    if (a->id > b->id) {
        return -1;
    }
    if (a->id < b->id) {
        return 1;
    }
    return 0;
}

static void split_linked_list(SocialPost *source, SocialPost **front_ref, SocialPost **back_ref) {
    SocialPost *slow = source;
    SocialPost *fast = source->next;

    while (fast != NULL) {
        fast = fast->next;
        if (fast != NULL) {
            slow = slow->next;
            fast = fast->next;
        }
    }

    *front_ref = source;
    *back_ref = slow->next;
    slow->next = NULL;
}

static SocialPost *merge_sorted_lists(SocialPost *a, SocialPost *b) {
    SocialPost dummy;
    SocialPost *tail = &dummy;
    dummy.next = NULL;

    while (a != NULL && b != NULL) {
        if (compare_posts_priority(a, b) <= 0) {
            tail->next = a;
            a = a->next;
        } else {
            tail->next = b;
            b = b->next;
        }
        tail = tail->next;
    }
    tail->next = (a != NULL) ? a : b;
    return dummy.next;
}

static void merge_sort_nodes(SocialPost **head_ref) {
    SocialPost *head = *head_ref;
    SocialPost *a = NULL;
    SocialPost *b = NULL;

    if (head == NULL || head->next == NULL) {
        return;
    }
    split_linked_list(head, &a, &b);
    merge_sort_nodes(&a);
    merge_sort_nodes(&b);
    *head_ref = merge_sorted_lists(a, b);
}

void sorter_sort_by_priority(ReviewList *list) {
    if (list == NULL || list->head == NULL) {
        return;
    }
    merge_sort_nodes(&list->head);
}

void sorter_process_list(ReviewList *list) {
    SocialPost *curr;

    if (list == NULL) {
        return;
    }
    curr = list->head;
    while (curr != NULL) {
        sorter_classify_post(curr);
        curr = curr->next;
    }
    sorter_sort_by_priority(list);
}

void sorter_route_request(const char *query, RouteResult *result) {
    char clean_query[CONTENT_MAX_LEN];
    double dept_scores[DEPT_COUNT];
    char matched_per_dept[DEPT_COUNT][256];
    int dept_idx;
    int urgent_flag = 0;
    double urgent_boost;
    double total_score = 0.0;
    double conf;

    if (result == NULL) {
        return;
    }
    memset(result, 0, sizeof(*result));
    collector_sanitize_text(query, clean_query, sizeof(clean_query));
    collector_copy_string(result->query, sizeof(result->query), clean_query);

    if (clean_query[0] == '\0') {
        assign_dept_names(1, result->category, sizeof(result->category),
                          result->target_dept, sizeof(result->target_dept));
        collector_copy_string(result->urgency, sizeof(result->urgency), "Bình thường");
        result->confidence = 0.50;
        collector_copy_string(result->matched_keywords, sizeof(result->matched_keywords), "(trống)");
        collector_copy_string(result->reason, sizeof(result->reason),
                              "Chưa có nội dung cụ thể, mặc định chuyển tiếp bộ phận CSKH tiếp nhận.");
        collector_copy_string(result->action_plan, sizeof(result->action_plan),
                              "Liên hệ lại khách hàng để làm rõ nhu cầu chi tiết.");
        return;
    }

    evaluate_department_scores(clean_query, dept_scores, matched_per_dept);
    dept_idx = dept_index_from_scores(dept_scores, NULL);

    for (int i = 0; i < DEPT_COUNT; i++) {
        total_score += dept_scores[i];
    }

    if (dept_scores[dept_idx] <= 0.01) {
        dept_idx = 1;
    }

    assign_dept_names(
        dept_idx,
        result->category,
        sizeof(result->category),
        result->target_dept,
        sizeof(result->target_dept)
    );

    if (matched_per_dept[dept_idx][0] != '\0') {
        collector_copy_string(
            result->matched_keywords,
            sizeof(result->matched_keywords),
            matched_per_dept[dept_idx]
        );
    } else {
        collector_copy_string(
            result->matched_keywords,
            sizeof(result->matched_keywords),
            "ngữ cảnh tổng quát"
        );
    }

    urgent_boost = compute_urgent_keyword_boost(clean_query, &urgent_flag);
    if (urgent_boost >= 20.0 ||
        sorter_text_contains_keyword(clean_query, "ngo doc") ||
        sorter_text_contains_keyword(clean_query, "dau bung") ||
        sorter_text_contains_exact(clean_query, "tóc") ||
        sorter_text_contains_exact(clean_query, "ruồi") ||
        sorter_text_contains_exact(clean_query, "gián")) {
        collector_copy_string(result->urgency, sizeof(result->urgency), "Khẩn cấp");
    } else if (urgent_flag ||
               sorter_text_contains_keyword(clean_query, "khieu nai") ||
               sorter_text_contains_exact(clean_query, "nguội") ||
               sorter_text_contains_keyword(clean_query, "bi nguoi") ||
               sorter_text_contains_exact(clean_query, "chậm") ||
               sorter_text_contains_keyword(clean_query, "hong") ||
               sorter_text_contains_keyword(clean_query, "giao tre")) {
        collector_copy_string(result->urgency, sizeof(result->urgency), "Ưu tiên cao");
    } else {
        collector_copy_string(result->urgency, sizeof(result->urgency), "Bình thường");
    }

    if (total_score > 0.0) {
        conf = 0.68 + 0.30 * (dept_scores[dept_idx] / (total_score + 1.5));
        if (conf > 0.98) {
            conf = 0.98;
        }
    } else {
        conf = 0.62;
    }
    result->confidence = conf;

    switch (dept_idx) {
        case 0:
            snprintf(
                result->reason, sizeof(result->reason),
                "Hệ thống phát hiện từ khóa liên quan trực tiếp đến món ăn, nhiệt độ, khẩu vị hoặc an toàn vệ sinh (%s) -> Chuyển tới %s.",
                result->matched_keywords, result->target_dept
            );
            collector_copy_string(
                result->action_plan, sizeof(result->action_plan),
                "Bếp trưởng kiểm tra ngay lô chế biến / nhiệt độ ra món, đổi món mới miễn phí và rà soát quy trình VSATTP."
            );
            break;
        case 1:
            snprintf(
                result->reason, sizeof(result->reason),
                "Hệ thống nhận diện yêu cầu liên quan tới thái độ nhân viên, tốc độ lên món hoặc chăm sóc khách hàng (%s) -> Chuyển tới %s.",
                result->matched_keywords, result->target_dept
            );
            collector_copy_string(
                result->action_plan, sizeof(result->action_plan),
                "Quản lý ca trực tiếp xin lỗi khách, điều phối thêm nhân sự phục vụ khu vực bàn và phản hồi CSKH trong 10 phút."
            );
            break;
        case 2:
            snprintf(
                result->reason, sizeof(result->reason),
                "Hệ thống phát hiện vấn đề về hóa đơn, tính nhầm tiền, khuyến mãi hoặc mức giá (%s) -> Chuyển tới %s.",
                result->matched_keywords, result->target_dept
            );
            collector_copy_string(
                result->action_plan, sizeof(result->action_plan),
                "Đối soát ngay bill POS theo mã bàn/đơn hàng, hoàn trả phần chênh lệch (nếu sai sót) và xác nhận lại với khách."
            );
            break;
        case 3:
            snprintf(
                result->reason, sizeof(result->reason),
                "Hệ thống nhận diện phản ánh về điều hòa, độ ồn, vệ sinh bàn ghế hoặc bãi xe (%s) -> Chuyển tới %s.",
                result->matched_keywords, result->target_dept
            );
            collector_copy_string(
                result->action_plan, sizeof(result->action_plan),
                "Tổ vận hành kiểm tra nhiệt độ máy lạnh/âm lượng khu vực ngay lập tức hoặc sắp xếp chuyển bàn yên tĩnh hơn cho khách."
            );
            break;
        default:
            snprintf(
                result->reason, sizeof(result->reason),
                "Hệ thống phát hiện nhu cầu đặt bàn, giao hàng online hoặc tương tác truyền thông Facebook/Instagram/Telegram (%s) -> Chuyển tới %s.",
                result->matched_keywords, result->target_dept
            );
            collector_copy_string(
                result->action_plan, sizeof(result->action_plan),
                "Xác nhận giữ bàn / theo dõi đơn giao ngay trên hệ thống, đồng thời phản hồi tin nhắn khách qua Instagram DM / Fanpage."
            );
            break;
    }
}
