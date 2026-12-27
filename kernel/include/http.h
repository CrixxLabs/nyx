#ifndef NYX_HTTP_H
#define NYX_HTTP_H

#include <stdint.h>
#include <stddef.h>

#define HTTP_MAX_HOST     96
#define HTTP_MAX_PATH     128
#define HTTP_MAX_STATUS   64
#define HTTP_MAX_HEADERS  256

typedef struct http_url {
    char     host[HTTP_MAX_HOST];
    uint16_t port;
    char     path[HTTP_MAX_PATH];
} http_url_t;

typedef struct http_response {
    uint32_t resolved_ip;
    int      status_code;
    int      redirect_https;
    char     location[HTTP_MAX_PATH];
    char     status_line[HTTP_MAX_STATUS];
    char     headers_summary[HTTP_MAX_HEADERS];
    size_t   body_len;
    size_t   total_bytes;
} http_response_t;

/* Parses http://host[:port]/path. Returns 0 on success, -2 if https://, -1 invalid. */
int http_parse_url(const char *url, http_url_t *out);

/* Performs HTTP/1.0 GET request over Nyx's TCP/IP stack (CAP_NET gated). */
int http_get(const char *url, http_response_t *out, char *body_buf, size_t body_cap);

#endif /* NYX_HTTP_H */
