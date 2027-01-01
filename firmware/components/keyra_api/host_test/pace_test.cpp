// One slow client must not keep the HTTP task (SPEC §5): pace.hpp.
#include "keyra_test.hpp"
#include "pace.hpp"

using namespace keyra::api;

namespace {

void aTrickledHeadEnds() {
  ConnPace c;
  c.opened();
  int64_t t = 1000;
  int reads = 0;
  while (c.mayRead(t) && reads < 1000) { ++reads; t += 1000; }  // one byte a second
  CHECK_EQ(t - 1000, ConnPace::kHeadMs);
}

void anIdleKeepAliveConnectionIsNotLate() {
  ConnPace c;
  c.opened();
  CHECK(c.mayRead(0));
  c.handlerEntered();
  CHECK(c.mayWrite(10));
  c.wrote(500);
  c.handlerLeft();
  // The browser sends its next request an hour later: both clocks start anew.
  const int64_t later = 3600 * 1000;
  CHECK(c.mayRead(later));
  CHECK(c.mayRead(later + ConnPace::kHeadMs - 1));
  c.handlerEntered();
  CHECK(c.mayWrite(later + ConnPace::kHeadMs));
}

void aBodyIsNotHeldToTheHeadLimit() {
  ConnPace c;
  c.opened();
  CHECK(c.mayRead(0));
  c.handlerEntered();
  CHECK(c.mayRead(60 * 1000));
}

void anAnswerMustMove() {
  ConnPace c;
  c.opened();
  c.handlerEntered();
  CHECK(c.mayWrite(0));
  CHECK(c.mayWrite(ConnPace::kAnswerMs - 1));
  CHECK(!c.mayWrite(ConnPace::kAnswerMs));
  // At the lowest accepted rate any size goes through.
  c.opened();
  c.handlerEntered();
  int64_t t = 0;
  for (int s = 0; s < 600; ++s, t += 1000) {
    CHECK(c.mayWrite(t));
    c.wrote(ConnPace::kMinRate);
  }
  // A hundredth of it does not.
  c.opened();
  c.handlerEntered();
  t = 0;
  while (c.mayWrite(t) && t < 600 * 1000) { c.wrote(ConnPace::kMinRate / 100); t += 1000; }
  CHECK(t <= ConnPace::kAnswerMs + 1000);
}

void theSlowWorkerHasItsOwnTime() {
  ConnPace c;
  c.opened();
  CHECK(c.mayRead(0));
  c.handlerEntered();
  c.detached();
  c.handlerLeft();  // the HTTP task moves on while the worker still reads a restore
  CHECK(c.mayRead(70 * 1000));
  CHECK(c.mayWrite(200 * 1000));
  CHECK(c.mayWrite(260 * 1000));  // a long pause in a backup download
  c.returned();
  CHECK(c.mayRead(300 * 1000));
  CHECK(!c.mayRead(300 * 1000 + ConnPace::kHeadMs));
  // The worker can be done before the HTTP task leaves the handler.
  c.opened();
  c.handlerEntered();
  c.detached();
  c.returned();
  CHECK(c.mayRead(0));
  c.handlerLeft();
  CHECK(!c.mayRead(ConnPace::kHeadMs));
}

}  // namespace

int main() {
  aTrickledHeadEnds();
  anIdleKeepAliveConnectionIsNotLate();
  aBodyIsNotHeldToTheHeadLimit();
  anAnswerMustMove();
  theSlowWorkerHasItsOwnTime();
  return KEYRA_TEST_RESULT();
}
