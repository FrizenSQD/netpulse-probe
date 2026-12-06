#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "netpulse.h"

#include <ctype.h>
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
typedef SOCKET np_socket_t;
#define NP_INVALID_SOCK INVALID_SOCKET
#define NP_CLOSE_SOCK(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
typedef int np_socket_t;
#define NP_INVALID_SOCK (-1)
#define NP_CLOSE_SOCK(s) close(s)
#endif

static bool g_net_initialized = false;

#ifdef _WIN32
static double g_qpc_freq_ms = 0.0;
#endif

int np_net_init(void) {
    if (g_net_initialized) {
        return 0;
    }
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return -1;
    }
    LARGE_INTEGER freq;
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
        g_qpc_freq_ms = (double)freq.QuadPart / 1000.0;
    } else {
        g_qpc_freq_ms = 1.0;
    }
#else
    (void)signal(SIGPIPE, SIG_IGN);
#endif
    g_net_initialized = true;
    return 0;
}

void np_net_cleanup(void) {
    if (!g_net_initialized) {
        return;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    g_net_initialized = false;
}

double np_now_ms(void) {
#ifdef _WIN32
    if (g_qpc_freq_ms <= 0.0) {
        LARGE_INTEGER freq;
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            g_qpc_freq_ms = (double)freq.QuadPart / 1000.0;
        } else {
            g_qpc_freq_ms = 1.0;
        }
    }
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / g_qpc_freq_ms;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return ((double)ts.tv_sec * 1000.0) + ((double)ts.tv_nsec / 1000000.0);
#endif
}

void np_sleep_ms(int ms) {
    if (ms <= 0) {
        return;
    }
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
#endif
}

static int get_last_sock_err(void) {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

static bool is_in_progress_err(int err) {
#ifdef _WIN32
    return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
#else
    return err == EINPROGRESS || err == EWOULDBLOCK || err == EAGAIN;
#endif
}

static void format_socket_error(int err, char *buf, size_t size) {
    if (buf == NULL || size == 0) {
        return;
    }
#ifdef _WIN32
    switch (err) {
        case WSAECONNREFUSED:
            snprintf(buf, size, "connection refused");
            return;
        case WSAETIMEDOUT:
            snprintf(buf, size, "connection timed out");
            return;
        case WSAEHOSTUNREACH:
            snprintf(buf, size, "host unreachable");
            return;
        case WSAENETUNREACH:
            snprintf(buf, size, "network unreachable");
            return;
        case WSAECONNRESET:
            snprintf(buf, size, "connection reset");
            return;
        case WSAEACCES:
            snprintf(buf, size, "permission denied");
            return;
        default:
            snprintf(buf, size, "socket error (%d)", err);
            return;
    }
#else
    switch (err) {
        case ECONNREFUSED:
            snprintf(buf, size, "connection refused");
            return;
        case ETIMEDOUT:
            snprintf(buf, size, "connection timed out");
            return;
        case EHOSTUNREACH:
            snprintf(buf, size, "host unreachable");
            return;
        case ENETUNREACH:
            snprintf(buf, size, "network unreachable");
            return;
        case ECONNRESET:
            snprintf(buf, size, "connection reset");
            return;
        case EACCES:
            snprintf(buf, size, "permission denied");
            return;
        default:
            snprintf(buf, size, "socket error (%d)", err);
            return;
    }
#endif
}

static int set_nonblocking(np_socket_t sock) {
#ifdef _WIN32
    u_long mode = 1;
    return ioctlsocket(sock, FIONBIO, &mode) == 0 ? 0 : -1;
#else
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    return fcntl(sock, F_SETFL, flags | O_NONBLOCK) == 0 ? 0 : -1;
#endif
}

static void format_sockaddr_ip(const struct sockaddr *sa, char *buf, size_t size) {
    if (buf == NULL || size == 0) {
        return;
    }
    buf[0] = '\0';
    if (sa == NULL) {
        return;
    }
    if (sa->sa_family == AF_INET) {
        const struct sockaddr_in *sin = (const struct sockaddr_in *)sa;
        (void)inet_ntop(AF_INET, &sin->sin_addr, buf, (socklen_t)size);
    } else if (sa->sa_family == AF_INET6) {
        const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)sa;
        (void)inet_ntop(AF_INET6, &sin6->sin6_addr, buf, (socklen_t)size);
    }
}

