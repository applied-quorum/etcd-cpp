// Deterministic virtual time. No timer callback is dispatched during a pause.
#include "../../src/lease_state.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

using Lease = etcd::detail::LeaseState;
using Status = Lease::Status;

Lease::Time tick(int n) {
  return Lease::Time{} + std::chrono::seconds(n);
}

void check(bool ok) {
  if (!ok) std::abort();
}

int main() {
  for (int arrival : {9, 10, 11}) {
    Lease owner;
    check(owner.status(tick(0)) == Status::idle);
    check(!owner.acquire(tick(0), tick(0)));
    const auto epoch = owner.acquire(tick(0), tick(10)).value();
    const auto request = owner.begin(epoch, tick(1)).value();
    owner.suspect(epoch, tick(2));
    check(!owner.acquire(tick(2), tick(30)));
    check(!owner.begin(epoch, tick(2)));
    // The reply is the first event processed on resuming.
    check(owner.renewed(request, tick(arrival), tick(20)) == (arrival < 10));
    check(owner.status(tick(arrival)) ==
          (arrival < 10 ? Status::healthy : Status::unsafe));
    check(!owner.renewed(request, tick(12), tick(50)));
    check(owner.status(tick(20)) == Status::unsafe);
  }

  Lease retry;
  const auto epoch = retry.acquire(tick(0), tick(10)).value();
  const auto first = retry.begin(epoch, tick(1)).value();
  retry.failed(first, tick(2));
  const auto next = retry.begin(epoch, tick(3)).value();
  check(!retry.renewed(first, tick(4), tick(30)));
  check(retry.status(tick(4)) == Status::suspect);
  check(!retry.renewed(next, tick(5), tick(5)));
  check(retry.status(tick(5)) == Status::suspect);
  check(retry.renewed(retry.begin(epoch, tick(6)).value(), tick(6), tick(15)));
  check(retry.status(tick(15)) == Status::unsafe);

  // Reacquire after a pause or a confirmed loss. Interleave old callbacks
  // with the new refresh and check its exact cutoff, even if already healthy.
  unsigned schedules = 0;
  for (bool revoked : {false, true}) {
    std::array<int, 6> order{0, 1, 2, 3, 4, 5};
    do {
      Lease owner;
      const auto old = owner.acquire(tick(0), tick(10)).value();
      const auto stale = owner.begin(old, tick(1)).value();
      if (revoked) owner.lost(old);
      const int start = revoked ? 2 : 11;
      check(owner.status(tick(start)) == (revoked ? Status::lost : Status::unsafe));
      const auto current = owner.acquire(tick(start), tick(25)).value();
      check(current == old + 1);
      owner.suspect(current, tick(start));
      const auto pending = owner.begin(current, tick(start)).value();
      bool refreshed = false;
      int time = start;
      for (int event : order) {
        const auto now = tick(++time);
        switch (event) {
          case 0: check(!owner.renewed(stale, now, tick(60))); break;
          case 1: owner.failed(stale, now); break;
          case 2: owner.lost(old); break;
          case 3: owner.suspect(old, now); break;
          case 4: check(!owner.begin(old, now)); break;
          case 5:
            check(owner.renewed(pending, now, tick(35)));
            refreshed = true;
            break;
        }
        check(owner.status(now) == (refreshed ? Status::healthy : Status::suspect));
      }
      check(owner.status(tick(34)) == Status::healthy);
      check(owner.status(tick(35)) == Status::unsafe);
      ++schedules;
    } while (std::next_permutation(order.begin(), order.end()));
  }
  std::printf("Verified %u lease schedules and deadline boundaries.\n", schedules);
}
