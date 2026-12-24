#include "config.h"
#include "analyzer.h"
#include "collector.h"
#include "reporter.h"
#include "sorter.h"
#include "web_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static void print_usage(const char *prog) {
    printf("Su dung: %s [--port <cong>] [--csv <file.csv>] [--report <file.json>] [--web <dir>] [--cli-only]\n",
           prog);
}

int main(int argc, char *argv[]) {
    ReviewList list;
    FanpageList fanpages;
    MessageList messages;
    AnalyticsSummary summary;
    ServerContext ctx;
    const char *csv_path = DEFAULT_CSV_PATH;
    const char *fanpages_csv = DEFAULT_FANPAGES_CSV;
    const char *messages_csv = DEFAULT_MESSAGES_CSV;
    const char *report_path = DEFAULT_REPORT_PATH;
    const char *web_root = DEFAULT_WEB_ROOT;
    int port = DEFAULT_PORT;
    int cli_only = 0;
    int loaded_count;
    int fp_loaded;
    int msg_loaded;
    int exit_code = 0;

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p > 0 && p <= 65535) {
                port = p;
            }
        } else if (strcmp(argv[i], "--csv") == 0 && i + 1 < argc) {
            csv_path = argv[++i];
        } else if (strcmp(argv[i], "--report") == 0 && i + 1 < argc) {
            report_path = argv[++i];
        } else if (strcmp(argv[i], "--web") == 0 && i + 1 < argc) {
            web_root = argv[++i];
        } else if (strcmp(argv[i], "--cli-only") == 0) {
            cli_only = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        }
    }

    collector_init_list(&list);
    collector_init_fanpages(&fanpages);
    collector_init_messages(&messages);

    loaded_count = collector_load_csv(&list, csv_path);
    if (loaded_count < 0) {
        fprintf(stderr, "Canh bao: Khong mo duoc file CSV '%s', khoi tao danh sach rong.\n",
                csv_path);
    } else {
        printf("Da tai thanh cong %d danh gia tu '%s'.\n", loaded_count, csv_path);
    }

    fp_loaded = collector_load_fanpages_csv(&fanpages, fanpages_csv);
    if (fp_loaded <= 0) {
        collector_seed_default_fanpages(&fanpages);
        collector_save_fanpages_csv(&fanpages, fanpages_csv);
    }

    msg_loaded = collector_load_messages_csv(&messages, messages_csv);
    if (msg_loaded < 0) {
        collector_seed_default_messages(&messages, &fanpages);
        collector_save_messages_csv(&messages, messages_csv);
    }

    sorter_process_list(&list);
    analyzer_compute(&list, &summary);
    if (!reporter_write_json_file(&list, &summary, report_path)) {
        fprintf(stderr, "Canh bao: Khong ghi duoc file bao cao '%s'.\n", report_path);
    }
    reporter_print_terminal(&list, &summary);

    if (!cli_only) {
        ctx.list = &list;
        ctx.fanpages = &fanpages;
        ctx.messages = &messages;
        ctx.summary = &summary;
        ctx.host = DEFAULT_HOST;
        ctx.port = port;
        ctx.csv_path = csv_path;
        ctx.fanpages_csv_path = fanpages_csv;
        ctx.messages_csv_path = messages_csv;
        ctx.report_path = report_path;
        ctx.web_root = web_root;

        exit_code = web_server_run(&ctx);
    }

    collector_free_messages(&messages);
    collector_free_fanpages(&fanpages);
    collector_free_list(&list);
    printf("Da giai phong toan bo bo nho dong (0 memory leak). Tam biet!\n");
    return exit_code;
}
