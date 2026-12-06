#include "netpulse.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err_buf, size_t err_size, const char *msg) {
    if (err_buf != NULL && err_size > 0) {
        snprintf(err_buf, err_size, "%s", msg);
    }
}

void np_options_init(np_options_t *opts) {
    if (opts == NULL) {
        return;
    }
    memset(opts, 0, sizeof(*opts));
    opts->count = NP_DEFAULT_COUNT;
    opts->interval_ms = NP_DEFAULT_INTERVAL_MS;
    opts->timeout_ms = NP_DEFAULT_TIMEOUT_MS;
    opts->http_mode = false;
    snprintf(opts->http_path, sizeof(opts->http_path), "/");
    opts->format = NP_FMT_TABLE;
    opts->ascii_sparkline = false;
    opts->no_color = false;
    opts->quiet = false;
    opts->show_help = false;
    opts->show_version = false;
}

static bool parse_port_str(const char *s, uint16_t *out_port) {
    if (s == NULL || *s == '\0') {
        return false;
    }
    for (const char *p = s; *p != '\0'; ++p) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
    }
    errno = 0;
    char *end = NULL;
    unsigned long val = strtoul(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || val < 1 || val > 65535) {
        return false;
    }
    *out_port = (uint16_t)val;
    return true;
}

static bool parse_int_range(const char *s, int min_v, int max_v, int *out_val) {
    if (s == NULL || *s == '\0') {
        return false;
    }
    for (const char *p = s; *p != '\0'; ++p) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
    }
    errno = 0;
    char *end = NULL;
    long val = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || val < min_v || val > max_v) {
        return false;
    }
    *out_val = (int)val;
    return true;
}

static bool validate_host_chars(const char *host) {
    if (host == NULL || host[0] == '\0') {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)host; *p != '\0'; ++p) {
        if (isspace(*p) || *p < 0x21 || *p == '/' || *p == '[' || *p == ']') {
            return false;
        }
    }
    return true;
}

int np_parse_target(const char *input,
                    uint16_t default_port,
                    np_target_t *out_target,
                    char *err_buf,
                    size_t err_size) {
    if (input == NULL || *input == '\0' || out_target == NULL) {
        set_err(err_buf, err_size, "target cannot be empty");
        return -1;
    }

    memset(out_target, 0, sizeof(*out_target));
    snprintf(out_target->raw, sizeof(out_target->raw), "%s", input);
    snprintf(out_target->path, sizeof(out_target->path), "/");
    out_target->port = default_port;
    out_target->port_explicit = false;

    const char *cursor = input;
    if (strncmp(cursor, "http://", 7) == 0) {
        cursor += 7;
        out_target->port = NP_DEFAULT_HTTP_PORT;
    } else if (strncmp(cursor, "https://", 8) == 0) {
        cursor += 8;
        out_target->port = NP_DEFAULT_PORT;
    }

    const char *slash = strchr(cursor, '/');
    size_t auth_len = (slash != NULL) ? (size_t)(slash - cursor) : strlen(cursor);
    if (slash != NULL) {
        if (strlen(slash) >= sizeof(out_target->path)) {
            set_err(err_buf, err_size, "target path is too long");
            return -1;
        }
        snprintf(out_target->path, sizeof(out_target->path), "%s", slash);
    }

    if (auth_len == 0 || auth_len >= NP_MAX_HOST_LEN) {
        set_err(err_buf, err_size, "invalid target host length");
        return -1;
    }

    char authority[NP_MAX_HOST_LEN];
    memcpy(authority, cursor, auth_len);
    authority[auth_len] = '\0';

    if (authority[0] == '[') {
        /* Bracketed IPv6: [::1] or [::1]:8080 */
        char *close_br = strchr(authority, ']');
        if (close_br == NULL) {
            set_err(err_buf, err_size, "missing closing ']' in IPv6 target");
            return -1;
        }
        size_t host_len = (size_t)(close_br - (authority + 1));
        if (host_len == 0 || host_len >= sizeof(out_target->host)) {
            set_err(err_buf, err_size, "empty IPv6 address inside brackets");
            return -1;
        }
        memcpy(out_target->host, authority + 1, host_len);
        out_target->host[host_len] = '\0';

        if (close_br[1] == ':') {
            uint16_t p = 0;
            if (!parse_port_str(close_br + 2, &p)) {
                set_err(err_buf, err_size, "invalid port number (expected 1-65535)");
                return -1;
            }
            out_target->port = p;
            out_target->port_explicit = true;
        } else if (close_br[1] != '\0') {
            set_err(err_buf, err_size, "unexpected characters after IPv6 closing ']'");
            return -1;
        }
    } else {
        /* Count colons to distinguish host:port from bare IPv6 address */
        size_t colon_count = 0;
        const char *last_colon = NULL;
        for (const char *p = authority; *p != '\0'; ++p) {
            if (*p == ':') {
                colon_count++;
                last_colon = p;
            }
        }

        if (colon_count == 1 && last_colon != NULL) {
            size_t host_len = (size_t)(last_colon - authority);
            if (host_len == 0 || host_len >= sizeof(out_target->host)) {
                set_err(err_buf, err_size, "missing host before ':port'");
                return -1;
            }
            memcpy(out_target->host, authority, host_len);
            out_target->host[host_len] = '\0';

            uint16_t p = 0;
            if (!parse_port_str(last_colon + 1, &p)) {
                set_err(err_buf, err_size, "invalid port number (expected 1-65535)");
                return -1;
            }
            out_target->port = p;
            out_target->port_explicit = true;
        } else {
            snprintf(out_target->host, sizeof(out_target->host), "%s", authority);
        }
    }

    if (!validate_host_chars(out_target->host)) {
        set_err(err_buf, err_size, "target host contains invalid characters");
        return -1;
    }

    return 0;
}

