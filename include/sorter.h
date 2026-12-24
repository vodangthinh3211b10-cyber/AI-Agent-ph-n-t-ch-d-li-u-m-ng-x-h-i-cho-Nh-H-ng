#ifndef SORTER_H
#define SORTER_H

#include "config.h"

/**
 * Classifies topic, assigns target restaurant department, computes sentiment & priority
 * for a single SocialPost node.
 */
void sorter_classify_post(SocialPost *post);

/**
 * Sorts the dynamic linked list in descending order of priority_score
 * (tie-breaking by lower star_rating first, then newer id first).
 */
void sorter_sort_by_priority(ReviewList *list);

/**
 * Classifies all posts in the linked list and sorts them by priority.
 */
void sorter_process_list(ReviewList *list);

/**
 * AI Department Router: analyzes an arbitrary manager/customer query and
 * determines the responsible restaurant department, urgency, and action plan.
 */
void sorter_route_request(const char *query, RouteResult *result);

/**
 * Multi-department detector: flags every department (0..DEPT_COUNT-1) clearly
 * referenced in text/dish_name and fills matched_depts_buf ("Dept A;Dept B").
 * Returns number of matched departments (always >= 1).
 */
int sorter_detect_departments(
    const char *text,
    const char *dish_name,
    int out_dept_flags[DEPT_COUNT],
    char *matched_depts_buf,
    size_t buf_size
);

/**
 * Helper: checks whether haystack contains needle using UTF-8 + Vietnamese
 * case-insensitive / accent-tolerant matching (for unambiguous multi-word phrases).
 */
int sorter_text_contains_keyword(const char *haystack, const char *needle);

/**
 * Helper: checks whether haystack contains needle using exact-diacritic
 * UTF-8 case-insensitive whole-word matching (distinguishes nguội/người, đắt/đặt, gián/gian).
 */
int sorter_text_contains_exact(const char *haystack, const char *needle);

#endif /* SORTER_H */
