#include "netpulse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool append_bytes(char *dst, size_t dst_size, size_t *pos, const char *src, size_t len) {
    if (*pos + len >= dst_size) {
        return false;
    }
    memcpy(dst + *pos, src, len);
    *pos += len;
    dst[*pos] = '\0';
    return true;
}

size_t np_json_escape(const char *src, char *dst, size_t dst_size) {
    if (dst == NULL || dst_size == 0) {
        return 0;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return 0;
    }

    size_t pos = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p != '\0'; ++p) {
        unsigned char c = *p;
        const char *esc = NULL;
        char unicode_buf[8];

        switch (c) {
            case '"':  esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\b': esc = "\\b";  break;
            case '\f': esc = "\\f";  break;
            case '\n': esc = "\\n";  break;
            case '\r': esc = "\\r";  break;
            case '\t': esc = "\\t";  break;
            default:
                if (c < 0x20) {
                    snprintf(unicode_buf, sizeof(unicode_buf), "\\u%04x", (unsigned)c);
                    esc = unicode_buf;
                }
                break;
        }

        if (esc != NULL) {
            if (!append_bytes(dst, dst_size, &pos, esc, strlen(esc))) {
                break;
            }
        } else {
            char ch = (char)c;
            if (!append_bytes(dst, dst_size, &pos, &ch, 1)) {
                break;
            }
        }
    }
    return pos;
}

size_t np_csv_escape(const char *src, char *dst, size_t dst_size) {
    if (dst == NULL || dst_size == 0) {
        return 0;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return 0;
    }

    bool needs_quotes = false;
    for (const char *p = src; *p != '\0'; ++p) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            needs_quotes = true;
            break;
        }
    }

    size_t pos = 0;
    if (!needs_quotes) {
        size_t len = strlen(src);
        if (len >= dst_size) {
            len = dst_size - 1;
        }
        memcpy(dst, src, len);
        dst[len] = '\0';
        return len;
    }

    if (!append_bytes(dst, dst_size, &pos, "\"", 1)) {
        return pos;
    }
    for (const char *p = src; *p != '\0'; ++p) {
        if (*p == '"') {
            if (!append_bytes(dst, dst_size, &pos, "\"\"", 2)) {
                break;
            }
        } else {
            if (!append_bytes(dst, dst_size, &pos, p, 1)) {
                break;
            }
        }
    }
    (void)append_bytes(dst, dst_size, &pos, "\"", 1);
    return pos;
}

static const char *grade_ansi_color(np_grade_t grade) {
    switch (grade) {
        case NP_GRADE_A_PLUS: return "\x1b[1;32m";
        case NP_GRADE_A:      return "\x1b[32m";
        case NP_GRADE_B:      return "\x1b[36m";
        case NP_GRADE_C:      return "\x1b[33m";
        case NP_GRADE_D:      return "\x1b[31m";
        case NP_GRADE_F:      return "\x1b[1;31m";
        default:              return "\x1b[0m";
    }
}

static void format_ms_cell(char *buf, size_t size, double val, bool valid) {
    if (!valid) {
        snprintf(buf, size, "--");
    } else if (val < 100.0) {
        snprintf(buf, size, "%.1fms", val);
    } else {
        snprintf(buf, size, "%.0fms", val);
    }
}

static void format_target_label(const np_target_t *t, char *buf, size_t size) {
    bool is_v6 = (strchr(t->host, ':') != NULL);
    if (is_v6) {
        snprintf(buf, size, "[%.200s]:%u", t->host, (unsigned)t->port);
    } else {
        snprintf(buf, size, "%.200s:%u", t->host, (unsigned)t->port);
    }
}

