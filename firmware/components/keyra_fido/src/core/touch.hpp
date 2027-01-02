#pragma once
// The button side of a FIDO request, shared by the FIDO task (asks) and the
// actions task (owns the button, keyra_api/runtime.cpp). Thread-safe.
//
// While a request waits (for an unlock or a press) the LED shows the FIDO
// pattern and the button belongs to it: a short press approves (only when the
// vault is unlocked, i.e. while waiting for presence), a long press refuses.
// (While locked, keyra_api keeps the short press that lets a new browser in:
// actions::Machine::comesBeforeFido.)
// A long press must always be able to lock Keyra: a second one soon after a
// refusal, or one made before the request, also does what it does without FIDO.
//
// U2F has no keepalive: the host polls, so a press is latched and handed to
// the next poll if it comes within kLatchMs; the prompt itself lapses kPollGapMs
// after the last poll (the host gave up).
//
// Each prompt remembers when it began. A press made before that (it waited in
// the actions task's queue) answers nothing: it was not meant for this request.
#include <cstdint>
#include <mutex>

namespace keyra::fido {

class TouchGate {
 public:
  enum class Phase { Idle, Unlock, Presence };
  enum class Answer { None, Approved, Denied };
  static constexpr int64_t kPollGapMs = 3000;
  static constexpr int64_t kLatchMs = 3000;
  static constexpr int64_t kRefusedAgainMs = 30000;

  // Blocking requests (CTAP2): begin → poll answer() → end.
  void begin(Phase p, int64_t nowMs);
  void end();
  Answer answer();

  // U2F: true consumes a fresh press; otherwise (re)starts the prompt.
  bool takeLatched(int64_t nowMs);
  void tick(int64_t nowMs);  // ends a U2F prompt nobody polls any more

  // Button routing (actions task).
  bool awaiting();
  // `pressedAt`: when the press was made (same clock as nowMs).
  // False: the press is (also) for the rest of Keyra, i.e. a long press that locks.
  bool press(bool shortPress, int64_t pressedAt, int64_t nowMs);

 private:
  std::mutex mu_;
  Phase phase_ = Phase::Idle;
  Answer answer_ = Answer::None;
  bool u2f_ = false;
  int64_t u2fUntil_ = 0;
  int64_t answeredAt_ = 0;
  int64_t startedAt_ = 0;  // when the current prompt began
  bool refused_ = false;   // a long press refused a request at refusedAt_
  int64_t refusedAt_ = 0;
};

}  // namespace keyra::fido
