#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <queue>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dst {
using Tick = std::chrono::nanoseconds;
using Id = std::uint64_t;

struct Divergence : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Only eligible work enters ready_. Events posted by a handler at now()
// participate in the next choice, even when other work is already ready.
template<class Payload>
class Scheduler {
 public:
  struct Event {
    Tick due;
    Id id;
    Id parent;
    Payload payload;
  };

  explicit Scheduler(std::uint64_t seed) : random_(seed) {}
  Tick now() const { return now_; }

  void post(Tick due, Payload payload) {
    if (due < now_) throw std::invalid_argument("event in the past");
    future_.push({due, ++next_, current_, payload});
  }

  template<class Select, class Execute>
  void run(Select select, Execute execute, unsigned limit = 10000) {
    while (!ready_.empty() || !future_.empty()) {
      if (!limit--) throw std::runtime_error("step limit");
      if (ready_.empty()) now_ = future_.top().due;
      while (!future_.empty() && future_.top().due == now_) {
        ready_.push_back(future_.top());
        future_.pop();
      }

      // A fixed engine and explicit mapping keep choices portable across
      // standard libraries. Record the actual id for strict replay.
      const auto draw = random_();
      const Id chosen = select(now_, std::as_const(ready_), draw);
      auto it = std::find_if(ready_.begin(), ready_.end(),
                             [=](const Event& e) { return e.id == chosen; });
      if (it == ready_.end()) throw Divergence("choice is not eligible");
      Event event = *it;
      *it = ready_.back();
      ready_.pop_back();
      current_ = event.id;
      execute(event);
      current_ = 0;
    }
  }

 private:
  struct Later {
    bool operator()(const Event& a, const Event& b) const {
      return a.due == b.due ? a.id > b.id : a.due > b.due;
    }
  };
  Tick now_{};
  Id next_ = 0;
  Id current_ = 0;
  std::mt19937_64 random_;
  std::priority_queue<Event, std::vector<Event>, Later> future_;
  std::vector<Event> ready_;
};
}  // namespace dst
