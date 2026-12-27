#include "http.h"
#include "net.h"

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void *memset(void *s, int c, size_t n);

static size_t h_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static int h_starts_with(const char *s, const char *p) {
    while (*p) {
        if (*s != *p) return 0;
        s++;
        p++;
    }
    return 1;
}

static int h_strncase_starts(const char *s, const char *p) {
    while (*p) {
        char a = *s;
        char b = *p;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return 0;
        s++;
        p++;
    }
    return 1;
}

static void h_append(char *dst, size_t cap, size_t *pos, const char *s) {
    while (*s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = '\0';
}

int http_parse_url(const char *url, http_url_t *out) {
    if (!url || !out || url[0] == '\0') return -1;
    memset(out, 0, sizeof(*out));
    out->port = 80;

    const char *p = url;
    if (h_starts_with(p, "https://")) {
        return -2; /* TLS not yet supported in v0.2 */
    }
    if (h_starts_with(p, "http://")) {
        p += 7;
    }

    /* Host */
    size_t hi = 0;
    while (*p && *p != '/' && *p != ':') {
        if (hi + 1 >= HTTP_MAX_HOST) return -1;
        out->host[hi++] = *p++;
    }
    out->host[hi] = '\0';
    if (hi == 0) return -1;

    /* Optional :port */
    if (*p == ':') {
        p++;
        uint32_t port = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            port = port * 10 + (uint32_t)(*p - '0');
            if (port > 65535) return -1;
            digits++;
            p++;
        }
        if (digits == 0 || port == 0) return -1;
        out->port = (uint16_t)port;
    }

    /* Path (default "/") */
    if (*p == '/') {
        size_t pi = 0;
        while (*p && pi + 1 < HTTP_MAX_PATH) {
            out->path[pi++] = *p++;
        }
        out->path[pi] = '\0';
    } else {
        out->path[0] = '/';
        out->path[1] = '\0';
    }

    return 0;
}

static char g_http_raw[4096];

static int parse_status_code(const char *status_line) {
    const char *p = status_line;
    while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    int code = 0;
    for (int i = 0; i < 3 && p[i] >= '0' && p[i] <= '9'; i++) {
        code = code * 10 + (p[i] - '0');
    }
    return code;
}

static void extract_header_summary(const char *hdrs, size_t hdrs_len, char *out, size_t cap,
                                   char *out_loc, size_t loc_cap) {
    size_t out_pos = 0;
    out[0] = '\0';
    if (out_loc && loc_cap > 0) out_loc[0] = '\0';
    size_t i = 0;

    while (i < hdrs_len) {
        size_t line_start = i;
        while (i < hdrs_len && hdrs[i] != '\n') i++;
        size_t line_end = i;
        if (line_end > line_start && hdrs[line_end - 1] == '\r') line_end--;
        if (i < hdrs_len && hdrs[i] == '\n') i++;

        if (line_end <= line_start) continue;

        char line[160];
        size_t len = line_end - line_start;
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, hdrs + line_start, len);
        line[len] = '\0';

        if (h_strncase_starts(line, "location:") && out_loc && loc_cap > 0) {
            const char *val = line + 9;
            while (*val == ' ' || *val == '\t') val++;
            size_t lp = 0;
            while (val[lp] && lp + 1 < loc_cap) { out_loc[lp] = val[lp]; lp++; }
            out_loc[lp] = '\0';
        }

        if (h_strncase_starts(line, "content-type:") ||
            h_strncase_starts(line, "content-length:") ||
            h_strncase_starts(line, "server:") ||
            h_strncase_starts(line, "location:")) {
            h_append(out, cap, &out_pos, "    ");
            h_append(out, cap, &out_pos, line);
            h_append(out, cap, &out_pos, "\n");
        }
    }
}

