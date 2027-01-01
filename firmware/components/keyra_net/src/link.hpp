#pragma once
// Home-network supervisor (SPEC §8.2): when to try joining, how long to back off,
// and whether Keyra's own AP should be on. Pure C++ with explicit time so the
// policy is host-tested; net.cpp turns its answers into driver calls. This is
// the only place that decides to (re)connect: the driver never auto-reconnects.
#include <cstdint>

#include "keyra/net_types.hpp"

namespace keyra::net {

// Delay before attempt n+1 after n consecutive failures: 2 s doubling up to `cap`.
int64_t retryDelayMs(int failures, int64_t cap);

class Link {
 public:
  static constexpr int64_t kFirstRetryMs = 2000;
  // Network missing, link lost, timeouts: the router or a mesh node is often just
  // rebooting (2-4 min), so Keyra keeps looking every 30 s at most and is back
  // soon after it. A refused password backs off further: it rarely fixes itself.
  static constexpr int64_t kMaxRetryMs = 30 * 1000;
  static constexpr int64_t kMaxRefusedRetryMs = 2 * 60 * 1000;
  // A join that has produced neither an IP nor a failure by then is abandoned:
  // first the scan and association (an all-channel scan shares the radio with
  // Bluetooth and took ~20 s on a real board), then, from the association on, as
  // kDhcpTimeoutMs for DHCP (a working network answers in ~2 s; a mesh node that
  // never does is then skipped, net.cpp). One 20 s budget for both used to cut a
  // joined link seconds before its address arrived, over and over.
  static constexpr int64_t kAttemptTimeoutMs = 30000;
  static constexpr int64_t kDhcpTimeoutMs = 12000;
  // apMode fallback: AP comes back after the home network has been unavailable
  // this long (boot: not joined yet; later: link lost).
  static constexpr int64_t kBootGraceMs = 30000;
  static constexpr int64_t kLostGraceMs = 60000;
  // ...and goes off only after the link has held this long, so the phone that
  // turned the setting on (often via the AP) still sees the result.
  static constexpr int64_t kApOffAfterMs = 15000;

  // No sign of the home network for this long (not found, no answer): the router
  // may be off, or Keyra's own radio deaf (seen once: no join and no AP on the
  // air for half an hour while USB worked). Restarting the driver costs the
  // first case nothing and may end the second.
  static constexpr int64_t kSilentRadioMs = 10 * 60 * 1000;

  struct Plan {
    bool connect = false;  // call esp_wifi_connect() now (the attempt is already counted as started)
    bool abort = false;    // the attempt timed out: call esp_wifi_disconnect()
    bool restartRadio = false;  // kSilentRadioMs without a sign: restart the Wi-Fi driver (asked once per period)
  };

  void boot(bool enabled, ApMode mode, int64_t now);
  // A new home config. `rejoin`: the network or password changed (or it was just
  // enabled), so a fresh join starts now with the backoff reset. When a join or
  // link was live, the caller disconnects it and the resulting event is ignored.
  void configure(bool enabled, ApMode mode, bool rejoin, int64_t now);
  void associated(int64_t now);    // joined the access point; DHCP still to come
  void connected(int64_t now);     // got an IP
  // Attempt failed or link lost; `refused`: the network turned the password down.
  void disconnected(int64_t now, bool refused = false);
  // The driver says the link is gone but sent no event: counted now, and the
  // event that may still arrive later is not counted against the next attempt.
  void lostWithoutEvent(int64_t now);
  // `hold`: a scan is waiting, so no new attempt starts.
  Plan tick(int64_t now, bool hold);

  bool apOn() const { return apOn_; }
  bool up() const { return up_; }
  bool attempting() const { return attempting_; }
  int failures() const { return failures_; }
  int64_t nextAttemptAt() const { return nextAttemptAt_; }

 private:
  void failed(int64_t now, bool refused);

  bool enabled_ = false;
  ApMode mode_ = ApMode::Always;
  bool up_ = false;
  int64_t upSince_ = 0;
  bool attempting_ = false;
  int64_t attemptAt_ = 0;
  bool ignoreNextDisconnect_ = false;
  int failures_ = 0;
  int64_t nextAttemptAt_ = 0;
  int64_t heardAt_ = 0;  // last sign of the home network, or the last radio restart
  bool apOn_ = true;
  int64_t apDueAt_ = 0;
};

}  // namespace keyra::net