static void fill_timeval(double ms, struct timeval *tv) {
    if (ms < 1.0) {
        ms = 1.0;
    }
    long total_us = (long)(ms * 1000.0);
    tv->tv_sec = total_us / 1000000L;
    tv->tv_usec = total_us % 1000000L;
}

static int wait_socket(np_socket_t sock, bool for_write, bool check_except, double timeout_ms) {
#ifndef _WIN32
    if (sock >= FD_SETSIZE) {
        return -1;
    }
#endif
    fd_set rfds;
    fd_set wfds;
    fd_set efds;
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    FD_ZERO(&efds);

    if (for_write) {
        FD_SET(sock, &wfds);
    } else {
        FD_SET(sock, &rfds);
    }
    if (check_except) {
        FD_SET(sock, &efds);
    }

    struct timeval tv;
    fill_timeval(timeout_ms, &tv);

#ifdef _WIN32
    int nfds = 0;
#else
    int nfds = sock + 1;
#endif

    return select(nfds,
                  for_write ? NULL : &rfds,
                  for_write ? &wfds : NULL,
                  check_except ? &efds : NULL,
                  &tv);
}

static int parse_http_status_line(const char *buf, size_t len) {
    if (buf == NULL || len < 12) {
        return 0;
    }
    if (strncmp(buf, "HTTP/", 5) != 0) {
        return 0;
    }
    size_t i = 5;
    while (i < len && buf[i] != ' ' && buf[i] != '\r' && buf[i] != '\n') {
        i++;
    }
    while (i < len && buf[i] == ' ') {
        i++;
    }
    if (i + 3 > len) {
        return 0;
    }
    if (!isdigit((unsigned char)buf[i]) ||
        !isdigit((unsigned char)buf[i + 1]) ||
        !isdigit((unsigned char)buf[i + 2])) {
        return 0;
    }
    int code = (buf[i] - '0') * 100 + (buf[i + 1] - '0') * 10 + (buf[i + 2] - '0');
    if (code < 100 || code > 599) {
        return 0;
    }
    return code;
}