int http_get(const char *url, http_response_t *out, char *body_buf, size_t body_cap) {
    if (!url || !out || !net_is_up()) return -1;
    memset(out, 0, sizeof(*out));
    if (body_buf && body_cap > 0) body_buf[0] = '\0';

    http_url_t parsed;
    int prc = http_parse_url(url, &parsed);
    if (prc != 0) return prc;

    uint32_t ip = 0;
    if (net_parse_ipv4(parsed.host, &ip) != 0) {
        if (net_dns_resolve(parsed.host, &ip) != 0) {
            return -3; /* DNS failed */
        }
    }
    out->resolved_ip = ip;

    if (net_tcp_connect(ip, parsed.port, 300) != 0) {
        return -4; /* TCP connect failed */
    }

    char req[384];
    size_t rpos = 0;
    req[0] = '\0';
    h_append(req, sizeof(req), &rpos, "GET ");
    h_append(req, sizeof(req), &rpos, parsed.path);
    h_append(req, sizeof(req), &rpos, " HTTP/1.0\r\nHost: ");
    h_append(req, sizeof(req), &rpos, parsed.host);
    h_append(req, sizeof(req), &rpos, "\r\nUser-Agent: NyxOS/4.2\r\nConnection: close\r\n\r\n");

    if (net_tcp_send(req, h_strlen(req)) < 0) {
        net_tcp_close();
        return -5;
    }

    size_t total = 0;
    while (total < sizeof(g_http_raw) - 1) {
        int n = net_tcp_recv(g_http_raw + total, sizeof(g_http_raw) - 1 - total, 250);
        if (n <= 0) break;
        total += (size_t)n;
    }
    g_http_raw[total] = '\0';
    out->total_bytes = total;

    net_tcp_close();

    if (total == 0) return -6;

    /* Extract status line */
    size_t sl = 0;
    while (sl < total && g_http_raw[sl] != '\r' && g_http_raw[sl] != '\n' &&
           sl + 1 < HTTP_MAX_STATUS) {
        out->status_line[sl] = g_http_raw[sl];
        sl++;
    }
    out->status_line[sl] = '\0';
    out->status_code = parse_status_code(out->status_line);

    /* Find header/body boundary ("\r\n\r\n" or "\n\n") */
    size_t body_off = total;
    size_t hdr_start = sl;
    if (hdr_start < total && g_http_raw[hdr_start] == '\r') hdr_start++;
    if (hdr_start < total && g_http_raw[hdr_start] == '\n') hdr_start++;

    size_t hdr_end = hdr_start;
    for (size_t i = hdr_start; i + 3 < total; i++) {
        if (g_http_raw[i] == '\r' && g_http_raw[i + 1] == '\n' &&
            g_http_raw[i + 2] == '\r' && g_http_raw[i + 3] == '\n') {
            hdr_end = i;
            body_off = i + 4;
            break;
        }
    }
    if (body_off == total) {
        for (size_t i = hdr_start; i + 1 < total; i++) {
            if (g_http_raw[i] == '\n' && g_http_raw[i + 1] == '\n') {
                hdr_end = i;
                body_off = i + 2;
                break;
            }
        }
    }

    if (hdr_end > hdr_start) {
        extract_header_summary(g_http_raw + hdr_start, hdr_end - hdr_start,
                               out->headers_summary, sizeof(out->headers_summary),
                               out->location, sizeof(out->location));
    }
    if ((out->status_code == 301 || out->status_code == 302 ||
         out->status_code == 303 || out->status_code == 307 ||
         out->status_code == 308) &&
        h_strncase_starts(out->location, "https://")) {
        out->redirect_https = 1;
    }

    if (body_off < total) {
        size_t blen = total - body_off;
        out->body_len = blen;
        if (body_buf && body_cap > 0) {
            size_t copy = (blen >= body_cap) ? (body_cap - 1) : blen;
            memcpy(body_buf, g_http_raw + body_off, copy);
            body_buf[copy] = '\0';
        }
    }

    return 0;
}
