#include "http_keepalive.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "lwip/sockets.h"

static const char *TAG = "ka";

#define KA_HEADER_MAX 2048
#define KA_IO_TIMEOUT_S 8
/* Keep-alive connections are dropped by the server after ~60 s of silence.
 * Reconnecting before a request is far cheaper than writing into a dead
 * socket: that write blocks until the TCP timeout (24.5 s, 2026-12-07). */
#define KA_IDLE_LIMIT_US (20LL * 1000LL * 1000LL)

void ka_init(ka_conn_t *conn)
{
    memset(conn, 0, sizeof(*conn));
}

void ka_close(ka_conn_t *conn)
{
    if (conn->tls != NULL) {
        esp_tls_conn_destroy((esp_tls_t *)conn->tls);
        conn->tls = NULL;
    }
}

static bool ka_ensure(ka_conn_t *conn, const char *host, int port)
{
    if (conn->tls != NULL && strcmp(conn->host, host) == 0) {
        const int64_t idle_us = esp_timer_get_time() - conn->last_used_us;
        if (conn->last_used_us != 0 && idle_us > KA_IDLE_LIMIT_US) {
            ESP_LOGI(TAG, "connection idle for %lld ms, reconnecting",
                     (long long)(idle_us / 1000));
            ka_close(conn);
        } else {
            return true;
        }
    }
    ka_close(conn);
    esp_tls_cfg_t cfg = {
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = KA_IO_TIMEOUT_S * 1000,
    };
    esp_tls_t *tls = esp_tls_init();
    if (tls == NULL) {
        ESP_LOGE(TAG, "esp_tls_init failed");
        return false;
    }
    /* Keep the handshake out of the request path: this runs once per session. */
    if (esp_tls_conn_new_sync(host, strlen(host), port, &cfg, tls) != 1) {
        ESP_LOGE(TAG, "TLS connect to %s:%d failed", host, port);
        esp_tls_conn_destroy(tls);
        return false;
    }
    conn->tls = tls;
    snprintf(conn->host, sizeof(conn->host), "%s", host);
    conn->ready = true;
    ESP_LOGI(TAG, "connection to %s:%d ready", host, port);
    return true;
}

/* Warms a keep-alive connection at boot so the first real request does not pay
 * for the TLS handshake (~400 ms) on the device's latency-critical path. */
bool ka_prewarm(ka_conn_t *conn, const char *host, int port)
{
    return ka_ensure(conn, host, port);
}

bool ka_parse_url(const char *url, char *host, size_t host_size, int *port,
                  char *path, size_t path_size)
{
    const char *p = url;
    if (strncmp(p, "https://", 8) == 0) {
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        p += 7;
    }
    *port = 443;
    const char *slash = strchr(p, '/');
    const char *host_end = slash != NULL ? slash : p + strlen(p);
    const char *colon = memchr(p, ':', (size_t)(host_end - p));
    size_t host_len = (size_t)((colon != NULL ? colon : host_end) - p);
    if (host_len == 0 || host_len >= host_size) {
        return false;
    }
    memcpy(host, p, host_len);
    host[host_len] = '\0';
    if (colon != NULL) {
        *port = atoi(colon + 1);
    }
    snprintf(path, path_size, "%s", slash != NULL ? slash : "/");
    return true;
}

static int ka_write_all(ka_conn_t *conn, const void *data, size_t length)
{
    const uint8_t *cursor = (const uint8_t *)data;
    size_t remaining = length;
    while (remaining > 0) {
        const ssize_t written =
            esp_tls_conn_write((esp_tls_t *)conn->tls, cursor, remaining);
        if (written <= 0) {
            return -1;
        }
        cursor += written;
        remaining -= (size_t)written;
    }
    return 0;
}

