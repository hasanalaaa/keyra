#pragma once
// pace.hpp applied to esp_http_server: one client at a time, and none for long.
// firmware/test/httpd runs this file against the real server on the host.
#include <cstdint>

#include "esp_http_server.h"

namespace keyra::api::paced {

// httpd_config_t::open_fn: every read and write of the connection is timed.
esp_err_t onOpen(httpd_handle_t server, int fd);
// Runs `handler` for one request, then reads what it left of the body.
esp_err_t handle(httpd_req_t* r, esp_err_t (*handler)(httpd_req_t*));

// A request handed to the slow worker no longer holds the HTTP task, so the
// limits stop applying: detached() before queueing it, returned() just before
// httpd_req_async_handler_complete().
void detached(httpd_req_t* r);
void returned(httpd_req_t* r);

// How long the HTTP task has been in the current request; 0 between requests.
int64_t requestMs();

}  // namespace keyra::api::paced
