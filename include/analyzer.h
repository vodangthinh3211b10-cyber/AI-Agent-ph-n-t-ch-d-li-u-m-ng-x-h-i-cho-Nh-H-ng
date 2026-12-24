#ifndef ANALYZER_H
#define ANALYZER_H

#include "config.h"

/**
 * Computes normalized sentiment score in [-1.0, +1.0] combining star rating
 * with Vietnamese/English lexical cues in content and hashtags.
 */
double analyzer_compute_sentiment(double star_rating, const char *content, const char *hashtags);

/**
 * Returns "Tích cực", "Trung lập", or "Tiêu cực" for a post.
 */
const char *analyzer_sentiment_label(const SocialPost *post);

/**
 * Aggregates full analytics over the linked list:
 * - Sentiment percentages (% Positive / Neutral / Negative)
 * - Average star rating & average sentiment score
 * - Channel stats (Facebook, Instagram, Telegram)
 * - Department workload stats (5 departments)
 * - Top 3 most urgent operational issues to improve immediately
 */
void analyzer_compute(const ReviewList *list, AnalyticsSummary *summary);

#endif /* ANALYZER_H */
