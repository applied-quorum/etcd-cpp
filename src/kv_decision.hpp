#pragma once

#include "unary_decision.hpp"
#include <etcd/result.hpp>
#include <optional>

namespace etcd::detail {

// Called under the operation lock. A late finish still retires transport
// ownership, but cannot change the published outcome or its cause.
class KvDecision {
 public:
  using Input = UnaryDecision::Input;
  using Time = UnaryDecision::Time;
  using Actions = UnaryDecision::Actions;

  KvDecision(Time deadline, bool mutation) : unary_(deadline), mutation_(mutation) {}

  Actions step(Input input, Time now, std::optional<errc> failure = {}) {
    auto action = unary_.step(input, now);
    if (action.send) dispatched_ = true;
    if (action.notify) {
      if (unary_.result() == UnaryDecision::Result::expired)
        failure = errc::deadline_exceeded;
      else if (unary_.result() == UnaryDecision::Result::cancelled)
        failure = errc::cancelled;
      if (failure) {
        error_ = mutation_ && dispatched_ ? Error::unknown(*failure)
                                         : Error::no_effect(*failure);
      }
    }
    return action;
  }

  std::optional<Error> error() const { return error_; }
  bool in_flight() const { return unary_.in_flight(); }

 private:
  UnaryDecision unary_;
  bool mutation_;
  bool dispatched_ = false;
  std::optional<Error> error_;
};

}  // namespace etcd::detail
