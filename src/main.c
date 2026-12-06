#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "netpulse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

static bool stdout_is_tty(void) {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

static void configure_terminal(void) {
#ifdef _WIN32
    (void)SetConsoleOutputCP(CP_UTF8);
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h_out != INVALID_HANDLE_VALUE && h_out != NULL) {
        DWORD mode = 0;
        if (GetConsoleMode(h_out, &mode)) {
            (void)SetConsoleMode(h_out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
#endif
}

int main(int argc, char **argv) {
    np_options_t opts;
    char err_buf[256];
    err_buf[0] = '\0';

    if (np_parse_args(argc, argv, &opts, err_buf, sizeof(err_buf)) != 0) {
        fprintf(stderr, "netpulse-probe: error: %s\n", err_buf);
        return 2;
    }

    if (opts.show_help) {
        np_print_help(stdout);
        return 0;
    }

    if (opts.show_version) {
        np_print_version(stdout);
        return 0;
    }

    configure_terminal();

    if (getenv("NO_COLOR") != NULL) {
        opts.no_color = true;
    }

    FILE *out = stdout;
    bool close_out = false;
    if (opts.out_file[0] != '\0') {
        out = fopen(opts.out_file, "w");
        if (out == NULL) {
            fprintf(stderr, "netpulse-probe: error: failed to open output file '%s'\n",
                    opts.out_file);
            return 1;
        }
        close_out = true;
        opts.no_color = true;
    } else if (!stdout_is_tty()) {
        opts.no_color = true;
    }

    if (np_net_init() != 0) {
        fprintf(stderr, "netpulse-probe: error: failed to initialize network stack\n");
        if (close_out) {
            fclose(out);
        }
        return 1;
    }

    np_target_report_t *reports =
        (np_target_report_t *)calloc(opts.target_count, sizeof(np_target_report_t));
    if (reports == NULL) {
        fprintf(stderr, "netpulse-probe: error: out of memory\n");
        np_net_cleanup();
        if (close_out) {
            fclose(out);
        }
        return 1;
    }

    size_t total_received = 0;
    for (size_t i = 0; i < opts.target_count; ++i) {
        if (np_run_target(&opts.targets[i], &opts, &reports[i]) != 0) {
            fprintf(stderr, "netpulse-probe: error: failed to allocate probe samples\n");
            for (size_t k = 0; k <= i; ++k) {
                np_report_free(&reports[k]);
            }
            free(reports);
            np_net_cleanup();
            if (close_out) {
                fclose(out);
            }
            return 1;
        }
        total_received += reports[i].stats.received;
    }

    int fmt_rc = 0;
    switch (opts.format) {
        case NP_FMT_JSON:
            fmt_rc = np_format_json(out, reports, opts.target_count, &opts);
            break;
        case NP_FMT_CSV:
            fmt_rc = np_format_csv(out, reports, opts.target_count, &opts);
            break;
        case NP_FMT_TABLE:
        default:
            fmt_rc = np_format_table(out, reports, opts.target_count, &opts);
            break;
    }

    for (size_t i = 0; i < opts.target_count; ++i) {
        np_report_free(&reports[i]);
    }
    free(reports);
    np_net_cleanup();

    if (close_out) {
        if (fclose(out) != 0) {
            fprintf(stderr, "netpulse-probe: error: failed closing output file\n");
            return 1;
        }
    }

    if (fmt_rc != 0) {
        fprintf(stderr, "netpulse-probe: error: failed writing output report\n");
        return 1;
    }

    return (total_received > 0) ? 0 : 1;
}
