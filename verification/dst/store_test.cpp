#include "store.hpp"

#include <iostream>

using namespace dst;
using namespace std::chrono_literals;

namespace {
void check(bool ok) {
  if (!ok) throw std::runtime_error("store invariant failed");
}

template<class Error>
void rejects(auto fn) {
  try { fn(); } catch (const Error&) { return; }
  throw std::runtime_error("expected rejection");
}

void revisions() {
  Store s;
  s.commit({{"a", "old"}, {"b", "base"}});
  s.commit({{"a", "new"}});
  check(s.txn("a", 2, {{"a", {}}, {"c", ""}}));
  check(!s.txn("a", 1, {{"x", "wrong"}}));
  check(s.head() == 4 && s.get("c")->value == "" && !s.get("a"));
  check(s.get("a", 3)->version == 2 && s.get("a", 3)->created == 2);
  rejects<std::invalid_argument>([&] { s.commit({{"a", "x"}, {"z", "y", 9}}); });
  rejects<std::invalid_argument>([&] { s.commit({{"b", "1"}, {"b", "2"}}); });
  check(!s.get("a") && s.head() == 4);
  auto snapshot = s.range("a", "c", 3);
  s.compact(3);
  check(s.records() == 4 && s.get("b", 3)->value == "base");
  rejects<Compacted>([&] { s.range("x", "z", 2); });
  rejects<Compacted>([&] { s.watch(2); });
  rejects<FutureRevision>([&] { s.get("a", 5); });
  auto history = s.watch(3);
  check(history.size() == 2 && history.at(4).size() == 2);
  check(!history.at(4).front().value && history.at(4).back().key == "c");
  s.commit({{"a", "again"}});
  s.compact(4);
  check(!s.watch(4).at(4).front().value && !s.get("a", 4));
  s.compact(5);
  check(s.get("a")->created == 5 && s.get("a")->version == 1 && s.records() == 3);
  check(snapshot.size() == 2 && snapshot.front().value == "new");
  s.commit({{"missing", {}}});
  check(s.head() == 5);
}

void leases() {
  Store s;
  Scheduler<Expiry> sim(7);
  auto post = [&](Expiry e) { sim.post(e.due, e); };
  post(s.grant(1, 10s, 0s));
  post(s.grant(2, 20s, 0s));
  s.commit({{"a", "1", 1}, {"b", "2", 1}, {"c", "3", 1}});
  s.commit({{"c", "4", 2}});
  sim.post(8s, {});  // Control event for renewal.
  sim.run([](Tick, const auto& ready, auto draw) { return ready[draw % ready.size()].id; },
          [&](const auto& event) {
    auto now = sim.now();
    if (now == 8s) post(s.renew(1, now));
    else if (now == 10s) check(!s.expire(event.payload, now) && s.get("a"));
    else if (now == 18s) {
      check(s.expire(event.payload, now) && !s.get("a") && !s.get("b") && s.get("c"));
      check(s.watch(4).at(4).size() == 2);
    } else check(s.expire(event.payload, now) && !s.get("c"));
  });
  auto stale = s.grant(1, 1s, 21s);
  check(s.revoke(1));
  auto current = s.grant(1, 1s, 21s);
  check(!s.expire(stale, 22s) && s.expire(current, 22s) && !s.revoke(1));
}
}  // namespace

int main() {
  revisions();
  leases();
  std::cout << "MVCC and lease checks passed\n";
}
