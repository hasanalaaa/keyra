#pragma once
// Brings Keyra back when its network side hangs (SPEC §8.3). A hung network
// stack leaves the USB keyboard working and everything else dead until someone
// pulls the plug, and nothing else notices: the task watchdog only logs. The
// decision is pure and host-tested; runtime.cpp asks and restarts.
#include <cstdint>

namespace keyra::api::guard {

// Values are kept across a restart in RTC memory: append only.
enum class Part : uint8_t { None = 0, Stack = 1, Wifi = 2, Web = 3, Boot = 4 };
const char* partName(Part p);  // stable API token: "network", "wifi", "web", "boot"

// How long each part has owed an answer, in ms (0 = nothing owed).
struct Silence {
  int64_t stack = 0;  // the TCP/IP task
  int64_t wifi = 0;   // the net task, which makes every Wi-Fi driver call
  int64_t web = 0;    // the request the HTTP task is in
};

// Far above the longest honest wait: a scan or join blocks the net task for
// ~20 s, and no request keeps the HTTP task for minutes.
constexpr int64_t kStackMs = 60 * 1000;
constexpr int64_t kWifiMs = 3 * 60 * 1000;
constexpr int64_t kWebMs = 5 * 60 * 1000;
// While Keyra types, waits for a security-key touch or runs a restore, a hang
// is given this long before the restart interrupts it.
constexpr int64_t kBusyMs = 10 * 60 * 1000;
constexpr int64_t kBootMs = 2 * 60 * 1000;

Part stuck(const Silence& s, bool busy);

// Survives a restart, not a power cut; whatever a power cut leaves fails check.
struct Record {
  uint32_t magic;
  uint32_t part;      // why the guard restarted, for the next boot to report
  uint32_t restarts;  // by the guard, since the last healthy stretch
  uint32_t check;
};

// A fault that is back after every restart must not make the keyboard come and
// go forever: after kMaxRestarts in a row Keyra stays up, with USB working.
constexpr uint32_t kMaxRestarts = 3;
constexpr int64_t kHealthyMs = 60 * 60 * 1000;  // up this long: a new fault, a new count

// True: restart now; the reason is in `r`. False: the count is used up.
bool mayRestart(Record& r, Part why, int64_t uptimeMs);
// At boot: the part the guard restarted for, reported once.
Part takeReason(Record& r);

}  // namespace keyra::api::guard