static int probe_http_head(np_socket_t sock,
                           const np_target_t *target,
                           double deadline_ms,
                           np_sample_t *out_sample) {
    char host_hdr[NP_MAX_HOST_LEN + 16];
    bool is_ipv6_literal = (strchr(target->host, ':') != NULL);
    if (is_ipv6_literal) {
        if (target->port != NP_DEFAULT_HTTP_PORT) {
            snprintf(host_hdr, sizeof(host_hdr), "[%s]:%u", target->host, (unsigned)target->port);
        } else {
            snprintf(host_hdr, sizeof(host_hdr), "[%s]", target->host);
        }
    } else {
        if (target->port != NP_DEFAULT_HTTP_PORT) {
            snprintf(host_hdr, sizeof(host_hdr), "%s:%u", target->host, (unsigned)target->port);
        } else {
            snprintf(host_hdr, sizeof(host_hdr), "%s", target->host);
        }
    }

    const char *path = (target->path[0] != '\0') ? target->path : "/";
    char req[1024];
    int req_len = snprintf(req, sizeof(req),
                           "HEAD %s HTTP/1.1\r\n"
                           "Host: %s\r\n"
                           "User-Agent: netpulse-probe/%s\r\n"
                           "Accept: */*\r\n"
                           "Connection: close\r\n"
                           "\r\n",
                           path, host_hdr, NP_VERSION);
    if (req_len <= 0 || (size_t)req_len >= sizeof(req)) {
        snprintf(out_sample->error, sizeof(out_sample->error), "HTTP request too long");
        return -1;
    }

    double t_http_start = np_now_ms();
    size_t sent_total = 0;

    while (sent_total < (size_t)req_len) {
        double rem = deadline_ms - np_now_ms();
        if (rem <= 0.0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "HTTP send timed out");
            return -1;
        }
        int sel = wait_socket(sock, true, true, rem);
        if (sel == 0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "HTTP send timed out");
            return -1;
        }
        if (sel < 0) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            return -1;
        }
        int n = (int)send(sock, req + sent_total, (int)((size_t)req_len - sent_total), 0);
        if (n > 0) {
            sent_total += (size_t)n;
        } else if (n < 0) {
            int err = get_last_sock_err();
            if (is_in_progress_err(err)) {
                continue;
            }
            format_socket_error(err, out_sample->error, sizeof(out_sample->error));
            return -1;
        } else {
            snprintf(out_sample->error, sizeof(out_sample->error), "HTTP connection closed on send");
            return -1;
        }
    }

    char resp[512];
    size_t resp_len = 0;
    bool got_first_byte = false;

    while (resp_len < sizeof(resp) - 1) {
        double rem = deadline_ms - np_now_ms();
        if (rem <= 0.0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "HTTP TTFB timed out");
            return -1;
        }
        int sel = wait_socket(sock, false, true, rem);
        if (sel == 0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "HTTP TTFB timed out");
            return -1;
        }
        if (sel < 0) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            return -1;
        }
        int n = (int)recv(sock, resp + resp_len, (int)(sizeof(resp) - 1 - resp_len), 0);
        if (n > 0) {
            if (!got_first_byte) {
                double ttfb = np_now_ms() - t_http_start;
                out_sample->http_ttfb_ms = (ttfb < 0.0) ? 0.0 : ttfb;
                got_first_byte = true;
            }
            resp_len += (size_t)n;
            resp[resp_len] = '\0';
            if (memchr(resp, '\n', resp_len) != NULL || resp_len >= 16) {
                break;
            }
        } else if (n == 0) {
            break;
        } else {
            int err = get_last_sock_err();
            if (is_in_progress_err(err)) {
                continue;
            }
            format_socket_error(err, out_sample->error, sizeof(out_sample->error));
            return -1;
        }
    }

    if (!got_first_byte || resp_len == 0) {
        snprintf(out_sample->error, sizeof(out_sample->error), "empty HTTP response");
        return -1;
    }

    int status = parse_http_status_line(resp, resp_len);
    if (status == 0) {
        snprintf(out_sample->error, sizeof(out_sample->error), "invalid HTTP response");
        return -1;
    }

    out_sample->http_status = status;
    return 0;
}

int np_probe_once(const np_target_t *target,
                  int seq,
                  int timeout_ms,
                  bool http_mode,
                  np_sample_t *out_sample) {
    if (target == NULL || out_sample == NULL) {
        return -1;
    }

    memset(out_sample, 0, sizeof(*out_sample));
    out_sample->seq = seq;
    out_sample->success = false;
    out_sample->dns_ms = 0.0;
    out_sample->tcp_ms = 0.0;
    out_sample->http_ttfb_ms = -1.0;
    out_sample->http_status = 0;

    if (timeout_ms <= 0) {
        timeout_ms = NP_DEFAULT_TIMEOUT_MS;
    }

    if (np_net_init() != 0) {
        snprintf(out_sample->error, sizeof(out_sample->error), "network initialization failed");
        return -1;
    }

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)target->port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    struct addrinfo *res = NULL;
    double t_dns_start = np_now_ms();
    int gai_rc = getaddrinfo(target->host, port_str, &hints, &res);
    double dns_elapsed = np_now_ms() - t_dns_start;
    out_sample->dns_ms = (dns_elapsed < 0.0) ? 0.0 : dns_elapsed;

    if (gai_rc != 0 || res == NULL) {
        snprintf(out_sample->error, sizeof(out_sample->error), "DNS lookup failed (%d)", gai_rc);
        if (res != NULL) {
            freeaddrinfo(res);
        }
        return -1;
    }

    double overall_deadline = np_now_ms() + (double)timeout_ms;
    np_socket_t connected_sock = NP_INVALID_SOCK;
    bool connected = false;

    for (const struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        double rem = overall_deadline - np_now_ms();
        if (rem <= 0.0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "connect timed out");
            break;
        }

        format_sockaddr_ip(ai->ai_addr, out_sample->resolved_ip, sizeof(out_sample->resolved_ip));

        np_socket_t sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == NP_INVALID_SOCK) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            continue;
        }

        if (set_nonblocking(sock) != 0) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            NP_CLOSE_SOCK(sock);
            continue;
        }

        double t_tcp_start = np_now_ms();
