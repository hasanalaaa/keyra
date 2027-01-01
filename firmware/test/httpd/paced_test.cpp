// Slow clients against the real esp_http_server with Keyra's configuration:
// an honest request must get through while each of them is at it.
#include <arpa/inet.h>
#include <esp_http_server.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>

#include "esp_timer.h"
#include "paced.hpp"

using namespace keyra::api;

namespace {

constexpr int kPort = 18473;
constexpr double kHoldS = 25;    // how long a slow client keeps going
constexpr double kHeadS = 9;     // the 5 s limit, plus one 5 s socket wait at most
constexpr double kAnswerS = 17;  // the 10 s limit, the bytes taken, one socket wait
bool g_paced = true;
int g_failed = 0;
const std::string g_big(8 * 1024 * 1024, 'x');
std::atomic<int> g_crawlFd{-1};  // the connection whose client takes 1 KB a second

double now() { return esp_timer_get_time() / 1e6; }
void nap(double s) { usleep(static_cast<useconds_t>(s * 1e6)); }

void check(const char* what, bool ok, double seconds) {
  std::printf("%s  %-58s %5.1f s\n", ok ? "ok  " : "FAIL", what, seconds);
  std::fflush(stdout);
  if (!ok) ++g_failed;
}

// ---- server ----

void worker(httpd_req_t* r) {  // like slowWorker(): reads a body at its own pace
  char buf[64];
  size_t got = 0;
  while (got < r->content_len) {
    const int n = httpd_req_recv(r, buf, sizeof buf);
    if (n <= 0) break;
    got += static_cast<size_t>(n);
  }
  httpd_resp_sendstr(r, got == r->content_len ? "whole" : "cut");
  if (g_paced) paced::returned(r);
  httpd_req_async_handler_complete(r);
}

esp_err_t any(httpd_req_t* r) {
  g_crawlFd = -1;  // the crawler was dropped and its number may be this client's now
  if (std::strcmp(r->uri, "/worker") == 0) {
    httpd_req_t* copy = nullptr;
    if (httpd_req_async_handler_begin(r, &copy) != ESP_OK) return ESP_FAIL;
    if (g_paced) paced::detached(copy);
    std::thread(worker, copy).detach();
    return ESP_OK;
  }
  if (std::strcmp(r->uri, "/crawl") == 0) {
    g_crawlFd = httpd_req_to_sockfd(r);
    return httpd_resp_send(r, g_big.data(), kHoldS * 1024);
  }
  if (std::strcmp(r->uri, "/big") == 0) return httpd_resp_send(r, g_big.data(), static_cast<ssize_t>(g_big.size()));
  return httpd_resp_sendstr(r, "hello");  // leaves any body unread, like a refusal
}
esp_err_t pacedAny(httpd_req_t* r) { return paced::handle(r, any); }

bool startServer() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();  // then as in server.cpp
  cfg.server_port = kPort;
  cfg.ctrl_port = kPort + 1;
  cfg.max_open_sockets = 7;
  cfg.lru_purge_enable = true;
  cfg.recv_wait_timeout = 5;
  cfg.send_wait_timeout = 5;
  cfg.max_uri_handlers = 1;
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  if (g_paced) cfg.open_fn = paced::onOpen;
  httpd_handle_t server = nullptr;
  if (httpd_start(&server, &cfg) != ESP_OK) return false;
  httpd_uri_t u = {};
  u.uri = "/*";
  u.method = static_cast<httpd_method_t>(HTTP_ANY);
  u.handler = g_paced ? pacedAny : any;
  return httpd_register_uri_handler(server, &u) == ESP_OK;
}

// ---- clients ----

int dial() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  const timeval tv{60, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(kPort);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

bool put(int fd, const std::string& s) { return send(fd, s.data(), s.size(), 0) == static_cast<ssize_t>(s.size()); }

// Waits for `want` in what arrives.
bool hears(int fd, const char* want) {
  std::string in;
  char buf[2048];
  while (in.find(want) == std::string::npos) {
    const ssize_t n = recv(fd, buf, sizeof buf, 0);
    if (n <= 0) return false;
    in.append(buf, static_cast<size_t>(n));
  }
  return true;
}

double honest() {
  const double t = now();
  const int fd = dial();
  const bool ok = fd >= 0 && put(fd, "GET /api/state HTTP/1.1\r\nHost: k\r\n\r\n") && hears(fd, "hello");
  if (fd >= 0) close(fd);
  return ok ? now() - t : 999;
}

void against(const char* what, double limit, const std::function<void(const std::atomic<bool>&)>& slow) {
  std::atomic<bool> stop{false};
  std::thread t([&] { slow(stop); });
  nap(0.5);
  const double s = honest();
  stop = true;
  t.join();
  check(what, s < limit, s);
}

void trickle(const std::string& start, const std::atomic<bool>& stop) {
  const int fd = dial();
  put(fd, start);
  for (const double end = now() + kHoldS; now() < end && !stop && put(fd, "a");) nap(1);
  close(fd);
}

}  // namespace

