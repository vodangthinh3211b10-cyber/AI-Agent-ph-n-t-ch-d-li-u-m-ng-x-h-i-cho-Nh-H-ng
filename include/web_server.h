#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "config.h"

typedef struct ServerContext {
    ReviewList *list;
    FanpageList *fanpages;
    MessageList *messages;
    AnalyticsSummary *summary;
    const char *host;
    int port;
    const char *csv_path;
    const char *fanpages_csv_path;
    const char *messages_csv_path;
    const char *report_path;
    const char *web_root;
} ServerContext;

int web_server_run(ServerContext *ctx);

#endif /* WEB_SERVER_H */
