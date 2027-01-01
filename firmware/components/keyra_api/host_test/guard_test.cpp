// When a hung network side restarts Keyra, and when it must not (SPEC §8.3).
#include <cstring>

#include "guard.hpp"
#include "keyra_test.hpp"

using namespace keyra::api::guard;

namespace {

void onlyALongSilenceCounts() {
  CHECK(stuck({}, false) == Part::None);
  CHECK(stuck({kStackMs - 1, kWifiMs - 1, kWebMs - 1}, false) == Part::None);
  CHECK(stuck({kStackMs, 0, 0}, false) == Part::Stack);
  CHECK(stuck({0, kWifiMs, 0}, false) == Part::Wifi);
  CHECK(stuck({0, 0, kWebMs}, false) == Part::Web);
  CHECK(stuck({kStackMs, kWifiMs, kWebMs}, false) == Part::Stack);
}

void workInProgressGetsMoreTimeButNotForever() {
  CHECK(stuck({kBusyMs - 1, kBusyMs - 1, kBusyMs - 1}, true) == Part::None);
  CHECK(stuck({kBusyMs, 0, 0}, true) == Part::Stack);
}

void restartsAreCountedAndStop() {
  Record r;
  std::memset(&r, 0xA5, sizeof r);  // RTC memory after power-up: anything
  CHECK(takeReason(r) == Part::None);
  for (uint32_t i = 0; i < kMaxRestarts; ++i) {
    CHECK(mayRestart(r, Part::Stack, 70 * 1000));
    CHECK(takeReason(r) == Part::Stack);
    CHECK(takeReason(r) == Part::None);  // said once
  }
  CHECK(!mayRestart(r, Part::Stack, 70 * 1000));
  CHECK(takeReason(r) == Part::None);
  CHECK(mayRestart(r, Part::Web, kHealthyMs));  // fine for an hour: a new fault
  CHECK(takeReason(r) == Part::Web);
}

void aDamagedRecordIsIgnored() {
  Record r{};
  CHECK(takeReason(r) == Part::None);
  CHECK(mayRestart(r, Part::Boot, 0));
  Record bad = r;
  bad.part ^= 1;
  CHECK(takeReason(bad) == Part::None);
  bad = r;
  bad.restarts = 0;
  CHECK(takeReason(bad) == Part::None);
  CHECK(takeReason(r) == Part::Boot);
}

void names() {
  CHECK_EQ(std::strcmp(partName(Part::Stack), "network"), 0);
  CHECK_EQ(std::strcmp(partName(Part::Wifi), "wifi"), 0);
  CHECK_EQ(std::strcmp(partName(Part::Web), "web"), 0);
  CHECK_EQ(std::strcmp(partName(Part::Boot), "boot"), 0);
  CHECK_EQ(std::strcmp(partName(Part::None), ""), 0);
}

}  // namespace

int main() {
  onlyALongSilenceCounts();
  workInProgressGetsMoreTimeButNotForever();
  restartsAreCountedAndStop();
  aDamagedRecordIsIgnored();
  names();
  return KEYRA_TEST_RESULT();
}
