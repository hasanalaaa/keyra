#pragma once
// Which interface a packet or connection belongs to (SPEC §8.2). Pure; IPv4
// addresses are host byte order here, the glue converts with ntohl().
#include <cstdint>
#include <string>

#include "keyra/net_types.hpp"

namespace keyra::net {

constexpr uint32_t ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  return (uint32_t{a} << 24) | (uint32_t{b} << 16) | (uint32_t{c} << 8) | d;
}
// Keyra's own Wi-Fi: ESP-IDF's default SoftAP netif, unless the home network is
// in the way (ApAddress below).
constexpr uint32_t kApIp = ipv4(192, 168, 4, 1);
constexpr uint32_t kApMask = ipv4(255, 255, 255, 0);

// The IPv4 address inside an IPv4-mapped IPv6 address (::ffff:a.b.c.d), else 0.
// httpd listens on a dual-stack IPv6 socket, so IPv4 clients look like this.
uint32_t fromV4Mapped(const uint8_t addr[16]);

// A connection whose local address is the AP's arrived over Keyra's own Wi-Fi;
// everything else (the home IP, unknown, 0) is treated as the home network,
// which is the side with more checks.
Via classify(uint32_t localIp, uint32_t apIp);

// Whether `apIp` is only the AP's address now. With the AP off (apMode
// fallback) a home router could hand Keyra that very address, and home clients
// would look like clients of Keyra's own Wi-Fi.
bool apOwnsAddress(bool apOn, uint32_t homeIp, uint32_t apIp);

// The captive DNS answers only clients on the AP subnet.
bool inApSubnet(uint32_t ip, uint32_t apIp);

// What Keyra must reach on the home network, from DHCP; all 0 = not joined yet.
struct HomeNet {
  uint32_t ip = 0, mask = 0;
  uint32_t dns[2] = {};  // may lie outside the home subnet (another VLAN)
};

// Where Keyra's own Wi-Fi is. lwIP picks the interface by subnet, the one added
// last first (ip4_route), and that is the AP: a home network on 192.168.4.x has
// its router and DNS server hidden from Keyra, so no time and no updates. The AP
// then moves to a private subnet the home network does not use. Pure, with
// explicit time; net.cpp makes the moves.
class ApAddress {
 public:
  // A move drops the phones on Keyra's own Wi-Fi for a moment. It waits for them
  // to leave, but not forever: until then Keyra cannot fetch an update.
  static constexpr int64_t kPhonesGraceMs = 5 * 60 * 1000;

  uint32_t ip() const { return ip_; }
  void homeIs(const HomeNet& home);  // {} once home Wi-Fi is off: back to the default
  bool pending() const { return wanted_ != ip_; }
  // The address to move to now, or 0. `phones`: clients on the AP.
  uint32_t due(int phones, bool homeUp, int64_t now);
  void moved(uint32_t ip);

 private:
  HomeNet home_;
  uint32_t ip_ = kApIp, wanted_ = kApIp;
  int64_t waitingSince_ = -1;  // phones kept a needed move waiting since then
};

// ESP-IDF's wifi_err_reason_t of a failed join → what the user can act on.
HomeError homeErrorFor(uint16_t reason);

std::string toString(uint32_t ip);

}  // namespace keyra::net
