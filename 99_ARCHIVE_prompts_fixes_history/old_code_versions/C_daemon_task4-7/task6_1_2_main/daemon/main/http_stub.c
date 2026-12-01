/* No-op HTTP hooks so everything links and runs without a server. A different task replaces this file. */
#include "daemon_api.h"
struct http_server { int unused; };
static struct http_server dummy;
http_server_t *http_start(daemon_t *d, const char *bind_addr, int port, char *err, size_t en)
{ (void)d; (void)bind_addr; (void)port; (void)err; (void)en; return &dummy; }
int  http_fd(const http_server_t *h) { (void)h; return -1; }
void http_service(http_server_t *h) { (void)h; }
void http_stop(http_server_t *h) { (void)h; }
