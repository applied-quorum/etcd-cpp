// Deterministically interleave owner events, using the production transitions.
#include "../../src/watch_state.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdio>

using State = etcd::detail::WatchState;
using Stop = etcd::WatchStop;
using Action = State::Action;

void check(bool condition) { if (!condition) std::abort(); }

int main() {
  unsigned schedules = 0;
  // Lose, reconnect, settle, cancel, progress and duplicate settlement.
  // Loss before reconnect is the only constraint on the inputs.
  std::array<int, 6> order{0, 1, 2, 3, 4, 5};
  do {
    if (std::find(order.begin(), order.end(), 1) < std::find(order.begin(), order.end(), 0))
      continue;
    for (bool cancel : {false, true}) {
      State s(100);
      check(s.start().revision == 101);
      s.created();
      check(s.frame(101, 103).action == Action::Deliver);
      bool down = false, closed = false, settled = false, open = true;
      int expected = 100;
      for (int event : order) {
        switch (event) {
          case 0: s.lost(); down = true; open = false; break;
          case 1: down = false; break;
          case 2: s.settled(103); settled = true; expected = 103; break;
          case 3:
            if (cancel) { s.stop(Stop::Cancelled); closed = true; open = false; }
            break;
          case 4:
            s.progress(110);
            if (open && settled) expected = 110;
            break;
          case 5: s.settled(99); break;
        }
        if (!down) {
          auto next = s.start();
          if (!open && !closed && settled) {
            check(next.action == Action::Create && next.revision == expected + 1);
            s.created();
            open = true;
          } else check(next.action == Action::None);
        }
        check(s.safe == expected && bool(s.pending) == !settled);
        check((s.route == State::Route::Closed) == closed);
      }
      ++schedules;
    }
  } while (std::next_permutation(order.begin(), order.end()));
  check(schedules == 720);
  State late(42);
  late.start();
  late.stop(Stop::Cancelled);
  late.created();
  check(late.frame(43, 43).action == Action::None && late.safe == 42);
  State slow(100);
  slow.start();
  slow.created();
  slow.frame(101, 101);
  check(slow.frame(102, 102).action == Action::Cancel);
  check(slow.terminal == Stop::SlowConsumer && slow.safe == 100);
  std::printf("%u owner schedules passed\n", schedules);
}