int np_format_table(FILE *out,
                    const np_target_report_t *reports,
                    size_t count,
                    const np_options_t *opts) {
    if (out == NULL || reports == NULL || opts == NULL) {
        return -1;
    }

    bool color = !opts->no_color;
    const char *c_bold  = color ? "\x1b[1m" : "";
    const char *c_dim   = color ? "\x1b[2m" : "";
    const char *c_cyan  = color ? "\x1b[36m" : "";
    const char *c_reset = color ? "\x1b[0m" : "";

    if (!opts->quiet) {
        fprintf(out, "%snetpulse-probe%s %sv%s%s | mode: %s | probes: %d | timeout: %dms",
                c_bold, c_reset,
                c_cyan, NP_VERSION, c_reset,
                opts->http_mode ? "HTTP HEAD" : "TCP connect",
                opts->count,
                opts->timeout_ms);
        if (opts->preset_name[0] != '\0') {
            fprintf(out, " | preset: %s", opts->preset_name);
        }
        fprintf(out, "\n\n");
    }

    if (opts->http_mode) {
        fprintf(out, "%s%-24s %-16s %7s %8s %8s %8s %5s %7s %-5s %s%s\n",
                c_bold,
                "TARGET", "IP", "DNS", "P50", "P95", "TTFB", "HTTP", "LOSS", "GRADE", "SPARKLINE",
                c_reset);
        fprintf(out, "%s--------------------------------------------------------------------------------------------------------------%s\n",
                c_dim, c_reset);
    } else {
        fprintf(out, "%s%-24s %-16s %7s %8s %8s %8s %8s %7s %-5s %s%s\n",
                c_bold,
                "TARGET", "IP", "DNS", "P50", "P95", "P99", "JITTER", "LOSS", "GRADE", "SPARKLINE",
                c_reset);
        fprintf(out, "%s-----------------------------------------------------------------------------------------------------------------%s\n",
                c_dim, c_reset);
    }

    size_t healthy = 0;
    double p50_sum = 0.0;
    size_t p50_valid = 0;
    char spark[4096];

    for (size_t i = 0; i < count; ++i) {
        const np_target_report_t *r = &reports[i];
        const np_stats_t *st = &r->stats;
        bool ok = (st->received > 0);

        char label[256];
        format_target_label(&r->target, label, sizeof(label));
        if (strlen(label) > 24) {
            label[21] = '.';
            label[22] = '.';
            label[23] = '.';
            label[24] = '\0';
        }

        char ip_cell[32];
        if (r->resolved_ip[0] != '\0') {
            snprintf(ip_cell, sizeof(ip_cell), "%.16s", r->resolved_ip);
        } else {
            snprintf(ip_cell, sizeof(ip_cell), "--");
        }

        char dns_s[16], p50_s[16], p95_s[16], p99_s[16], jit_s[16], ttfb_s[16], http_s[16], loss_s[16];
        format_ms_cell(dns_s, sizeof(dns_s), st->dns_avg_ms, ok || r->resolved_ip[0] != '\0');
        format_ms_cell(p50_s, sizeof(p50_s), st->p50_ms, ok);
        format_ms_cell(p95_s, sizeof(p95_s), st->p95_ms, ok);
        format_ms_cell(p99_s, sizeof(p99_s), st->p99_ms, ok);
        format_ms_cell(jit_s, sizeof(jit_s), st->jitter_ms, ok);
        format_ms_cell(ttfb_s, sizeof(ttfb_s), st->http_ttfb_avg_ms, ok && st->last_http_status > 0);
        if (st->last_http_status > 0) {
            snprintf(http_s, sizeof(http_s), "%d", st->last_http_status);
        } else {
            snprintf(http_s, sizeof(http_s), "--");
        }
        snprintf(loss_s, sizeof(loss_s), "%.1f%%", st->loss_pct);

        (void)np_sparkline_render(r->samples,
                                  r->sample_count,
                                  opts->ascii_sparkline,
                                  color,
                                  spark,
                                  sizeof(spark));

        const char *g_col = color ? grade_ansi_color(st->grade) : "";
        const char *l_col = "";
        if (color) {
            if (st->loss_pct >= 25.0) {
                l_col = "\x1b[1;31m";
            } else if (st->loss_pct > 0.0) {
                l_col = "\x1b[33m";
            } else {
                l_col = "\x1b[32m";
            }
        }

        if (opts->http_mode) {
            fprintf(out, "%-24s %-16s %7s %8s %8s %8s %5s %s%7s%s %s%-5s%s %s\n",
                    label, ip_cell, dns_s, p50_s, p95_s, ttfb_s, http_s,
                    l_col, loss_s, c_reset,
                    g_col, np_grade_str(st->grade), c_reset,
                    spark);
        } else {
            fprintf(out, "%-24s %-16s %7s %8s %8s %8s %8s %s%7s%s %s%-5s%s %s\n",
                    label, ip_cell, dns_s, p50_s, p95_s, p99_s, jit_s,
                    l_col, loss_s, c_reset,
                    g_col, np_grade_str(st->grade), c_reset,
                    spark);
        }

        if (st->grade <= NP_GRADE_B) {
            healthy++;
        }
        if (ok) {
            p50_sum += st->p50_ms;
            p50_valid++;
        }
    }

    if (!opts->quiet) {
        bool any_err = false;
        for (size_t i = 0; i < count; ++i) {
            const np_target_report_t *r = &reports[i];
            if (r->stats.lost == 0) {
                continue;
            }
            const char *last_err = NULL;
            for (size_t j = 0; j < r->sample_count; ++j) {
                if (!r->samples[j].success && r->samples[j].error[0] != '\0') {
                    last_err = r->samples[j].error;
                }
            }
            if (last_err != NULL) {
                if (!any_err) {
                    fprintf(out, "\n%sDiagnostics:%s\n", c_bold, c_reset);
                    any_err = true;
                }
                char label[256];
                format_target_label(&r->target, label, sizeof(label));
                fprintf(out, "  - %s: %zu/%zu probes failed (last error: %s)\n",
                        label, r->stats.lost, r->stats.sent, last_err);
            }
        }

        fprintf(out, "\n%sSummary:%s targets=%zu | healthy(A+/A/B)=%zu/%zu",
                c_bold, c_reset, count, healthy, count);
        if (p50_valid > 0) {
            fprintf(out, " | avg_p50=%.2fms", p50_sum / (double)p50_valid);
        }
        fprintf(out, "\n");
    }

    return ferror(out) ? -1 : 0;
}

