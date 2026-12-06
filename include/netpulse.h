#ifndef NETPULSE_H
#define NETPULSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NP_VERSION "1.0.0"

#define NP_MAX_HOST_LEN 256
#define NP_MAX_PATH_LEN 256
#define NP_MAX_ADDR_LEN 64
#define NP_MAX_ERR_LEN  128
#define NP_MAX_TARGETS  64

#define NP_DEFAULT_PORT        443
#define NP_DEFAULT_HTTP_PORT   80
#define NP_DEFAULT_COUNT       5
#define NP_DEFAULT_INTERVAL_MS 200
#define NP_DEFAULT_TIMEOUT_MS  3000
#define NP_MAX_COUNT           1000

typedef enum {
    NP_FMT_TABLE = 0,
    NP_FMT_JSON  = 1,
    NP_FMT_CSV   = 2
} np_output_format_t;

typedef enum {
    NP_GRADE_A_PLUS = 0,
    NP_GRADE_A      = 1,
    NP_GRADE_B      = 2,
    NP_GRADE_C      = 3,
    NP_GRADE_D      = 4,
    NP_GRADE_F      = 5
} np_grade_t;

typedef struct {
    char raw[NP_MAX_HOST_LEN];
    char host[NP_MAX_HOST_LEN];
    char path[NP_MAX_PATH_LEN];
    uint16_t port;
    bool port_explicit;
} np_target_t;

typedef struct {
    int seq;
    bool success;
    double dns_ms;
    double tcp_ms;
    double http_ttfb_ms;
    int http_status;
    char resolved_ip[NP_MAX_ADDR_LEN];
    char error[NP_MAX_ERR_LEN];
} np_sample_t;

typedef struct {
    size_t sent;
    size_t received;
    size_t lost;
    double loss_pct;
    double min_ms;
    double max_ms;
    double mean_ms;
    double stddev_ms;
    double jitter_ms;
    double p50_ms;
    double p95_ms;
    double p99_ms;
    double dns_avg_ms;
    double http_ttfb_avg_ms;
    double http_ttfb_p95_ms;
    int last_http_status;
    np_grade_t grade;
} np_stats_t;

typedef struct {
    np_target_t target;
    char resolved_ip[NP_MAX_ADDR_LEN];
    np_sample_t *samples;
    size_t sample_count;
    np_stats_t stats;
} np_target_report_t;

typedef struct {
    np_target_t targets[NP_MAX_TARGETS];
    size_t target_count;
    int count;
    int interval_ms;
    int timeout_ms;
    bool http_mode;
    char http_path[NP_MAX_PATH_LEN];
    np_output_format_t format;
    bool ascii_sparkline;
    bool no_color;
    bool quiet;
    bool show_help;
    bool show_version;
    char out_file[512];
    char preset_name[32];
} np_options_t;

/* Network lifecycle & high-resolution timing (src/probe.c) */
int np_net_init(void);
void np_net_cleanup(void);
double np_now_ms(void);
void np_sleep_ms(int ms);
int np_probe_once(const np_target_t *target,
                  int seq,
                  int timeout_ms,
                  bool http_mode,
                  np_sample_t *out_sample);
int np_run_target(const np_target_t *target,
                  const np_options_t *opts,
                  np_target_report_t *out_report);
void np_report_free(np_target_report_t *report);

/* Statistics & health grading (src/stats.c) */
double np_percentile_sorted(const double *sorted, size_t n, double p);
np_grade_t np_compute_grade(const np_stats_t *stats);
const char *np_grade_str(np_grade_t grade);
void np_stats_compute(const np_sample_t *samples,
                      size_t count,
                      bool http_mode,
                      np_stats_t *out_stats);

/* Sparkline rendering (src/sparkline.c) */
size_t np_sparkline_from_values(const double *values,
                                const bool *ok_flags,
                                size_t count,
                                bool ascii,
                                bool use_color,
                                char *buf,
                                size_t buf_size);
size_t np_sparkline_render(const np_sample_t *samples,
                           size_t count,
                           bool ascii,
                           bool use_color,
                           char *buf,
                           size_t buf_size);

/* Output formatters (src/format.c) */
size_t np_json_escape(const char *src, char *dst, size_t dst_size);
size_t np_csv_escape(const char *src, char *dst, size_t dst_size);
int np_format_table(FILE *out,
                    const np_target_report_t *reports,
                    size_t count,
                    const np_options_t *opts);
int np_format_json(FILE *out,
                   const np_target_report_t *reports,
                   size_t count,
                   const np_options_t *opts);
int np_format_csv(FILE *out,
                  const np_target_report_t *reports,
                  size_t count,
                  const np_options_t *opts);

/* CLI argument & target parsing (src/cli.c) */
void np_options_init(np_options_t *opts);
int np_parse_target(const char *input,
                    uint16_t default_port,
                    np_target_t *out_target,
                    char *err_buf,
                    size_t err_size);
int np_apply_preset(const char *preset_name,
                    np_options_t *opts,
                    char *err_buf,
                    size_t err_size);
int np_parse_args(int argc,
                  char **argv,
                  np_options_t *opts,
                  char *err_buf,
                  size_t err_size);
void np_print_help(FILE *out);
void np_print_version(FILE *out);

#ifdef __cplusplus
}
#endif

#endif /* NETPULSE_H */
