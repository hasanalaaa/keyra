#include "paced.hpp"

#include <sys/socket.h>

#include <array>
#include <atomic>
#include <cerrno>

#include "esp_timer.h"
#include "pace.hpp"
#include "sdkconfig.h"

namespace keyra::api::paced {
namespace {

// A refused body is skipped at the rate readBody() asks of an accepted one.
constexpr int64_t kSkipRate = 32 * 1024;

std::array<ConnPace, CONFIG_LWIP_MAX_SOCKETS> g_conns;  // by socket number
std::atomic<int64_t> g_requestSince{0};

int64_t nowMs() { return esp_timer_get_time() / 1000; }

ConnPace* connFor(int fd) {
  const int i = fd - LWIP_SOCKET_OFFSET;
  return i >= 0 && i < static_cast<int>(g_conns.size()) ? &g_conns[i] : nullptr;
}

int socketError() { return errno == EAGAIN || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL; }

int pacedRecv(httpd_handle_t, int fd, char* buf, size_t len, int flags) {
  ConnPace* c = connFor(fd);
  if (c && !c->mayRead(nowMs())) return HTTPD_SOCK_ERR_FAIL;
  const int n = recv(fd, buf, len, flags);
  return n < 0 ? socketError() : n;
}

int pacedSend(httpd_handle_t, int fd, const char* buf, size_t len, int flags) {
  ConnPace* c = connFor(fd);
  if (c && !c->mayWrite(nowMs())) return HTTPD_SOCK_ERR_FAIL;
  const int n = send(fd, buf, len, flags);
  if (n < 0) return socketError();
  if (c) c->wrote(static_cast<size_t>(n));
  return n;
}

// esp_http_server would read on for as long as the client cares to send.
esp_err_t skipBody(httpd_req_t* r) {
  Pace pace(ConnPace::kHeadMs, kSkipRate);
  char buf[256];
  while (pace.allows(nowMs())) {
    const int n = httpd_req_recv(r, buf, sizeof buf);
    if (n == 0) return ESP_OK;
    if (n < 0) return ESP_FAIL;
    pace.moved(static_cast<size_t>(n));
  }
  return ESP_FAIL;
}

}  // namespace

esp_err_t onOpen(httpd_handle_t server, int fd) {
  if (ConnPace* c = connFor(fd)) c->opened();
  httpd_sess_set_recv_override(server, fd, pacedRecv);
  httpd_sess_set_send_override(server, fd, pacedSend);
  return ESP_OK;
}

esp_err_t handle(httpd_req_t* r, esp_err_t (*handler)(httpd_req_t*)) {
  ConnPace* c = connFor(httpd_req_to_sockfd(r));
  g_requestSince = nowMs();
  if (c) c->handlerEntered();
  esp_err_t err = handler(r);
  if (err == ESP_OK) err = skipBody(r);
  if (c) c->handlerLeft();
  g_requestSince = 0;
  return err;
}

void detached(httpd_req_t* r) {
  if (ConnPace* c = connFor(httpd_req_to_sockfd(r))) c->detached();
}

void returned(httpd_req_t* r) {
  if (ConnPace* c = connFor(httpd_req_to_sockfd(r))) c->returned();
}

int64_t requestMs() {
  const int64_t since = g_requestSince;
  return since == 0 ? 0 : nowMs() - since;
}

}  // namespace keyra::api::paced
