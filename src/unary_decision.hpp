#pragma once

#include <chrono>

namespace etcd::detail {

// One attempt. The owner serializes transitions and samples now under the
// same synchronization. Execute returned effects after leaving the decision.
class UnaryDecision {
 public:
  using Time = std::chrono::steady_clock::time_point;
  enum class Result { pending, success, cancelled, expired };
  enum class Input { dispatch, finish, cancel, timer };
  struct Actions {
    bool send = false;
    bool notify = false;
    bool cancel_transport = false;
  };

  explicit UnaryDecision(Time deadline) : deadline_(deadline) {}

  Result result() const { return result_; }
  bool in_flight() const { return in_flight_; }

  Actions step(Input input, Time now) {
    if (input == Input::finish) {
      if (!in_flight_) return {};
      in_flight_ = false;  // Late completion still retires its attempt.
    }
    if (result_ != Result::pending) return {};
    if (now >= deadline_) {
      result_ = Result::expired;
    } else {
      switch (input) {
        case Input::dispatch:
          if (in_flight_) return {};
          in_flight_ = true;
          return {true, false, false};
        case Input::timer: return {};
        case Input::finish: result_ = Result::success; break;
        case Input::cancel: result_ = Result::cancelled; break;
      }
    }
    return {false, true, in_flight_};
  }

 private:
  Time deadline_;
  Result result_ = Result::pending;
  bool in_flight_ = false;
};

}  // namespace etcd::detail
