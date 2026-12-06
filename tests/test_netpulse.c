#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "netpulse.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET test_sock_t;
#define TEST_INVALID_SOCK INVALID_SOCKET
#define TEST_CLOSE_SOCK(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int test_sock_t;
#define TEST_INVALID_SOCK (-1)
#define TEST_CLOSE_SOCK(s) close(s)
#endif

static int g_tests_run = 0;
static int g_tests_failed = 0;
static int g_assertions = 0;

#define ASSERT_TRUE(cond)                                                          \
    do {                                                                           \
        g_assertions++;                                                            \
        if (!(cond)) {                                                             \
            fprintf(stderr, "  FAIL [%s:%d]: expected true: %s\n",                 \
                    __FILE__, __LINE__, #cond);                                    \
            return 1;                                                              \
        }                                                                          \
    } while (0)

#define ASSERT_EQ_INT(expected, actual)                                            \
    do {                                                                           \
        g_assertions++;                                                            \
        long long _e = (long long)(expected);                                      \
        long long _a = (long long)(actual);                                        \
        if (_e != _a) {                                                            \
            fprintf(stderr, "  FAIL [%s:%d]: expected %lld, got %lld (%s)\n",      \
                    __FILE__, __LINE__, _e, _a, #actual);                          \
            return 1;                                                              \
        }                                                                          \
    } while (0)

#define ASSERT_NEAR(expected, actual, tol)                                         \
    do {                                                                           \
        g_assertions++;                                                            \
        double _e = (double)(expected);                                            \
        double _a = (double)(actual);                                              \
        if (fabs(_e - _a) > (tol)) {                                               \
            fprintf(stderr, "  FAIL [%s:%d]: expected %.4f +/- %.4f, got %.4f\n",  \
                    __FILE__, __LINE__, _e, (double)(tol), _a);                    \
            return 1;                                                              \
        }                                                                          \
    } while (0)

#define ASSERT_STREQ(expected, actual)                                             \
    do {                                                                           \
        g_assertions++;                                                            \
        if (strcmp((expected), (actual)) != 0) {                                   \
            fprintf(stderr, "  FAIL [%s:%d]: expected \"%s\", got \"%s\"\n",       \
                    __FILE__, __LINE__, (expected), (actual));                     \
            return 1;                                                              \
        }                                                                          \
    } while (0)

#define RUN_TEST(fn)                                                               \
    do {                                                                           \
        g_tests_run++;                                                             \
        int _rc = fn();                                                            \
        if (_rc == 0) {                                                            \
            printf("  [PASS] %s\n", #fn);                                          \
        } else {                                                                   \
            printf("  [FAIL] %s\n", #fn);                                          \
            g_tests_failed++;                                                      \
        }                                                                          \
    } while (0)

static np_sample_t make_sample(int seq, bool ok, double dns_ms, double tcp_ms) {
    np_sample_t s;
    memset(&s, 0, sizeof(s));
    s.seq = seq;
    s.success = ok;
    s.dns_ms = dns_ms;
    s.tcp_ms = tcp_ms;
    s.http_ttfb_ms = -1.0;
    snprintf(s.resolved_ip, sizeof(s.resolved_ip), "127.0.0.1");
    if (!ok) {
        snprintf(s.error, sizeof(s.error), "connection timed out");
    }
    return s;
}

static int test_stats_single_sample(void) {
    np_sample_t samples[1];
    samples[0] = make_sample(1, true, 1.5, 12.4);

    np_stats_t st;
    np_stats_compute(samples, 1, false, &st);

    ASSERT_EQ_INT(1, st.sent);
    ASSERT_EQ_INT(1, st.received);
    ASSERT_EQ_INT(0, st.lost);
    ASSERT_NEAR(0.0, st.loss_pct, 1e-6);
    ASSERT_NEAR(12.4, st.min_ms, 1e-6);
    ASSERT_NEAR(12.4, st.max_ms, 1e-6);
    ASSERT_NEAR(12.4, st.mean_ms, 1e-6);
    ASSERT_NEAR(0.0, st.stddev_ms, 1e-6);
    ASSERT_NEAR(0.0, st.jitter_ms, 1e-6);
    ASSERT_NEAR(12.4, st.p50_ms, 1e-6);
    ASSERT_NEAR(12.4, st.p95_ms, 1e-6);
    ASSERT_NEAR(12.4, st.p99_ms, 1e-6);
    ASSERT_NEAR(1.5, st.dns_avg_ms, 1e-6);
    ASSERT_EQ_INT(NP_GRADE_A_PLUS, st.grade);
    return 0;
}

static int test_stats_even_odd_percentiles(void) {
    double odd[] = { 10.0, 20.0, 30.0, 40.0, 50.0 };
    ASSERT_NEAR(10.0, np_percentile_sorted(odd, 5, 0.0), 1e-6);
    ASSERT_NEAR(30.0, np_percentile_sorted(odd, 5, 50.0), 1e-6);
    ASSERT_NEAR(48.0, np_percentile_sorted(odd, 5, 95.0), 1e-6);
    ASSERT_NEAR(49.6, np_percentile_sorted(odd, 5, 99.0), 1e-6);
    ASSERT_NEAR(50.0, np_percentile_sorted(odd, 5, 100.0), 1e-6);

    double even[] = { 10.0, 20.0, 30.0, 40.0 };
    ASSERT_NEAR(25.0, np_percentile_sorted(even, 4, 50.0), 1e-6);
    ASSERT_NEAR(38.5, np_percentile_sorted(even, 4, 95.0), 1e-6);
    ASSERT_NEAR(0.0, np_percentile_sorted(even, 0, 50.0), 1e-6);
    return 0;
}

static int test_stats_jitter_and_stddev(void) {
    /* Consecutive OK RTTs: 10, 20, (lost), 14, 26
     * Deltas: |20-10|=10, |14-20|=6, |26-14|=12 => avg = 28/3 = 9.3333
     * Mean = (10+20+14+26)/4 = 17.5
     * Variance = ((7.5^2 + 2.5^2 + 3.5^2 + 8.5^2)/4) = (56.25+6.25+12.25+72.25)/4 = 36.75
     * Stddev = sqrt(36.75) = 6.0621778
     */
    np_sample_t samples[5];
    samples[0] = make_sample(1, true, 2.0, 10.0);
    samples[1] = make_sample(2, true, 3.0, 20.0);
    samples[2] = make_sample(3, false, 4.0, 0.0);
    samples[3] = make_sample(4, true, 2.0, 14.0);
    samples[4] = make_sample(5, true, 4.0, 26.0);

    np_stats_t st;
    np_stats_compute(samples, 5, false, &st);

    ASSERT_EQ_INT(5, st.sent);
    ASSERT_EQ_INT(4, st.received);
    ASSERT_EQ_INT(1, st.lost);
    ASSERT_NEAR(20.0, st.loss_pct, 1e-6);
    ASSERT_NEAR(17.5, st.mean_ms, 1e-6);
    ASSERT_NEAR(sqrt(36.75), st.stddev_ms, 1e-5);
    ASSERT_NEAR(28.0 / 3.0, st.jitter_ms, 1e-5);
    ASSERT_NEAR(3.0, st.dns_avg_ms, 1e-6);
    ASSERT_EQ_INT(NP_GRADE_D, st.grade); /* 20% loss -> D */
    return 0;
}

static int test_stats_100pct_loss(void) {
    np_sample_t samples[3];
    samples[0] = make_sample(1, false, 0.0, 0.0);
    samples[1] = make_sample(2, false, 0.0, 0.0);
    samples[2] = make_sample(3, false, 0.0, 0.0);
    samples[0].resolved_ip[0] = '\0';
    samples[1].resolved_ip[0] = '\0';
    samples[2].resolved_ip[0] = '\0';

    np_stats_t st;
    np_stats_compute(samples, 3, false, &st);

    ASSERT_EQ_INT(3, st.sent);
    ASSERT_EQ_INT(0, st.received);
    ASSERT_EQ_INT(3, st.lost);
    ASSERT_NEAR(100.0, st.loss_pct, 1e-6);
    ASSERT_NEAR(0.0, st.p50_ms, 1e-6);
    ASSERT_NEAR(0.0, st.jitter_ms, 1e-6);
    ASSERT_EQ_INT(NP_GRADE_F, st.grade);
    return 0;
}

static int test_stats_health_grades(void) {
    np_stats_t st;
    memset(&st, 0, sizeof(st));
    st.sent = 10;
    st.received = 10;

    st.loss_pct = 0.0; st.p95_ms = 20.0; st.jitter_ms = 2.0;
    ASSERT_EQ_INT(NP_GRADE_A_PLUS, np_compute_grade(&st));
    ASSERT_STREQ("A+", np_grade_str(NP_GRADE_A_PLUS));

    st.loss_pct = 0.0; st.p95_ms = 60.0; st.jitter_ms = 10.0;
    ASSERT_EQ_INT(NP_GRADE_A, np_compute_grade(&st));
    ASSERT_STREQ("A", np_grade_str(NP_GRADE_A));

    st.loss_pct = 1.0; st.p95_ms = 50.0; st.jitter_ms = 5.0;
    ASSERT_EQ_INT(NP_GRADE_B, np_compute_grade(&st));
    ASSERT_STREQ("B", np_grade_str(NP_GRADE_B));

    st.loss_pct = 5.0; st.p95_ms = 50.0; st.jitter_ms = 5.0;
    ASSERT_EQ_INT(NP_GRADE_C, np_compute_grade(&st));
    ASSERT_STREQ("C", np_grade_str(NP_GRADE_C));

    st.loss_pct = 0.0; st.p95_ms = 450.0; st.jitter_ms = 5.0;
    ASSERT_EQ_INT(NP_GRADE_D, np_compute_grade(&st));
    ASSERT_STREQ("D", np_grade_str(NP_GRADE_D));

    st.loss_pct = 30.0; st.p95_ms = 20.0; st.jitter_ms = 1.0;
    ASSERT_EQ_INT(NP_GRADE_F, np_compute_grade(&st));
    ASSERT_STREQ("F", np_grade_str(NP_GRADE_F));
    return 0;
}

static int test_stats_http_ttfb(void) {
    np_sample_t samples[3];
    samples[0] = make_sample(1, true, 1.0, 10.0);
    samples[0].http_ttfb_ms = 25.0;
    samples[0].http_status = 200;

    samples[1] = make_sample(2, true, 1.0, 12.0);
    samples[1].http_ttfb_ms = 35.0;
    samples[1].http_status = 200;

    samples[2] = make_sample(3, true, 1.0, 11.0);
    samples[2].http_ttfb_ms = 30.0;
    samples[2].http_status = 204;

    np_stats_t st;
    np_stats_compute(samples, 3, true, &st);

    ASSERT_NEAR(30.0, st.http_ttfb_avg_ms, 1e-6);
    ASSERT_NEAR(34.5, st.http_ttfb_p95_ms, 1e-6);
    ASSERT_EQ_INT(204, st.last_http_status);
    return 0;
}

static int test_sparkline_flat_values(void) {
    double vals[] = { 15.0, 15.0, 15.0, 15.0 };
    char buf[128];

    size_t n1 = np_sparkline_from_values(vals, NULL, 4, true, false, buf, sizeof(buf));
    ASSERT_EQ_INT(4, n1);
    ASSERT_STREQ("::::", buf);

    size_t n2 = np_sparkline_from_values(vals, NULL, 4, false, false, buf, sizeof(buf));
    ASSERT_EQ_INT(12, n2); /* 4 UTF-8 chars * 3 bytes each */
    ASSERT_STREQ("\xE2\x96\x84\xE2\x96\x84\xE2\x96\x84\xE2\x96\x84", buf);
    return 0;
}

static int test_sparkline_ascending_utf8(void) {
    double vals[] = { 0.0, 10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 70.0 };
    char buf[128];

    size_t n = np_sparkline_from_values(vals, NULL, 8, false, false, buf, sizeof(buf));
    ASSERT_EQ_INT(24, n);
    ASSERT_STREQ("\xE2\x96\x81\xE2\x96\x82\xE2\x96\x83\xE2\x96\x84"
                 "\xE2\x96\x85\xE2\x96\x86\xE2\x96\x87\xE2\x96\x88", buf);
    return 0;
}

static int test_sparkline_ascending_ascii(void) {
    double vals[] = { 0.0, 10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 70.0 };
    char buf[128];

    size_t n = np_sparkline_from_values(vals, NULL, 8, true, false, buf, sizeof(buf));
    ASSERT_EQ_INT(8, n);
    ASSERT_STREQ("_.-:=+*#", buf);
    return 0;
}

static int test_sparkline_loss_and_ansi_colors(void) {
    double vals[] = { 10.0, 80.0, 200.0, 0.0 };
    bool oks[] = { true, true, true, false };
    char buf[256];

    (void)np_sparkline_from_values(vals, oks, 4, true, false, buf, sizeof(buf));
    ASSERT_STREQ("_:#x", buf);

    (void)np_sparkline_from_values(vals, oks, 4, true, true, buf, sizeof(buf));
    ASSERT_TRUE(strstr(buf, "\x1b[32m") != NULL);
    ASSERT_TRUE(strstr(buf, "\x1b[33m") != NULL);
    ASSERT_TRUE(strstr(buf, "\x1b[31m") != NULL);
    ASSERT_TRUE(strstr(buf, "\x1b[1;31m") != NULL);
    ASSERT_TRUE(strstr(buf, "\x1b[0m") != NULL);
    return 0;
}

static int test_parse_target_ipv4_and_domain(void) {
    np_target_t t;
    char err[128];

    ASSERT_EQ_INT(0, np_parse_target("1.1.1.1", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("1.1.1.1", t.host);
    ASSERT_EQ_INT(443, t.port);
    ASSERT_TRUE(!t.port_explicit);

    ASSERT_EQ_INT(0, np_parse_target("1.1.1.1:53", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("1.1.1.1", t.host);
    ASSERT_EQ_INT(53, t.port);
    ASSERT_TRUE(t.port_explicit);

    ASSERT_EQ_INT(0, np_parse_target("github.com:443", 80, &t, err, sizeof(err)));
    ASSERT_STREQ("github.com", t.host);
    ASSERT_EQ_INT(443, t.port);
    ASSERT_TRUE(t.port_explicit);
    return 0;
}

static int test_parse_target_ipv6(void) {
    np_target_t t;
    char err[128];

    ASSERT_EQ_INT(0, np_parse_target("[::1]:8080", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("::1", t.host);
    ASSERT_EQ_INT(8080, t.port);
    ASSERT_TRUE(t.port_explicit);

    ASSERT_EQ_INT(0, np_parse_target("[2606:4700:4700::1111]", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("2606:4700:4700::1111", t.host);
    ASSERT_EQ_INT(443, t.port);
    ASSERT_TRUE(!t.port_explicit);

    ASSERT_EQ_INT(0, np_parse_target("::1", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("::1", t.host);
    ASSERT_EQ_INT(443, t.port);
    return 0;
}

static int test_parse_target_http_url(void) {
    np_target_t t;
    char err[128];

    ASSERT_EQ_INT(0, np_parse_target("http://example.com:8080/health", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("example.com", t.host);
    ASSERT_EQ_INT(8080, t.port);
    ASSERT_STREQ("/health", t.path);

    ASSERT_EQ_INT(0, np_parse_target("http://example.com/status", 443, &t, err, sizeof(err)));
    ASSERT_STREQ("example.com", t.host);
    ASSERT_EQ_INT(80, t.port);
    ASSERT_STREQ("/status", t.path);
    return 0;
}

static int test_parse_target_invalid(void) {
    np_target_t t;
    char err[128];

    ASSERT_TRUE(np_parse_target("", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("example.com:0", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("example.com:65536", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("example.com:abc", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("example.com:", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("[::1", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("[]:80", 443, &t, err, sizeof(err)) != 0);
    ASSERT_TRUE(np_parse_target("bad host:443", 443, &t, err, sizeof(err)) != 0);
    return 0;
}

static int test_cli_parse_args_and_presets(void) {
    np_options_t opts;
    char err[128];

    char *argv1[] = {
        "netpulse-probe", "example.com", "1.1.1.1:443",
        "-c", "10", "-i", "50", "-t", "1500",
        "--http", "--path", "/ping", "--json", "--ascii", "--no-color"
    };
    ASSERT_EQ_INT(0, np_parse_args(15, argv1, &opts, err, sizeof(err)));
    ASSERT_EQ_INT(2, opts.target_count);
    ASSERT_EQ_INT(80, opts.targets[0].port);   /* implicit port switched to 80 by --http */
    ASSERT_EQ_INT(443, opts.targets[1].port);  /* explicit port preserved */
    ASSERT_STREQ("/ping", opts.targets[0].path);
    ASSERT_EQ_INT(10, opts.count);
    ASSERT_EQ_INT(50, opts.interval_ms);
    ASSERT_EQ_INT(1500, opts.timeout_ms);
    ASSERT_TRUE(opts.http_mode);
    ASSERT_EQ_INT(NP_FMT_JSON, opts.format);
    ASSERT_TRUE(opts.ascii_sparkline);
    ASSERT_TRUE(opts.no_color);

    char *argv2[] = { "netpulse-probe", "--preset", "global", "--csv" };
    ASSERT_EQ_INT(0, np_parse_args(4, argv2, &opts, err, sizeof(err)));
    ASSERT_EQ_INT(5, opts.target_count);
    ASSERT_STREQ("global", opts.preset_name);
    ASSERT_EQ_INT(NP_FMT_CSV, opts.format);

    char *argv3[] = { "netpulse-probe", "--preset", "unknown" };
    ASSERT_TRUE(np_parse_args(3, argv3, &opts, err, sizeof(err)) != 0);

    char *argv4[] = { "netpulse-probe", "--version" };
    ASSERT_EQ_INT(0, np_parse_args(2, argv4, &opts, err, sizeof(err)));
    ASSERT_TRUE(opts.show_version);

    char *argv5[] = { "netpulse-probe", "--unknown-flag" };
    ASSERT_TRUE(np_parse_args(2, argv5, &opts, err, sizeof(err)) != 0);
    return 0;
}

static int test_json_escaping(void) {
    char out[256];
    (void)np_json_escape("hello \"world\"\nline2\\path\t\x01", out, sizeof(out));
    ASSERT_STREQ("hello \\\"world\\\"\\nline2\\\\path\\t\\u0001", out);
    return 0;
}

static int test_csv_escaping(void) {
    char out[256];

    (void)np_csv_escape("plain-value", out, sizeof(out));
    ASSERT_STREQ("plain-value", out);

    (void)np_csv_escape("a,b", out, sizeof(out));
    ASSERT_STREQ("\"a,b\"", out);

    (void)np_csv_escape("say \"hi\"", out, sizeof(out));
    ASSERT_STREQ("\"say \"\"hi\"\"\"", out);
    return 0;
}

static FILE *open_scratch_file(char *path_buf, size_t path_size, const char *name) {
    const char *tmp = getenv("TEMP");
    if (tmp == NULL || tmp[0] == '\0') {
        tmp = getenv("TMP");
    }
    if (tmp == NULL || tmp[0] == '\0') {
        tmp = "/tmp";
    }
    snprintf(path_buf, path_size, "%s/%s", tmp, name);
    return fopen(path_buf, "w+");
}

static int test_format_json_csv_table(void) {
    np_options_t opts;
    np_options_init(&opts);
    opts.count = 2;
    opts.no_color = true;
    opts.ascii_sparkline = true;

    np_sample_t samples[2];
    samples[0] = make_sample(1, true, 1.2, 10.5);
    samples[1] = make_sample(2, true, 1.4, 15.5);

    np_target_report_t report;
    memset(&report, 0, sizeof(report));
    char err[64];
    ASSERT_EQ_INT(0, np_parse_target("test.local:443", 443, &report.target, err, sizeof(err)));
    snprintf(report.resolved_ip, sizeof(report.resolved_ip), "127.0.0.1");
    report.samples = samples;
    report.sample_count = 2;
    np_stats_compute(samples, 2, false, &report.stats);

    char path[512];
    FILE *f = open_scratch_file(path, sizeof(path), "netpulse_test_fmt.tmp");
    ASSERT_TRUE(f != NULL);

    ASSERT_EQ_INT(0, np_format_json(f, &report, 1, &opts));
    rewind(f);
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    remove(path);

    ASSERT_TRUE(strstr(buf, "\"tool\": \"netpulse-probe\"") != NULL);
    ASSERT_TRUE(strstr(buf, "\"target\": \"test.local:443\"") != NULL);
    ASSERT_TRUE(strstr(buf, "\"grade\": \"A+\"") != NULL);
    ASSERT_TRUE(strstr(buf, "\"sparkline\": \"_#\"") != NULL);

    f = open_scratch_file(path, sizeof(path), "netpulse_test_csv.tmp");
    ASSERT_TRUE(f != NULL);
    ASSERT_EQ_INT(0, np_format_csv(f, &report, 1, &opts));
    rewind(f);
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    remove(path);

    ASSERT_TRUE(strstr(buf, "target,host,port,resolved_ip,sent,received") != NULL);
    ASSERT_TRUE(strstr(buf, "test.local:443,test.local,443,127.0.0.1,2,2,0,0.00") != NULL);

    f = open_scratch_file(path, sizeof(path), "netpulse_test_tbl.tmp");
    ASSERT_TRUE(f != NULL);
    ASSERT_EQ_INT(0, np_format_table(f, &report, 1, &opts));
    rewind(f);
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    remove(path);

    ASSERT_TRUE(strstr(buf, "test.local:443") != NULL);
    ASSERT_TRUE(strstr(buf, "Summary: targets=1 | healthy(A+/A/B)=1/1") != NULL);
    return 0;
}

static test_sock_t create_loopback_listener(uint16_t *out_port) {
    test_sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == TEST_INVALID_SOCK) {
        return TEST_INVALID_SOCK;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    if (bind(s, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) != 0) {
        TEST_CLOSE_SOCK(s);
        return TEST_INVALID_SOCK;
    }

    if (listen(s, 8) != 0) {
        TEST_CLOSE_SOCK(s);
        return TEST_INVALID_SOCK;
    }

    socklen_t len = (socklen_t)sizeof(addr);
    if (getsockname(s, (struct sockaddr *)&addr, &len) != 0) {
        TEST_CLOSE_SOCK(s);
        return TEST_INVALID_SOCK;
    }

    *out_port = ntohs(addr.sin_port);
    return s;
}

static int test_live_loopback_tcp_probe(void) {
    ASSERT_EQ_INT(0, np_net_init());

    uint16_t port = 0;
    test_sock_t listener = create_loopback_listener(&port);
    ASSERT_TRUE(listener != TEST_INVALID_SOCK);
    ASSERT_TRUE(port > 0);

    char spec[64];
    snprintf(spec, sizeof(spec), "127.0.0.1:%u", (unsigned)port);

    np_target_t target;
    char err[128];
    ASSERT_EQ_INT(0, np_parse_target(spec, 443, &target, err, sizeof(err)));

    np_sample_t sample;
    int rc = np_probe_once(&target, 1, 2000, false, &sample);
    ASSERT_EQ_INT(0, rc);
    ASSERT_TRUE(sample.success);
    ASSERT_TRUE(sample.tcp_ms >= 0.0);
    ASSERT_TRUE(sample.dns_ms >= 0.0);
    ASSERT_STREQ("127.0.0.1", sample.resolved_ip);

    np_options_t opts;
    np_options_init(&opts);
    opts.count = 3;
    opts.interval_ms = 5;
    opts.timeout_ms = 2000;

    np_target_report_t report;
    ASSERT_EQ_INT(0, np_run_target(&target, &opts, &report));
    ASSERT_EQ_INT(3, report.stats.received);
    ASSERT_EQ_INT(0, report.stats.lost);
    ASSERT_NEAR(0.0, report.stats.loss_pct, 1e-6);
    ASSERT_TRUE(report.stats.min_ms >= 0.0);
    ASSERT_TRUE(report.stats.max_ms >= report.stats.min_ms);
    ASSERT_TRUE(report.stats.grade <= NP_GRADE_B);

    np_report_free(&report);
    TEST_CLOSE_SOCK(listener);
    return 0;
}

static int test_live_closed_port_probe(void) {
    ASSERT_EQ_INT(0, np_net_init());

    /* Acquire an ephemeral port and close it immediately to guarantee closed port */
    uint16_t closed_port = 0;
    test_sock_t s = create_loopback_listener(&closed_port);
    ASSERT_TRUE(s != TEST_INVALID_SOCK);
    TEST_CLOSE_SOCK(s);

    char spec[64];
    snprintf(spec, sizeof(spec), "127.0.0.1:%u", (unsigned)closed_port);

    np_target_t target;
    char err[128];
    ASSERT_EQ_INT(0, np_parse_target(spec, 443, &target, err, sizeof(err)));

    np_sample_t sample;
    int rc = np_probe_once(&target, 1, 1500, false, &sample);
    ASSERT_TRUE(rc != 0);
    ASSERT_TRUE(!sample.success);
    ASSERT_TRUE(sample.error[0] != '\0');
    return 0;
}

typedef struct {
    test_sock_t listener;
} http_server_ctx_t;

#ifdef _WIN32
static DWORD WINAPI http_server_thread(LPVOID param)
#else
static void *http_server_thread(void *param)
#endif
{
    http_server_ctx_t *ctx = (http_server_ctx_t *)param;
    test_sock_t client = accept(ctx->listener, NULL, NULL);
    if (client != TEST_INVALID_SOCK) {
        char req_buf[512];
        (void)recv(client, req_buf, (int)sizeof(req_buf), 0);
        const char *resp =
            "HTTP/1.1 200 OK\r\n"
            "Content-Length: 0\r\n"
            "Connection: close\r\n"
            "\r\n";
        (void)send(client, resp, (int)strlen(resp), 0);
        TEST_CLOSE_SOCK(client);
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static int test_live_loopback_http_probe(void) {
    ASSERT_EQ_INT(0, np_net_init());

    uint16_t port = 0;
    test_sock_t listener = create_loopback_listener(&port);
    ASSERT_TRUE(listener != TEST_INVALID_SOCK);

    http_server_ctx_t ctx;
    ctx.listener = listener;

#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, http_server_thread, &ctx, 0, NULL);
    ASSERT_TRUE(th != NULL);
#else
    pthread_t th;
    ASSERT_EQ_INT(0, pthread_create(&th, NULL, http_server_thread, &ctx));
#endif

    char spec[96];
    snprintf(spec, sizeof(spec), "http://127.0.0.1:%u/health", (unsigned)port);

    np_target_t target;
    char err[128];
    ASSERT_EQ_INT(0, np_parse_target(spec, 80, &target, err, sizeof(err)));

    np_sample_t sample;
    int rc = np_probe_once(&target, 1, 2000, true, &sample);

#ifdef _WIN32
    WaitForSingleObject(th, 3000);
    CloseHandle(th);
#else
    pthread_join(th, NULL);
#endif
    TEST_CLOSE_SOCK(listener);

    ASSERT_EQ_INT(0, rc);
    ASSERT_TRUE(sample.success);
    ASSERT_EQ_INT(200, sample.http_status);
    ASSERT_TRUE(sample.http_ttfb_ms >= 0.0);
    ASSERT_TRUE(sample.tcp_ms >= 0.0);
    return 0;
}

static int test_high_res_timer_monotonic(void) {
    ASSERT_EQ_INT(0, np_net_init());
    double t1 = np_now_ms();
    np_sleep_ms(15);
    double t2 = np_now_ms();
    ASSERT_TRUE(t2 >= t1);
    ASSERT_TRUE((t2 - t1) >= 5.0);
    return 0;
}

int main(void) {
    printf("Running netpulse-probe test suite...\n");

    RUN_TEST(test_stats_single_sample);
    RUN_TEST(test_stats_even_odd_percentiles);
    RUN_TEST(test_stats_jitter_and_stddev);
    RUN_TEST(test_stats_100pct_loss);
    RUN_TEST(test_stats_health_grades);
    RUN_TEST(test_stats_http_ttfb);
    RUN_TEST(test_sparkline_flat_values);
    RUN_TEST(test_sparkline_ascending_utf8);
    RUN_TEST(test_sparkline_ascending_ascii);
    RUN_TEST(test_sparkline_loss_and_ansi_colors);
    RUN_TEST(test_parse_target_ipv4_and_domain);
    RUN_TEST(test_parse_target_ipv6);
    RUN_TEST(test_parse_target_http_url);
    RUN_TEST(test_parse_target_invalid);
    RUN_TEST(test_cli_parse_args_and_presets);
    RUN_TEST(test_json_escaping);
    RUN_TEST(test_csv_escaping);
    RUN_TEST(test_format_json_csv_table);
    RUN_TEST(test_live_loopback_tcp_probe);
    RUN_TEST(test_live_closed_port_probe);
    RUN_TEST(test_live_loopback_http_probe);
    RUN_TEST(test_high_res_timer_monotonic);

    np_net_cleanup();

    printf("\nSummary: %d/%d tests passed (%d assertions)\n",
           g_tests_run - g_tests_failed, g_tests_run, g_assertions);
    return g_tests_failed == 0 ? 0 : 1;
}