// run.sh points the server's send() here. A crawling client, as lwIP reports it:
// the call ends with the part that was taken, which is progress, not an error.
// (The host's own TCP stalls such a client by itself and would prove nothing.)
extern "C" ssize_t keyra_test_send(int fd, const void* buf, size_t len, int flags) {
  if (fd != g_crawlFd) return send(fd, buf, len, flags);
  nap(1);
  return static_cast<ssize_t>(len < 1024 ? len : 1024);
}

int main(int argc, char** argv) {
  std::signal(SIGPIPE, SIG_IGN);
  g_paced = !(argc > 1 && std::strcmp(argv[1], "--unpaced") == 0);
  if (!startServer()) return 2;
  double s = honest();
  check("nobody else there", s < 1, s);

  against("a client sends its headers a byte a second", kHeadS,
          [](const auto& stop) { trickle("GET / HTTP/1.1\r\nX: ", stop); });
  against("a client sends a refused body a byte a second", kHeadS,
          [](const auto& stop) { trickle("POST / HTTP/1.1\r\nContent-Length: 60000\r\n\r\n", stop); });
  against("a client takes its answer a little at a time", kAnswerS, [](const auto& stop) {
    const int fd = dial();
    put(fd, "GET /crawl HTTP/1.1\r\nHost: k\r\n\r\n");
    while (!stop) nap(0.1);
    g_crawlFd = -1;
    close(fd);
  });

  // What must keep working.
  {
    const double t = now();
    const int fd = dial();
    bool ok = put(fd, "POST /worker HTTP/1.1\r\nContent-Length: 8\r\n\r\n");
    double during = 0;
    for (int i = 0; i < 8 && ok; ++i) {
      nap(1);
      ok = put(fd, "a");
      if (i == 3) during = honest();
    }
    ok = ok && hears(fd, "whole");
    check("a slow upload to the worker arrives whole", ok, now() - t);
    check("... and others are served meanwhile", during < 1, during);
    ok = put(fd, "GET / HTTP/1.1\r\nHost: k\r\n\r\n") && hears(fd, "hello");
    check("... and its connection serves the next request", ok, now() - t);
    close(fd);
  }
  {
    const double t = now();
    const int fd = dial();
    bool ok = put(fd, "GET / HTTP/1.1\r\nHost: k\r\n\r\n") && hears(fd, "hello");
    nap(12);  // longer than every limit
    ok = ok && put(fd, "GET / HTTP/1.1\r\nHost: k\r\n\r\n") && hears(fd, "hello");
    check("an idle connection is still good for the next request", ok, now() - t);
    ok = put(fd, "POST / HTTP/1.1\r\nContent-Length: 300000\r\n\r\n" + std::string(300000, 'b')) && hears(fd, "hello") &&
         put(fd, "GET / HTTP/1.1\r\nHost: k\r\n\r\n") && hears(fd, "hello");
    check("a large refused body at full speed keeps its connection", ok, now() - t);
    close(fd);
  }
  {
    const double t = now();
    const int fd = dial();
    size_t got = 0;
    put(fd, "GET /big HTTP/1.1\r\nHost: k\r\n\r\n");
    static char buf[65536];
    while (got < g_big.size()) {
      const ssize_t n = recv(fd, buf, sizeof buf, 0);
      if (n <= 0) break;
      got += static_cast<size_t>(n);
    }
    check("a large answer arrives whole", got >= g_big.size(), now() - t);
    close(fd);
  }
  std::printf("%s\n", g_failed ? "FAILED" : "all passed");
  std::fflush(stdout);
  _exit(g_failed ? 1 : 0);  // the server thread has no stop on the host
}
