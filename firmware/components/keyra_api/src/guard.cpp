#include "guard.hpp"

#include <algorithm>

namespace keyra::api::guard {
namespace {

constexpr uint32_t kMagic = 0x4B475244;  // "KGRD"

uint32_t checkOf(const Record& r) { return ~(r.magic ^ (r.part << 8) ^ (r.restarts << 16)); }

bool valid(const Record& r) {
  return r.magic == kMagic && r.check == checkOf(r) && r.part <= static_cast<uint32_t>(Part::Boot) &&
         r.restarts <= kMaxRestarts;
}

void store(Record& r, Part part, uint32_t restarts) {
  r = {kMagic, static_cast<uint32_t>(part), restarts, 0};
  r.check = checkOf(r);
}

}  // namespace

const char* partName(Part p) {
  switch (p) {
    case Part::Stack: return "network";
    case Part::Wifi: return "wifi";
    case Part::Web: return "web";
    case Part::Boot: return "boot";
    case Part::None: break;
  }
  return "";
}

Part stuck(const Silence& s, bool busy) {
  const auto over = [busy](int64_t silent, int64_t limit) { return silent >= (busy ? std::max(limit, kBusyMs) : limit); };
  // The stack first: when it hangs, the other two soon wait on it.
  if (over(s.stack, kStackMs)) return Part::Stack;
  if (over(s.wifi, kWifiMs)) return Part::Wifi;
  if (over(s.web, kWebMs)) return Part::Web;
  return Part::None;
}

bool mayRestart(Record& r, Part why, int64_t uptimeMs) {
  const uint32_t before = valid(r) && uptimeMs < kHealthyMs ? r.restarts : 0;
  if (before >= kMaxRestarts) return false;
  store(r, why, before + 1);
  return true;
}

Part takeReason(Record& r) {
  if (!valid(r)) {
    store(r, Part::None, 0);
    return Part::None;
  }
  const Part why = static_cast<Part>(r.part);
  store(r, Part::None, r.restarts);
  return why;
}

}  // namespace keyra::api::guard
