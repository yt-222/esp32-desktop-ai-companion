#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal HTTPS/1.1 client with one persistent connection.
 *
 * Why not esp_http_client: every esp_http_client_open()/close() pair tears the
 * TCP socket and the TLS session down, so a turn pays three handshakes
 * (ASR, LLM, TTS) worth ~300 ms each. Speech and TTS live on the same host and
 * the same certificate, so one connection can serve both.
 *
 * Scope: POST with a fixed body, response body either Content-Length or
 * chunked, streamed to a callback. No redirects, no TLS session resumption. */

typedef struct {
    void *tls;      /* esp_tls_t *, owned */
    char host[128];
    int64_t last_used_us;
    bool ready;     /* a handshake has completed at least once */
    int status;     /* HTTP status of the last response, set before the body */
} ka_conn_t;

/* Streams the response body; return false to abort the transfer. */
typedef bool (*ka_body_cb)(const uint8_t *data, size_t length, void *ctx);

void ka_init(ka_conn_t *conn);
void ka_close(ka_conn_t *conn);

/* Parses "https://host[:port]/path" into its pieces (path includes the slash). */
bool ka_prewarm(ka_conn_t *conn, const char *host, int port);
bool ka_parse_url(const char *url, char *host, size_t host_size, int *port,
                  char *path, size_t path_size);

/* POSTs `body` to `https://host/path`. `cb` receives the response body.
 * Returns the HTTP status code, or -1 on a transport error. A transport error
 * also closes the connection so the next call builds a fresh one (the caller
 * may retry once: a server that has been idle for a while can drop the link). */
int ka_post(ka_conn_t *conn, const char *host, int port, const char *path,
            const char *content_type, const char *authorization, const void *body,
            size_t body_length, ka_body_cb cb, void *ctx);

#ifdef __cplusplus
}
#endif
