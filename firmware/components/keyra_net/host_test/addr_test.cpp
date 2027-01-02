// Interface decisions (SPEC §8.2): which requests came over Keyra's own Wi-Fi,
// who the captive DNS answers, and the scan list the picker shows.
#include "addr.hpp"
#include "keyra_test.hpp"
#include "scan_list.hpp"

using namespace keyra::net;

namespace {

void viaFromLocalAddress() {
  CHECK(classify(ipv4(192, 168, 4, 1), kApIp) == Via::Ap);
  CHECK(classify(ipv4(192, 168, 1, 42), kApIp) == Via::Home);
  // A home LAN that happens to use 192.168.4.0/24 is still the home side.
  CHECK(classify(ipv4(192, 168, 4, 77), kApIp) == Via::Home);
  CHECK(classify(0, kApIp) == Via::Home);  // unknown: the side with more checks
  CHECK(apOwnsAddress(true, 0, kApIp) && apOwnsAddress(true, ipv4(192, 168, 1, 42), kApIp));
  CHECK(!apOwnsAddress(false, 0, kApIp));  // the AP is off
  // The home router gave out the AP's address.
  CHECK(!apOwnsAddress(true, kApIp, kApIp) && !apOwnsAddress(false, kApIp, kApIp));
  // The AP has moved: its old address proves nothing any more, the new one does.
  const uint32_t moved = ipv4(192, 168, 74, 1);
  CHECK(classify(kApIp, moved) == Via::Home && classify(moved, moved) == Via::Ap);
  CHECK(!inApSubnet(ipv4(192, 168, 4, 50), moved) && inApSubnet(ipv4(192, 168, 74, 2), moved));
  CHECK(apOwnsAddress(true, kApIp, moved) && !apOwnsAddress(true, moved, moved));
}

void v4MappedAddresses() {
  const uint8_t mapped[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 168, 4, 1};
  CHECK_EQ(fromV4Mapped(mapped), kApIp);
  const uint8_t linkLocal[16] = {0xFE, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 168, 4, 1};
  CHECK_EQ(fromV4Mapped(linkLocal), 0u);
  const uint8_t compat[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 192, 168, 4, 1};
  CHECK_EQ(fromV4Mapped(compat), 0u);
  CHECK(classify(fromV4Mapped(linkLocal), kApIp) == Via::Home);
}

void dnsAnswersOnlyTheApSubnet() {
  CHECK(inApSubnet(ipv4(192, 168, 4, 2), kApIp));
  CHECK(inApSubnet(ipv4(192, 168, 4, 254), kApIp));
  CHECK(!inApSubnet(ipv4(192, 168, 4, 1), kApIp));  // ourselves
  CHECK(!inApSubnet(ipv4(192, 168, 1, 20), kApIp));
  CHECK(!inApSubnet(ipv4(10, 0, 0, 5), kApIp));
  CHECK(toString(ipv4(192, 168, 1, 42)) == "192.168.1.42");
}

constexpr uint32_t mask(int bits) { return bits == 0 ? 0 : ~uint32_t{0} << (32 - bits); }

// Where the AP goes for a home network, with no phone on it to wait for.
uint32_t placedFor(const HomeNet& home) {
  ApAddress a;
  a.homeIs(home);
  if (const uint32_t to = a.due(0, true, 0)) a.moved(to);
  CHECK(!a.pending());
  return a.ip();
}

void apLeavesTheHomeSubnet() {
  const uint32_t away = ipv4(192, 168, 74, 1);
  CHECK_EQ(ApAddress().ip(), kApIp);
  CHECK_EQ(placedFor({}), kApIp);
  CHECK_EQ(placedFor({ipv4(192, 168, 1, 42), mask(24)}), kApIp);
  CHECK_EQ(placedFor({ipv4(192, 168, 5, 42), mask(24)}), kApIp);
  CHECK_EQ(placedFor({ipv4(10, 0, 0, 42), mask(8)}), kApIp);
  CHECK_EQ(placedFor({ipv4(192, 168, 4, 77), mask(24)}), away);
  CHECK_EQ(placedFor({kApIp, mask(24)}), away);  // the router even gave Keyra the AP's own address
  // Wider home networks that reach into 192.168.4.x, and smaller ones inside it.
  CHECK_EQ(placedFor({ipv4(192, 168, 7, 9), mask(22)}), away);
  CHECK_EQ(placedFor({ipv4(192, 168, 8, 9), mask(22)}), kApIp);
  CHECK_EQ(placedFor({ipv4(192, 168, 4, 200), mask(25)}), away);
  CHECK_EQ(placedFor({ipv4(192, 168, 1, 9), mask(16)}), ipv4(172, 29, 74, 1));
  // The home DNS server alone is in the way (another VLAN).
  CHECK_EQ(placedFor({ipv4(192, 168, 1, 42), mask(24), {ipv4(192, 168, 4, 53), 0}}), away);
  CHECK_EQ(placedFor({ipv4(192, 168, 1, 42), mask(24), {ipv4(1, 1, 1, 1), ipv4(192, 168, 4, 53)}}), away);
  CHECK_EQ(placedFor({ipv4(192, 168, 4, 42), mask(24), {ipv4(192, 168, 74, 53), 0}}), ipv4(172, 29, 74, 1));
  // No mask at all: nothing fits, so the AP stays where phones expect it.
  CHECK_EQ(placedFor({ipv4(192, 168, 4, 42), 0}), kApIp);
}

void phonesAreNotCutOffForNothing() {
  constexpr int64_t kGrace = ApAddress::kPhonesGraceMs;
  const HomeNet clash{ipv4(192, 168, 4, 77), mask(24)}, fine{ipv4(192, 168, 1, 42), mask(24)};
  const uint32_t away = ipv4(192, 168, 74, 1);
  ApAddress a;
  a.homeIs(fine);
  CHECK_EQ(a.due(1, true, 0), 0u);
  a.homeIs(clash);
  CHECK_EQ(a.due(1, true, 1000), 0u);
  CHECK_EQ(a.due(1, true, 1000 + kGrace - 1), 0u);
  CHECK_EQ(a.due(0, true, 1000 + kGrace - 1), away);  // the phone left: now
  // A phone that stays gives way after a while, counted afresh once the link has been down.
  CHECK_EQ(a.due(2, true, kGrace * 2), 0u);
  CHECK_EQ(a.due(2, false, kGrace * 3), 0u);  // no home link: nothing to repair
  CHECK_EQ(a.due(2, true, kGrace * 3 + 1), 0u);
  CHECK_EQ(a.due(2, true, kGrace * 4 + 1), away);
  a.moved(away);
  CHECK_EQ(a.due(2, true, kGrace * 9), 0u);
  // Another home network, or none: back to the documented address, but only once
  // nobody is on it, however long that takes.
  a.homeIs(fine);
  CHECK_EQ(a.due(1, true, kGrace * 20), 0u);
  a.homeIs({});
  CHECK_EQ(a.due(1, false, kGrace * 40), 0u);
  CHECK_EQ(a.due(0, false, kGrace * 40), kApIp);
  a.moved(kApIp);
  // The earlier wait does not count against the next phone.
  a.homeIs(clash);
  CHECK_EQ(a.due(1, true, kGrace * 50), 0u);
}

void scanListIsTidy() {
  using scanlist::Record;
  using scanlist::Security;
  const std::vector<Record> raw = {
      {"Home", -70, Security::Psk, 1},
      {"", -30, Security::Psk, 6},                // hidden
      {"Cafe", -50, Security::Open, 11},          // listed, not joinable
      {"Home", -48, Security::Psk, 6},            // stronger mesh node wins
      {"Office", -60, Security::Other, 3},        // enterprise: never joinable
      {"Bad\x01Name", -40, Security::Psk, 2},     // control character
      {"Neighbour", -85, Security::Psk, 9},
  };
  const auto list = scanlist::tidy(raw);
  CHECK_EQ(list.size(), 3u);
  CHECK(list[0].ssid == "Home" && list[0].rssi == -48 && list[0].channel == 6 && list[0].secure);
  CHECK(list[1].ssid == "Cafe" && !list[1].secure);
  CHECK(list[2].ssid == "Neighbour");

  std::vector<Record> many;
  for (int i = 0; i < 30; ++i) many.push_back({"n" + std::to_string(i), -90 + i, Security::Psk, 1});
  const auto capped = scanlist::tidy(many);
  CHECK_EQ(capped.size(), scanlist::kMaxItems);
  CHECK(capped.front().ssid == "n29");
}

}  // namespace

void homeErrors() {
  CHECK(homeErrorFor(15) == HomeError::WrongPassword);   // 4-way handshake timeout
  CHECK(homeErrorFor(202) == HomeError::WrongPassword);  // auth fail
  CHECK(homeErrorFor(201) == HomeError::NotFound);
  CHECK(homeErrorFor(211) == HomeError::NotFound);
  CHECK(homeErrorFor(8) == HomeError::Failed);           // assoc leave, anything else
}

int main() {
  homeErrors();
  viaFromLocalAddress();
  v4MappedAddresses();
  dnsAnswersOnlyTheApSubnet();
  apLeavesTheHomeSubnet();
  phonesAreNotCutOffForNothing();
  scanListIsTidy();
  return KEYRA_TEST_RESULT();
}