int np_format_json(FILE *out,
                   const np_target_report_t *reports,
                   size_t count,
                   const np_options_t *opts) {
    if (out == NULL || reports == NULL || opts == NULL) {
        return -1;
    }

    char esc_a[1024];
    char esc_b[1024];
    char spark[4096];

    fprintf(out, "{\n");
    fprintf(out, "  \"tool\": \"netpulse-probe\",\n");
    fprintf(out, "  \"version\": \"%s\",\n", NP_VERSION);
    fprintf(out, "  \"mode\": \"%s\",\n", opts->http_mode ? "http" : "tcp");
    fprintf(out, "  \"config\": {\n");
    fprintf(out, "    \"count\": %d,\n", opts->count);
    fprintf(out, "    \"interval_ms\": %d,\n", opts->interval_ms);
    fprintf(out, "    \"timeout_ms\": %d\n", opts->timeout_ms);
    fprintf(out, "  },\n");
    fprintf(out, "  \"targets\": [\n");

    for (size_t i = 0; i < count; ++i) {
        const np_target_report_t *r = &reports[i];
        const np_stats_t *st = &r->stats;

        char label[256];
        format_target_label(&r->target, label, sizeof(label));

        (void)np_sparkline_render(r->samples,
                                  r->sample_count,
                                  opts->ascii_sparkline,
                                  false,
                                  spark,
                                  sizeof(spark));

        fprintf(out, "    {\n");
        (void)np_json_escape(label, esc_a, sizeof(esc_a));
        fprintf(out, "      \"target\": \"%s\",\n", esc_a);
        (void)np_json_escape(r->target.host, esc_a, sizeof(esc_a));
        fprintf(out, "      \"host\": \"%s\",\n", esc_a);
        fprintf(out, "      \"port\": %u,\n", (unsigned)r->target.port);
        (void)np_json_escape(r->resolved_ip, esc_a, sizeof(esc_a));
        fprintf(out, "      \"resolved_ip\": \"%s\",\n", esc_a);
        fprintf(out, "      \"grade\": \"%s\",\n", np_grade_str(st->grade));
        (void)np_json_escape(spark, esc_a, sizeof(esc_a));
        fprintf(out, "      \"sparkline\": \"%s\",\n", esc_a);

        fprintf(out, "      \"stats\": {\n");
        fprintf(out, "        \"sent\": %zu,\n", st->sent);
        fprintf(out, "        \"received\": %zu,\n", st->received);
        fprintf(out, "        \"lost\": %zu,\n", st->lost);
        fprintf(out, "        \"loss_pct\": %.2f,\n", st->loss_pct);
        fprintf(out, "        \"dns_avg_ms\": %.3f,\n", st->dns_avg_ms);
        fprintf(out, "        \"min_ms\": %.3f,\n", st->min_ms);
        fprintf(out, "        \"max_ms\": %.3f,\n", st->max_ms);
        fprintf(out, "        \"mean_ms\": %.3f,\n", st->mean_ms);
        fprintf(out, "        \"stddev_ms\": %.3f,\n", st->stddev_ms);
        fprintf(out, "        \"jitter_ms\": %.3f,\n", st->jitter_ms);
        fprintf(out, "        \"p50_ms\": %.3f,\n", st->p50_ms);
        fprintf(out, "        \"p95_ms\": %.3f,\n", st->p95_ms);
        if (opts->http_mode) {
            fprintf(out, "        \"p99_ms\": %.3f,\n", st->p99_ms);
            fprintf(out, "        \"http_ttfb_avg_ms\": %.3f,\n", st->http_ttfb_avg_ms);
            fprintf(out, "        \"http_ttfb_p95_ms\": %.3f,\n", st->http_ttfb_p95_ms);
            fprintf(out, "        \"last_http_status\": %d\n", st->last_http_status);
        } else {
            fprintf(out, "        \"p99_ms\": %.3f\n", st->p99_ms);
        }
        fprintf(out, "      },\n");

        fprintf(out, "      \"samples\": [\n");
        for (size_t j = 0; j < r->sample_count; ++j) {
            const np_sample_t *s = &r->samples[j];
            (void)np_json_escape(s->resolved_ip, esc_a, sizeof(esc_a));
            (void)np_json_escape(s->error, esc_b, sizeof(esc_b));
            fprintf(out,
                    "        {\"seq\": %d, \"success\": %s, \"dns_ms\": %.3f, \"tcp_ms\": %.3f",
                    s->seq,
                    s->success ? "true" : "false",
                    s->dns_ms,
                    s->tcp_ms);
            if (opts->http_mode) {
                fprintf(out, ", \"http_ttfb_ms\": %.3f, \"http_status\": %d",
                        s->http_ttfb_ms >= 0.0 ? s->http_ttfb_ms : 0.0,
                        s->http_status);
            }
            fprintf(out, ", \"resolved_ip\": \"%s\", \"error\": \"%s\"}%s\n",
                    esc_a, esc_b, (j + 1 < r->sample_count) ? "," : "");
        }
        fprintf(out, "      ]\n");
        fprintf(out, "    }%s\n", (i + 1 < count) ? "," : "");
    }

    fprintf(out, "  ]\n");
    fprintf(out, "}\n");

    return ferror(out) ? -1 : 0;
}

