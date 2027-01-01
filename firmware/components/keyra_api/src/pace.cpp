#include "pace.hpp"

namespace keyra::api {

bool Pace::allows(int64_t nowMs) {
  if (!started_) {
    started_ = true;
    start_ = nowMs;
  }
  return nowMs - start_ < grace_ + bytes_ * 1000 / rate_;
}

void ConnPace::opened() {
  head_.restart();
  answer_.restart();
  phase_ = Phase::Head;
}

void ConnPace::handlerLeft() {
  // Detached, or already given back by the worker: not this task's to reset.
  if (phase_ == Phase::Handler) opened();
}

}  // namespace keyra::api