static int add_target_str(np_options_t *opts,
                          const char *spec,
                          char *err_buf,
                          size_t err_size) {
    if (opts->target_count >= NP_MAX_TARGETS) {
        set_err(err_buf, err_size, "too many targets (maximum is 64)");
        return -1;
    }
    uint16_t def_port = opts->http_mode ? NP_DEFAULT_HTTP_PORT : NP_DEFAULT_PORT;
    np_target_t t;
    if (np_parse_target(spec, def_port, &t, err_buf, err_size) != 0) {
        return -1;
    }
    opts->targets[opts->target_count++] = t;
    return 0;
}

int np_apply_preset(const char *preset_name,
                    np_options_t *opts,
                    char *err_buf,
                    size_t err_size) {
    static const char *const PRESET_GLOBAL[] = {
        "1.1.1.1:443",
        "8.8.8.8:443",
        "9.9.9.9:443",
        "github.com:443",
        "cloudflare.com:443"
    };
    static const char *const PRESET_DNS[] = {
        "1.1.1.1:443",
        "1.0.0.1:443",
        "8.8.8.8:443",
        "8.8.4.4:443",
        "9.9.9.9:443"
    };
    static const char *const PRESET_DEV[] = {
        "github.com:443",
        "registry.npmjs.org:443",
        "pypi.org:443",
        "crates.io:443"
    };

    if (preset_name == NULL || opts == NULL) {
        set_err(err_buf, err_size, "preset name cannot be empty");
        return -1;
    }

    const char *const *list = NULL;
    size_t n = 0;

    if (strcmp(preset_name, "global") == 0) {
        list = PRESET_GLOBAL;
        n = sizeof(PRESET_GLOBAL) / sizeof(PRESET_GLOBAL[0]);
    } else if (strcmp(preset_name, "dns") == 0) {
        list = PRESET_DNS;
        n = sizeof(PRESET_DNS) / sizeof(PRESET_DNS[0]);
    } else if (strcmp(preset_name, "dev") == 0) {
        list = PRESET_DEV;
        n = sizeof(PRESET_DEV) / sizeof(PRESET_DEV[0]);
    } else {
        set_err(err_buf, err_size, "unknown preset (available: global, dns, dev)");
        return -1;
    }

    snprintf(opts->preset_name, sizeof(opts->preset_name), "%s", preset_name);
    for (size_t i = 0; i < n; ++i) {
        if (add_target_str(opts, list[i], err_buf, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}

int np_parse_args(int argc,
                  char **argv,
                  np_options_t *opts,
                  char *err_buf,
                  size_t err_size) {
    if (opts == NULL) {
        return -1;
    }
    np_options_init(opts);

    bool custom_path_set = false;
    bool positional_only = false;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];

        if (!positional_only && strcmp(arg, "--") == 0) {
            positional_only = true;
            continue;
        }

        if (!positional_only && arg[0] == '-' && arg[1] != '\0') {
            if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
                opts->show_help = true;
                return 0;
            }
            if (strcmp(arg, "-V") == 0 || strcmp(arg, "--version") == 0) {
                opts->show_version = true;
                return 0;
            }
            if (strcmp(arg, "-c") == 0 || strcmp(arg, "--count") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --count requires a value");
                    return -1;
                }
                if (!parse_int_range(argv[++i], 1, NP_MAX_COUNT, &opts->count)) {
                    set_err(err_buf, err_size, "invalid --count (expected 1-1000)");
                    return -1;
                }
                continue;
            }
            if (strcmp(arg, "-i") == 0 || strcmp(arg, "--interval") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --interval requires a value");
                    return -1;
                }
                if (!parse_int_range(argv[++i], 0, 60000, &opts->interval_ms)) {
                    set_err(err_buf, err_size, "invalid --interval (expected 0-60000 ms)");
                    return -1;
                }
                continue;
            }
            if (strcmp(arg, "-t") == 0 || strcmp(arg, "--timeout") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --timeout requires a value");
                    return -1;
                }
                if (!parse_int_range(argv[++i], 50, 60000, &opts->timeout_ms)) {
                    set_err(err_buf, err_size, "invalid --timeout (expected 50-60000 ms)");
                    return -1;
                }
                continue;
            }
            if (strcmp(arg, "--http") == 0) {
                opts->http_mode = true;
                continue;
            }
            if (strcmp(arg, "--path") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --path requires a value");
                    return -1;
                }
                const char *p = argv[++i];
                if (p[0] != '/' || strlen(p) >= sizeof(opts->http_path)) {
                    set_err(err_buf, err_size, "invalid --path (must start with '/')");
                    return -1;
                }
                snprintf(opts->http_path, sizeof(opts->http_path), "%s", p);
                custom_path_set = true;
                continue;
            }
            if (strcmp(arg, "--preset") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --preset requires a name (global, dns, dev)");
                    return -1;
                }
                if (np_apply_preset(argv[++i], opts, err_buf, err_size) != 0) {
                    return -1;
                }
                continue;
            }
            if (strcmp(arg, "--json") == 0) {
                opts->format = NP_FMT_JSON;
                continue;
            }
            if (strcmp(arg, "--csv") == 0) {
                opts->format = NP_FMT_CSV;
                continue;
            }
            if (strcmp(arg, "--ascii") == 0) {
                opts->ascii_sparkline = true;
                continue;
            }
            if (strcmp(arg, "--no-color") == 0) {
                opts->no_color = true;
                continue;
            }
            if (strcmp(arg, "-q") == 0 || strcmp(arg, "--quiet") == 0) {
                opts->quiet = true;
                continue;
            }
            if (strcmp(arg, "-o") == 0 || strcmp(arg, "--out") == 0) {
                if (i + 1 >= argc) {
                    set_err(err_buf, err_size, "option --out requires a file path");
                    return -1;
                }
                const char *path = argv[++i];
                if (path[0] == '\0' || strlen(path) >= sizeof(opts->out_file)) {
                    set_err(err_buf, err_size, "invalid --out file path");
                    return -1;
                }
                snprintf(opts->out_file, sizeof(opts->out_file), "%s", path);
                continue;
            }

            if (err_buf != NULL && err_size > 0) {
                snprintf(err_buf, err_size, "unknown option: %.64s", arg);
            }
            return -1;
        }

        if (add_target_str(opts, arg, err_buf, err_size) != 0) {
            return -1;
        }
    }

    if (opts->target_count == 0) {
        set_err(err_buf, err_size,
                "no targets specified (pass host[:port] or --preset global|dns|dev; see --help)");
        return -1;
    }

    /* Reconcile implicit ports and --path if --http was passed after targets */
    for (size_t i = 0; i < opts->target_count; ++i) {
        if (opts->http_mode && !opts->targets[i].port_explicit &&
            strncmp(opts->targets[i].raw, "https://", 8) != 0) {
            opts->targets[i].port = NP_DEFAULT_HTTP_PORT;
        }
        if (custom_path_set) {
            snprintf(opts->targets[i].path, sizeof(opts->targets[i].path), "%s", opts->http_path);
        }
    }

    return 0;
}

