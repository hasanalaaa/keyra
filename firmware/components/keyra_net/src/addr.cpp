#include "addr.hpp"

#include <cstdio>

namespace keyra::net {

uint32_t fromV4Mapped(const uint8_t a[16]) {
  for (int i = 0; i < 10; ++i) {
    if (a[i] != 0) return 0;
  }
  if (a[10] != 0xFF || a[11] != 0xFF) return 0;
  return ipv4(a[12], a[13], a[14], a[15]);
}

Via classify(uint32_t localIp, uint32_t apIp) { return localIp == apIp ? Via::Ap : Via::Home; }

bool apOwnsAddress(bool apOn, uint32_t homeIp, uint32_t apIp) { return apOn && homeIp != apIp; }

bool inApSubnet(uint32_t ip, uint32_t apIp) { return (ip & kApMask) == (apIp & kApMask) && ip != apIp; }

namespace {

// Whether an AP at `apIp` would hide part of what Keyra needs on `home`. Two
// subnets share addresses exactly when they agree on the shorter of their masks.
bool hides(uint32_t apIp, const HomeNet& home) {
  if (home.ip == 0) return false;
  if (((apIp ^ home.ip) & kApMask & home.mask) == 0) return true;
  for (const uint32_t dns : home.dns) {
    if (dns != 0 && ((apIp ^ dns) & kApMask) == 0) return true;
  }
  return false;
}

}  // namespace

void ApAddress::homeIs(const HomeNet& home) {
  // One from each private block (RFC 1918), so a home network as wide as a whole
  // block leaves two of them.
  static constexpr uint32_t kCandidates[] = {kApIp, ipv4(192, 168, 74, 1), ipv4(172, 29, 74, 1), ipv4(10, 74, 74, 1)};
  home_ = home;
  wanted_ = ip_;  // nothing fits (a mask of 0): stay
  for (const uint32_t c : kCandidates) {
    if (hides(c, home)) continue;
    wanted_ = c;
    break;
  }
}

uint32_t ApAddress::due(int phones, bool homeUp, int64_t now) {
  if (!pending()) return 0;
  // With the home link down, or only the default to go back to, nothing is broken
  // meanwhile: no phone is dropped for that.
  if (phones == 0 || !homeUp || !hides(ip_, home_)) {
    waitingSince_ = -1;
    return phones == 0 ? wanted_ : 0;
  }
  if (waitingSince_ < 0) waitingSince_ = now;
  return now - waitingSince_ >= kPhonesGraceMs ? wanted_ : 0;
}

void ApAddress::moved(uint32_t ip) {
  ip_ = ip;
  waitingSince_ = -1;
}

std::string toString(uint32_t ip) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", unsigned(ip >> 24), unsigned((ip >> 16) & 0xFF),
                unsigned((ip >> 8) & 0xFF), unsigned(ip & 0xFF));
  return buf;
}

HomeError homeErrorFor(uint16_t reason) {
  switch (reason) {
    case 14:   // MIC_FAILURE
    case 15:   // 4WAY_HANDSHAKE_TIMEOUT: a WPA2/3-PSK network refusing the key
    case 202:  // AUTH_FAIL
    case 204:  // HANDSHAKE_TIMEOUT
      return HomeError::WrongPassword;
    case 201:  // NO_AP_FOUND
    case 210:  // NO_AP_FOUND_W_COMPATIBLE_SECURITY
    case 211:  // NO_AP_FOUND_IN_AUTHMODE_THRESHOLD
    case 212:  // NO_AP_FOUND_IN_RSSI_THRESHOLD
      return HomeError::NotFound;
    default:
      return HomeError::Failed;
  }
}

}  // namespace keyra::net