#ifdef _WIN32
        int rc = connect(sock, ai->ai_addr, (int)ai->ai_addrlen);
#else
        int rc = connect(sock, ai->ai_addr, ai->ai_addrlen);
#endif
        if (rc == 0) {
            double tcp_elapsed = np_now_ms() - t_tcp_start;
            out_sample->tcp_ms = (tcp_elapsed < 0.0) ? 0.0 : tcp_elapsed;
            connected_sock = sock;
            connected = true;
            break;
        }

        int err = get_last_sock_err();
        if (!is_in_progress_err(err)) {
            format_socket_error(err, out_sample->error, sizeof(out_sample->error));
            NP_CLOSE_SOCK(sock);
            continue;
        }

        rem = overall_deadline - np_now_ms();
        if (rem <= 0.0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "connect timed out");
            NP_CLOSE_SOCK(sock);
            break;
        }

        int sel = wait_socket(sock, true, true, rem);
        if (sel == 0) {
            snprintf(out_sample->error, sizeof(out_sample->error), "connect timed out");
            NP_CLOSE_SOCK(sock);
            continue;
        }
        if (sel < 0) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            NP_CLOSE_SOCK(sock);
            continue;
        }

        int so_err = 0;
        socklen_t so_len = (socklen_t)sizeof(so_err);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&so_err, &so_len) != 0) {
            format_socket_error(get_last_sock_err(), out_sample->error, sizeof(out_sample->error));
            NP_CLOSE_SOCK(sock);
            continue;
        }

        if (so_err != 0) {
            format_socket_error(so_err, out_sample->error, sizeof(out_sample->error));
            NP_CLOSE_SOCK(sock);
            continue;
        }

        double tcp_elapsed = np_now_ms() - t_tcp_start;
        out_sample->tcp_ms = (tcp_elapsed < 0.0) ? 0.0 : tcp_elapsed;
        connected_sock = sock;
        connected = true;
        break;
    }

    freeaddrinfo(res);

    if (!connected || connected_sock == NP_INVALID_SOCK) {
        if (out_sample->error[0] == '\0') {
            snprintf(out_sample->error, sizeof(out_sample->error), "connect failed");
        }
        return -1;
    }

    out_sample->error[0] = '\0';

    if (http_mode) {
        int http_rc = probe_http_head(connected_sock, target, overall_deadline, out_sample);
        NP_CLOSE_SOCK(connected_sock);
        if (http_rc != 0) {
            out_sample->success = false;
            return -1;
        }
    } else {
        NP_CLOSE_SOCK(connected_sock);
    }

    out_sample->success = true;
    return 0;
}

int np_run_target(const np_target_t *target,
                  const np_options_t *opts,
                  np_target_report_t *out_report) {
    if (target == NULL || opts == NULL || out_report == NULL) {
        return -1;
    }

    memset(out_report, 0, sizeof(*out_report));
    out_report->target = *target;

    size_t count = (opts->count > 0) ? (size_t)opts->count : (size_t)NP_DEFAULT_COUNT;
    out_report->samples = (np_sample_t *)calloc(count, sizeof(np_sample_t));
    if (out_report->samples == NULL) {
        return -1;
    }
    out_report->sample_count = count;

    for (size_t i = 0; i < count; ++i) {
        (void)np_probe_once(target,
                            (int)(i + 1),
                            opts->timeout_ms,
                            opts->http_mode,
                            &out_report->samples[i]);

        if (out_report->resolved_ip[0] == '\0' &&
            out_report->samples[i].resolved_ip[0] != '\0') {
            snprintf(out_report->resolved_ip,
                     sizeof(out_report->resolved_ip),
                     "%s",
                     out_report->samples[i].resolved_ip);
        }

        if (i + 1 < count && opts->interval_ms > 0) {
            np_sleep_ms(opts->interval_ms);
        }
    }

    np_stats_compute(out_report->samples, count, opts->http_mode, &out_report->stats);
    return 0;
}

void np_report_free(np_target_report_t *report) {
    if (report == NULL) {
        return;
    }
    free(report->samples);
    report->samples = NULL;
    report->sample_count = 0;
}
