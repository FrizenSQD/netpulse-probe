#include "netpulse.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    if (da < db) {
        return -1;
    }
    if (da > db) {
        return 1;
    }
    return 0;
}

double np_percentile_sorted(const double *sorted, size_t n, double p) {
    if (sorted == NULL || n == 0) {
        return 0.0;
    }
    if (n == 1) {
        return sorted[0];
    }
    if (p <= 0.0) {
        return sorted[0];
    }
    if (p >= 100.0) {
        return sorted[n - 1];
    }

    double idx = (p / 100.0) * (double)(n - 1);
    size_t lo = (size_t)floor(idx);
    size_t hi = (size_t)ceil(idx);
    if (hi >= n) {
        hi = n - 1;
    }
    if (lo == hi) {
        return sorted[lo];
    }

    double frac = idx - (double)lo;
    return sorted[lo] + frac * (sorted[hi] - sorted[lo]);
}

np_grade_t np_compute_grade(const np_stats_t *stats) {
    if (stats == NULL || stats->received == 0 || stats->loss_pct >= 25.0) {
        return NP_GRADE_F;
    }
    if (stats->loss_pct > 10.0 || stats->p95_ms > 400.0) {
        return NP_GRADE_D;
    }
    if (stats->loss_pct > 2.0 || stats->p95_ms > 200.0 || stats->jitter_ms > 50.0) {
        return NP_GRADE_C;
    }
    if (stats->loss_pct > 0.0 || stats->p95_ms > 100.0 || stats->jitter_ms > 25.0) {
        return NP_GRADE_B;
    }
    if (stats->p95_ms <= 35.0 && stats->jitter_ms <= 5.0) {
        return NP_GRADE_A_PLUS;
    }
    return NP_GRADE_A;
}

const char *np_grade_str(np_grade_t grade) {
    switch (grade) {
        case NP_GRADE_A_PLUS: return "A+";
        case NP_GRADE_A:      return "A";
        case NP_GRADE_B:      return "B";
        case NP_GRADE_C:      return "C";
        case NP_GRADE_D:      return "D";
        case NP_GRADE_F:      return "F";
        default:              return "F";
    }
}

void np_stats_compute(const np_sample_t *samples,
                      size_t count,
                      bool http_mode,
                      np_stats_t *out_stats) {
    if (out_stats == NULL) {
        return;
    }
    memset(out_stats, 0, sizeof(*out_stats));
    out_stats->grade = NP_GRADE_F;

    if (samples == NULL || count == 0) {
        return;
    }

    double *rtts = (double *)malloc(count * sizeof(double));
    double *ttfbs = http_mode ? (double *)malloc(count * sizeof(double)) : NULL;
    if (rtts == NULL || (http_mode && ttfbs == NULL)) {
        free(rtts);
        free(ttfbs);
        out_stats->sent = count;
        out_stats->lost = count;
        out_stats->loss_pct = 100.0;
        return;
    }

    size_t ok_count = 0;
    size_t dns_count = 0;
    size_t ttfb_count = 0;
    double rtt_sum = 0.0;
    double dns_sum = 0.0;
    double ttfb_sum = 0.0;
    double jitter_delta_sum = 0.0;
    size_t jitter_pairs = 0;
    bool have_prev_ok = false;
    double prev_rtt = 0.0;

    for (size_t i = 0; i < count; ++i) {
        const np_sample_t *s = &samples[i];

        if (s->dns_ms >= 0.0 && (s->success || s->resolved_ip[0] != '\0')) {
            dns_sum += s->dns_ms;
            dns_count++;
        }

        if (!s->success) {
            continue;
        }

        double val = s->tcp_ms < 0.0 ? 0.0 : s->tcp_ms;
        rtts[ok_count++] = val;
        rtt_sum += val;

        if (have_prev_ok) {
            jitter_delta_sum += fabs(val - prev_rtt);
            jitter_pairs++;
        }
        prev_rtt = val;
        have_prev_ok = true;

        if (http_mode && s->http_ttfb_ms >= 0.0) {
            ttfbs[ttfb_count++] = s->http_ttfb_ms;
            ttfb_sum += s->http_ttfb_ms;
            if (s->http_status > 0) {
                out_stats->last_http_status = s->http_status;
            }
        }
    }

    out_stats->sent = count;
    out_stats->received = ok_count;
    out_stats->lost = count - ok_count;
    out_stats->loss_pct = ((double)out_stats->lost / (double)count) * 100.0;
    out_stats->dns_avg_ms = (dns_count > 0) ? (dns_sum / (double)dns_count) : 0.0;

    if (ok_count > 0) {
        double mean = rtt_sum / (double)ok_count;
        double var_sum = 0.0;
        for (size_t i = 0; i < ok_count; ++i) {
            double diff = rtts[i] - mean;
            var_sum += diff * diff;
        }

        qsort(rtts, ok_count, sizeof(double), cmp_double);

        out_stats->min_ms = rtts[0];
        out_stats->max_ms = rtts[ok_count - 1];
        out_stats->mean_ms = mean;
        out_stats->stddev_ms = sqrt(var_sum / (double)ok_count);
        out_stats->jitter_ms = (jitter_pairs > 0)
                                   ? (jitter_delta_sum / (double)jitter_pairs)
                                   : 0.0;
        out_stats->p50_ms = np_percentile_sorted(rtts, ok_count, 50.0);
        out_stats->p95_ms = np_percentile_sorted(rtts, ok_count, 95.0);
        out_stats->p99_ms = np_percentile_sorted(rtts, ok_count, 99.0);
    }

    if (http_mode && ttfb_count > 0) {
        qsort(ttfbs, ttfb_count, sizeof(double), cmp_double);
        out_stats->http_ttfb_avg_ms = ttfb_sum / (double)ttfb_count;
        out_stats->http_ttfb_p95_ms = np_percentile_sorted(ttfbs, ttfb_count, 95.0);
    }

    out_stats->grade = np_compute_grade(out_stats);

    free(rtts);
    free(ttfbs);
}
