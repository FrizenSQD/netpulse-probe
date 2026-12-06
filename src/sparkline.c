#include "netpulse.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const UTF8_BLOCKS[8] = {
    "\xE2\x96\x81", /* ▁ */
    "\xE2\x96\x82", /* ▂ */
    "\xE2\x96\x83", /* ▃ */
    "\xE2\x96\x84", /* ▄ */
    "\xE2\x96\x85", /* ▅ */
    "\xE2\x96\x86", /* ▆ */
    "\xE2\x96\x87", /* ▇ */
    "\xE2\x96\x88"  /* █ */
};

static const char *const UTF8_LOSS = "\xC3\x97"; /* × */
static const char ASCII_LEVELS[8] = { '_', '.', '-', ':', '=', '+', '*', '#' };
static const char ASCII_LOSS = 'x';

static const char *latency_color_code(bool ok, double ms) {
    if (!ok) {
        return "\x1b[1;31m";
    }
    if (ms < 40.0) {
        return "\x1b[32m";
    }
    if (ms <= 120.0) {
        return "\x1b[33m";
    }
    return "\x1b[31m";
}

static bool append_str(char *buf, size_t buf_size, size_t *pos, const char *s) {
    size_t len = strlen(s);
    if (*pos + len >= buf_size) {
        return false;
    }
    memcpy(buf + *pos, s, len);
    *pos += len;
    buf[*pos] = '\0';
    return true;
}

static bool append_char(char *buf, size_t buf_size, size_t *pos, char c) {
    if (*pos + 1 >= buf_size) {
        return false;
    }
    buf[(*pos)++] = c;
    buf[*pos] = '\0';
    return true;
}

size_t np_sparkline_from_values(const double *values,
                                const bool *ok_flags,
                                size_t count,
                                bool ascii,
                                bool use_color,
                                char *buf,
                                size_t buf_size) {
    if (buf == NULL || buf_size == 0) {
        return 0;
    }
    buf[0] = '\0';

    if (values == NULL || count == 0) {
        return 0;
    }

    double min_v = 0.0;
    double max_v = 0.0;
    bool have_ok = false;

    for (size_t i = 0; i < count; ++i) {
        bool ok = (ok_flags == NULL) ? true : ok_flags[i];
        if (!ok) {
            continue;
        }
        double v = values[i] < 0.0 ? 0.0 : values[i];
        if (!have_ok) {
            min_v = v;
            max_v = v;
            have_ok = true;
        } else {
            if (v < min_v) {
                min_v = v;
            }
            if (v > max_v) {
                max_v = v;
            }
        }
    }

    double span = max_v - min_v;
    size_t pos = 0;
    const char *active_color = NULL;
    const char *reset_seq = "\x1b[0m";
    size_t reserve_reset = use_color ? strlen(reset_seq) : 0;

    for (size_t i = 0; i < count; ++i) {
        bool ok = (ok_flags == NULL) ? true : ok_flags[i];
        double v = values[i] < 0.0 ? 0.0 : values[i];

        const char *glyph = NULL;
        char ascii_glyph[2] = { 0, 0 };

        if (!ok) {
            if (ascii) {
                ascii_glyph[0] = ASCII_LOSS;
                glyph = ascii_glyph;
            } else {
                glyph = UTF8_LOSS;
            }
        } else {
            int level = 3;
            if (span >= 1e-9) {
                double norm = (v - min_v) / span;
                level = (int)floor(norm * 7.0 + 0.5);
                if (level < 0) {
                    level = 0;
                } else if (level > 7) {
                    level = 7;
                }
            }
            if (ascii) {
                ascii_glyph[0] = ASCII_LEVELS[level];
                glyph = ascii_glyph;
            } else {
                glyph = UTF8_BLOCKS[level];
            }
        }

        const char *next_color = use_color ? latency_color_code(ok, v) : NULL;
        size_t need = strlen(glyph) + reserve_reset;
        if (next_color != NULL && next_color != active_color) {
            need += strlen(next_color);
        }
        if (pos + need >= buf_size) {
            break;
        }

        if (next_color != NULL && next_color != active_color) {
            if (!append_str(buf, buf_size, &pos, next_color)) {
                break;
            }
            active_color = next_color;
        }

        if (ascii) {
            if (!append_char(buf, buf_size, &pos, glyph[0])) {
                break;
            }
        } else {
            if (!append_str(buf, buf_size, &pos, glyph)) {
                break;
            }
        }
    }

    if (active_color != NULL) {
        (void)append_str(buf, buf_size, &pos, reset_seq);
    }

    return pos;
}

size_t np_sparkline_render(const np_sample_t *samples,
                           size_t count,
                           bool ascii,
                           bool use_color,
                           char *buf,
                           size_t buf_size) {
    if (buf == NULL || buf_size == 0) {
        return 0;
    }
    buf[0] = '\0';

    if (samples == NULL || count == 0) {
        return 0;
    }

    double *vals = (double *)malloc(count * sizeof(double));
    bool *oks = (bool *)malloc(count * sizeof(bool));
    if (vals == NULL || oks == NULL) {
        free(vals);
        free(oks);
        return 0;
    }

    for (size_t i = 0; i < count; ++i) {
        vals[i] = samples[i].tcp_ms;
        oks[i] = samples[i].success;
    }

    size_t written = np_sparkline_from_values(vals, oks, count, ascii, use_color, buf, buf_size);

    free(vals);
    free(oks);
    return written;
}
