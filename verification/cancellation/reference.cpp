// Executable reference for RFC 0001. One attempt and one reserved completion.
#include "../../src/unary_decision.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace {
#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::abort(); \
} } while (false)

using Decision = etcd::detail::UnaryDecision;
using Result = Decision::Result;
enum class Drain { pending, drained, would_deadlock, incomplete };

// Access only under the operation lock or from the stream owner.
struct Admission {
  bool closed = false;
  unsigned outstanding = 0;

  bool reserve() {
    if (closed) return false;
    ++outstanding;
    return true;
  }

  void release() {
    CHECK(outstanding > 0);
    --outstanding;
  }

  Drain poll(bool self = false, bool budget_up = false) const {
    if (closed && !outstanding) return Drain::drained;
    if (self) return Drain::would_deadlock;
    return budget_up ? Drain::incomplete : Drain::pending;
  }
};

class Call {
  std::mutex mutex;
  Admission callbacks;
  Decision::Time now{};
  Decision decision{Decision::Time{} + std::chrono::seconds(1)};
  bool started = false;

  void apply(Decision::Input input) {
    std::lock_guard lock(mutex);
    decision.step(input, now);
  }

 public:
  Call() {
    CHECK(callbacks.reserve());
    callbacks.closed = true;
  }

  void dispatch() { apply(Decision::Input::dispatch); }
  void timeout() { apply(Decision::Input::timer); }
  void cancel() { apply(Decision::Input::cancel); }
  void finish() { apply(Decision::Input::finish); }

  void tick() {
    std::lock_guard lock(mutex);
    now += std::chrono::seconds(1);
  }

  template<class Callback>
  bool deliver(Callback callback) {
    Result value;
    {
      std::lock_guard lock(mutex);
      if (started || decision.result() == Result::pending) return false;
      started = true;
      value = decision.result();
    }
    struct Release {
      Call& call;
      ~Release() {
        std::lock_guard lock(call.mutex);
        call.callbacks.release();
      }
    } release{*this};
    callback(value);
    return true;
  }

  Drain poll(bool self = false, bool budget_up = false) {
    std::lock_guard lock(mutex);
    return callbacks.poll(self, budget_up);
  }

  bool reclaimable() {
    std::lock_guard lock(mutex);
    return !decision.in_flight() && callbacks.poll() == Drain::drained;
  }
};

void schedules() {
  // Oracle uses positions in the trace, independent of Call's state.
  std::array<char, 6> order{'C', 'D', 'F', 'N', 'T', 'X'};
  unsigned count = 0;
  do {
    auto pos = [&](char c) { return std::find(order.begin(), order.end(), c); };
    if (pos('F') < pos('D') || pos('X') < pos('T')) continue;
    const bool sent = pos('D') < std::min(pos('C'), pos('T'));
    auto winner = std::min(pos('C'), pos('F'));
    Result expected = pos('T') < winner ? Result::expired :
                      *winner == 'C' ? Result::cancelled : Result::success;
    Call call;
    unsigned deliveries = 0;
    auto notify = [&](Result value) {
      CHECK(++deliveries == 1 && value == expected);
      CHECK(call.poll(true) == Drain::would_deadlock);
      call.cancel();
      CHECK(!call.reclaimable());
    };
    for (char action : order) {
      switch (action) {
        case 'C': call.cancel(); break;
        case 'D': call.dispatch(); break;
        case 'F': call.finish(); break;
        case 'T': call.tick(); break;
        case 'X': call.timeout(); break;
        case 'N': {
          bool ready = winner < pos('N') || pos('X') < pos('N') ||
                       (pos('T') < pos('D') && pos('D') < pos('N'));
          CHECK(call.deliver(notify) == ready);
          CHECK(call.reclaimable() == (ready && (!sent || pos('F') < pos('N'))));
          break;
        }
      }
      CHECK(call.poll(false, true) == (deliveries ? Drain::drained : Drain::incomplete));
    }
    call.deliver(notify);
    CHECK(!call.deliver(notify) && deliveries == 1 && call.reclaimable());
    ++count;
  } while (std::next_permutation(order.begin(), order.end()));
  CHECK(count == 180);
}

void concurrent() {
  for (int i = 0; i < 100; ++i) {
    Call call;
    call.dispatch();
    std::atomic<bool> go{false};
    std::thread transport([&] { while (!go.load()) std::this_thread::yield(); call.finish(); });
    std::thread timer([&] { while (!go.load()) std::this_thread::yield(); call.tick(); call.timeout(); });
    go = true;
    call.cancel();
    CHECK(call.poll() == Drain::pending);
    CHECK(call.deliver([](Result value) { CHECK(value != Result::pending); }));
    transport.join();
    timer.join();
    CHECK(call.reclaimable() && !call.deliver([](Result) {}));
  }
}
}  // namespace

int main() {
  Admission stream;
  CHECK(stream.poll() == Drain::pending);
  CHECK(stream.reserve() && stream.reserve());
  stream.closed = true;
  CHECK(!stream.reserve());
  stream.release();
  CHECK(stream.poll(false, true) == Drain::incomplete);
  stream.release();
  CHECK(stream.poll() == Drain::drained && !stream.reserve());

  Call call;
  call.cancel();
  try {
    call.deliver([](Result) { throw 1; });
    CHECK(false);
  } catch (int) {
    CHECK(call.reclaimable());
  }
  schedules();
  concurrent();
}
