#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Fetch an HTTPS resource into one heap buffer.
//
// The buffer prefers PSRAM, starts at 8 KiB and doubles as needed; reading
// stops once max_len is reached.
//
// host        server host name (no scheme)
// path        request path, including any query string
// timeout_ms  socket timeout
// user_agent  User-Agent header, or NULL for the default
// max_len     hard cap on the body length in bytes
// out_len     optional: receives body length
// out_status  optional: receives HTTP status, 0 on transport failure
//
// Returns the body (caller frees), or NULL on connect/allocation failure.
char *net_http_get(const char *host, const char *path, uint32_t timeout_ms,
                   const char *user_agent, size_t max_len,
                   size_t *out_len, int *out_status);

#ifdef __cplusplus
}
#endif
