#ifndef REPORTER_H
#define REPORTER_H

#include "config.h"

void reporter_print_terminal(const ReviewList *list, const AnalyticsSummary *summary);

char *reporter_build_state_json(const ReviewList *list, const AnalyticsSummary *summary);
char *reporter_build_route_json(const RouteResult *route);
char *reporter_build_mutation_json(
    const char *status_text,
    const SocialPost *affected_post,
    const ReviewList *list,
    const AnalyticsSummary *summary
);
char *reporter_build_error_json(const char *error_message);

char *reporter_build_fanpages_json(const FanpageList *pages, int include_secrets_masked);
char *reporter_build_messages_json(
    const MessageList *msgs,
    const FanpageList *pages,
    int filter_fanpage_id,
    const char *filter_sender_id
);
char *reporter_build_message_created_json(
    const char *status_text,
    const DirectMessage *msg,
    int facebook_api_sent,
    const char *api_note
);

int reporter_write_json_file(
    const ReviewList *list,
    const AnalyticsSummary *summary,
    const char *filepath
);

#endif /* REPORTER_H */
