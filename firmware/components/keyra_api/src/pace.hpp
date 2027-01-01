#pragma once
// How long one client may hold the HTTP task (SPEC §5). That task serves one
// request at a time, and the socket timeouts start again with every byte: a
// client sending one byte a second would keep everybody else out for as long as
// it likes, without a session. Pure, with explicit time; server.cpp asks before
// every socket read and write.
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace keyra::api {

// A time allowance that grows with the bytes moved. Starts at the first question.
class Pace {
 public:
  constexpr Pace(int64_t graceMs, int64_t bytesPerSecond) : grace_(graceMs), rate_(bytesPerSecond) {}
  bool allows(int64_t nowMs);
  void moved(size_t bytes) { bytes_ += static_cast<int64_t>(bytes); }
  void restart() { started_ = false; bytes_ = 0; }

 private:
  int64_t grace_, rate_;
  int64_t start_ = 0, bytes_ = 0;
  bool started_ = false;
};

// One connection. The request line and headers must arrive within kHeadMs and
// the answer must be taken at kMinRate or faster. Bodies have their own limits
// where they are read (http::readBody, restore, update).
class ConnPace {
 public:
  static constexpr int64_t kHeadMs = 5000;       // a request head is one or two packets
  static constexpr int64_t kAnswerMs = 10000;
  static constexpr int64_t kMinRate = 8 * 1024;  // bytes per second; a weak link gives several times more

  void opened();
  void handlerEntered() { phase_ = Phase::Handler; }
  void handlerLeft();
  // The request went to the slow worker, which does not hold the HTTP task.
  // detached() before it is queued, returned() before the server gets it back.
  void detached() { phase_ = Phase::Detached; }
  void returned() { opened(); }

  bool mayRead(int64_t nowMs) { return phase_ != Phase::Head || head_.allows(nowMs); }
  bool mayWrite(int64_t nowMs) { return phase_ == Phase::Detached || answer_.allows(nowMs); }
  void wrote(size_t bytes) { if (phase_ != Phase::Detached) answer_.moved(bytes); }

 private:
  enum class Phase : uint8_t { Head, Handler, Detached };
  // The clocks belong to whoever holds the request; the phase hands them over.
  std::atomic<Phase> phase_{Phase::Head};
  Pace head_{kHeadMs, kMinRate};
  Pace answer_{kAnswerMs, kMinRate};
};

}  // namespace keyra::api