void np_print_version(FILE *out) {
    fprintf(out, "netpulse-probe %s\n", NP_VERSION);
}

void np_print_help(FILE *out) {
    fprintf(out,
            "netpulse-probe %s - Ultra-fast native network & VPN diagnostics CLI\n"
            "\n"
            "USAGE:\n"
            "  netpulse-probe <host[:port]> [host2[:port] ...] [OPTIONS]\n"
            "  netpulse-probe --preset <global|dns|dev> [OPTIONS]\n"
            "\n"
            "OPTIONS:\n"
            "  -c, --count <N>        Number of probes per target (1-1000, default: %d)\n"
            "  -i, --interval <MS>    Delay between probes in ms (0-60000, default: %d)\n"
            "  -t, --timeout <MS>     Connect/HTTP timeout in ms (50-60000, default: %d)\n"
            "      --http             Send plain HTTP/1.1 HEAD request & measure TTFB (default port 80)\n"
            "      --path <PATH>      HTTP request path for --http mode (default: /)\n"
            "      --preset <NAME>    Use built-in target preset: global, dns, dev\n"
            "      --json             Output structured JSON report\n"
            "      --csv              Output RFC-4180 CSV report\n"
            "      --ascii            Render ASCII sparklines instead of UTF-8 blocks\n"
            "      --no-color         Disable ANSI terminal colors\n"
            "  -q, --quiet            Minimal table output (omit header and summary)\n"
            "  -o, --out <FILE>       Write output report to file\n"
            "  -V, --version          Print version information\n"
            "  -h, --help             Show this help message\n"
            "\n"
            "EXAMPLES:\n"
            "  netpulse-probe 1.1.1.1:443 github.com:443 -c 10\n"
            "  netpulse-probe --preset global -c 8 --json --out report.json\n"
            "  netpulse-probe example.com:80 --http --path / -c 5\n"
            "  netpulse-probe [::1]:8080 -c 5 --ascii --no-color\n",
            NP_VERSION,
            NP_DEFAULT_COUNT,
            NP_DEFAULT_INTERVAL_MS,
            NP_DEFAULT_TIMEOUT_MS);
}