int np_format_csv(FILE *out,
                  const np_target_report_t *reports,
                  size_t count,
                  const np_options_t *opts) {
    if (out == NULL || reports == NULL || opts == NULL) {
        return -1;
    }

    (void)opts;

    fprintf(out,
            "target,host,port,resolved_ip,sent,received,lost,loss_pct,"
            "dns_avg_ms,min_ms,mean_ms,p50_ms,p95_ms,p99_ms,max_ms,"
            "stddev_ms,jitter_ms,http_ttfb_avg_ms,http_status,grade\n");

    char esc_target[512];
    char esc_host[512];
    char esc_ip[160];

    for (size_t i = 0; i < count; ++i) {
        const np_target_report_t *r = &reports[i];
        const np_stats_t *st = &r->stats;

        char label[256];
        format_target_label(&r->target, label, sizeof(label));

        (void)np_csv_escape(label, esc_target, sizeof(esc_target));
        (void)np_csv_escape(r->target.host, esc_host, sizeof(esc_host));
        (void)np_csv_escape(r->resolved_ip, esc_ip, sizeof(esc_ip));

        fprintf(out,
                "%s,%s,%u,%s,%zu,%zu,%zu,%.2f,"
                "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                "%.3f,%.3f,%.3f,%d,%s\n",
                esc_target,
                esc_host,
                (unsigned)r->target.port,
                esc_ip,
                st->sent,
                st->received,
                st->lost,
                st->loss_pct,
                st->dns_avg_ms,
                st->min_ms,
                st->mean_ms,
                st->p50_ms,
                st->p95_ms,
                st->p99_ms,
                st->max_ms,
                st->stddev_ms,
                st->jitter_ms,
                st->http_ttfb_avg_ms,
                st->last_http_status,
                np_grade_str(st->grade));
    }

    return ferror(out) ? -1 : 0;
}