/* Reads exactly `length` bytes. Returns false on a short read. */
static bool ka_read_exact(ka_conn_t *conn, uint8_t *dst, size_t length)
{
    size_t got = 0;
    while (got < length) {
        const ssize_t n = esp_tls_conn_read((esp_tls_t *)conn->tls, dst + got,
                                            length - got);
        if (n <= 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
}

/* Reads until the response header terminator; leaves the body in `body_start`. */
static int ka_read_headers(ka_conn_t *conn, char *header, size_t header_size,
                           size_t *body_start, size_t *body_len)
{
    size_t used = 0;
    *body_start = 0;
    *body_len = 0;
    while (used + 1 < header_size) {
        char ch;
        const ssize_t n = esp_tls_conn_read((esp_tls_t *)conn->tls, &ch, 1);
        if (n <= 0) {
            return -1;
        }
        header[used++] = ch;
        if (used >= 4 && memcmp(header + used - 4, "\r\n\r\n", 4) == 0) {
            header[used] = '\0';
            return 0;
        }
    }
    return -1;
}

static const char *ka_header_value(const char *header, const char *name)
{
    const size_t name_len = strlen(name);
    for (const char *line = header; *line != '\0';) {
        const char *eol = strstr(line, "\r\n");
        if (eol == NULL) {
            break;
        }
        if (strncasecmp(line, name, name_len) == 0 && line[name_len] == ':') {
            const char *value = line + name_len + 1;
            while (*value == ' ') {
                ++value;
            }
            return value;
        }
        line = eol + 2;
    }
    return NULL;
}

static bool ka_stream_exact(ka_conn_t *conn, size_t length, ka_body_cb cb,
                            void *ctx)
{
    uint8_t buffer[1024];
    while (length > 0) {
        const size_t want = length < sizeof(buffer) ? length : sizeof(buffer);
        if (!ka_read_exact(conn, buffer, want)) {
            return false;
        }
        if (cb != NULL && !cb(buffer, want, ctx)) {
            return false;
        }
        length -= want;
    }
    return true;
}

static bool ka_stream_chunked(ka_conn_t *conn, ka_body_cb cb, void *ctx)
{
    char line[64];
    for (;;) {
        size_t used = 0;
        for (;;) {
            char ch;
            const ssize_t n = esp_tls_conn_read((esp_tls_t *)conn->tls, &ch, 1);
            if (n <= 0) {
                return false;
            }
            if (ch == '\n') {
                break;
            }
            if (ch != '\r' && used + 1 < sizeof(line)) {
                line[used++] = ch;
            }
        }
        line[used] = '\0';
        const size_t chunk = (size_t)strtoul(line, NULL, 16);
        if (chunk == 0) {
            /* Trailer lines, then the terminating CRLF. */
            uint8_t sink[2];
            ka_read_exact(conn, sink, 2);
            return true;
        }
        if (!ka_stream_exact(conn, chunk, cb, ctx)) {
            return false;
        }
        uint8_t crlf[2];
        if (!ka_read_exact(conn, crlf, 2)) {
            return false;
        }
    }
}

int ka_post(ka_conn_t *conn, const char *host, int port, const char *path,
            const char *content_type, const char *authorization, const void *body,
            size_t body_length, ka_body_cb cb, void *ctx)
{
    if (!ka_ensure(conn, host, port)) {
        return -1;
    }

    char head[512];
    const int head_len = snprintf(
        head, sizeof(head),
        "POST %s HTTP/1.1\r\nHost: %s\r\nConnection: keep-alive\r\n"
        "Content-Type: %s\r\nContent-Length: %u\r\nAuthorization: Bearer %s\r\n"
        "\r\n",
        path, host, content_type, (unsigned)body_length, authorization);
    if (head_len <= 0 || (size_t)head_len >= sizeof(head)) {
        ka_close(conn);
        return -1;
    }

    const int64_t request_us = esp_timer_get_time();
    if (ka_write_all(conn, head, (size_t)head_len) != 0 ||
        (body_length > 0 && ka_write_all(conn, body, body_length) != 0)) {
        ESP_LOGW(TAG, "write failed, dropping the connection");
        ka_close(conn);
        return -1;
    }

    char header[KA_HEADER_MAX];
    size_t body_start = 0;
    size_t body_len = 0;
    if (ka_read_headers(conn, header, sizeof(header), &body_start, &body_len) != 0) {
        ESP_LOGW(TAG, "no response header, dropping the connection");
        ka_close(conn);
        return -1;
    }

    int status = -1;
    if (sscanf(header, "HTTP/%*d.%*d %d", &status) != 1) {
        ka_close(conn);
        return -1;
    }
    conn->status = status;
    ESP_LOGI(TAG, "response %d after %lld ms (%s)", status,
             (long long)((esp_timer_get_time() - request_us) / 1000), path);

    const char *transfer = ka_header_value(header, "Transfer-Encoding");
    const char *length_header = ka_header_value(header, "Content-Length");
    bool ok = false;
    if (transfer != NULL && strncasecmp(transfer, "chunked", 7) == 0) {
        ok = ka_stream_chunked(conn, cb, ctx);
    } else if (length_header != NULL) {
        ok = ka_stream_exact(conn, (size_t)atol(length_header), cb, ctx);
    } else {
        /* No framing: read until the server closes. */
        uint8_t buffer[1024];
        ok = true;
        for (;;) {
            const ssize_t n = esp_tls_conn_read((esp_tls_t *)conn->tls, buffer,
                                                sizeof(buffer));
            if (n <= 0) {
                break;
            }
            if (cb != NULL && !cb(buffer, (size_t)n, ctx)) {
                ok = false;
                break;
            }
        }
    }

    if (!ok) {
        ESP_LOGW(TAG, "body stream aborted, dropping the connection");
        ka_close(conn);
        return -1;
    }
    conn->last_used_us = esp_timer_get_time();
    if (strstr(header, "Connection: close") != NULL) {
        ka_close(conn);
    }
    return status;
}
