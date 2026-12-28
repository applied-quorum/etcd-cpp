#include "store.hpp"
#include "../../src/unary_decision.hpp"

#include <iostream>
#include <sstream>

namespace {
using namespace dst;
using namespace std::chrono_literals;
using Call = etcd::detail::UnaryDecision;
using Result = Call::Result;
enum Phase { send, receive, apply, respond, deliver, timeout, reset };
enum Direction { request, response, both };

struct Faults {
  Tick transit = 1ms;
  Tick stall{};
  Tick reply_delay{};
  Tick partition_begin{};
  Tick partition_end{};
  Direction blocked = both;
  unsigned drop_response_number = 0;
  unsigned loss_percent = 0;
  bool disconnect = false;

  bool drop(Direction link, Tick now, unsigned ordinal, std::uint64_t draw) const {
    if ((blocked == both || blocked == link) && partition_begin <= now &&
        now < partition_end) return true;
    if (link == response && ordinal == drop_response_number) return true;
    return draw % 100 < loss_percent;
  }
};

void check(bool ok) {
  if (!ok) throw std::runtime_error("transport invariant failed");
}

struct Observation {
  Result result;
  bool committed;
  std::string trace;
};

// A single unary attempt. An accepted request may commit after a reset.
// A dropped message is retired by the scripted transport at the deadline.
Observation run(Store& store, unsigned ordinal, Id seed, Faults faults,
                const std::string* replay = nullptr) {
  Scheduler<Phase> sim(seed);
  std::mt19937_64 losses(seed + 1);
  Call call(Call::Time{} + 100ms);
  auto initial = store.head();
  bool disconnected = false;
  std::ostringstream trace;
  std::istringstream recorded(replay ? *replay : "");
  sim.post(0ns, send);
  sim.post(100ms, timeout);
  if (faults.disconnect) sim.post(2ms, reset);
  std::string expected;
  auto choose = [&](Tick, const auto& ready, Id draw) {
    auto id = ready[draw % ready.size()].id;
    if (replay && (!std::getline(recorded, expected) || !(std::istringstream(expected) >> id)))
      throw Divergence("missing transport choice");
    return id;
  };
  sim.run(choose, [&](const auto& e) {
    const auto now = sim.now();
    const auto time = Call::Time{} + std::chrono::duration_cast<Call::Time::duration>(now);
    std::ostringstream row;
    row << e.id << ' ' << now.count() << ' ' << e.parent << ' ' << e.payload;
    auto lost = [&](Direction link) {
      auto draw = losses();
      bool drop = faults.drop(link, now, ordinal, draw);
      row << " loss " << draw << ' ' << drop;
      return drop;
    };
    switch (e.payload) {
      case send:
        if (call.step(Call::Input::dispatch, time).send) sim.post(now + faults.transit, receive);
        break;
      case receive:
        if (!disconnected && !lost(request)) sim.post(now + faults.stall, apply);
        break;
      case apply:
        store.commit({{"key", std::to_string(ordinal)}});
        sim.post(now, respond);
        break;
      case respond:
        sim.post(now + faults.transit + faults.reply_delay, deliver);
        break;
      case deliver:
        if (!disconnected && !lost(response)) call.step(Call::Input::finish, time);
        break;
      case timeout:
        call.step(Call::Input::timer, time);
        if (call.in_flight()) call.step(Call::Input::finish, time);
        break;
      case reset:
        disconnected = true;
        // Model the local cancellation triggered by a connection reset.
        call.step(Call::Input::cancel, time);
        if (call.in_flight()) call.step(Call::Input::finish, time);
        break;
    }
    row << " head " << store.head() << " result " << static_cast<int>(call.result());
    if (replay && row.str() != expected) throw Divergence("transport step changed");
    trace << row.str() << '\n';
  });
  if (replay && trace.str() != *replay) throw Divergence("extra transport steps");
  check(!call.in_flight() && call.result() != Result::pending);
  check(store.head() <= initial + 1);
  return {call.result(), store.head() != initial, trace.str()};
}
}  // namespace

int main() {
  Store store;
  Faults scripted;
  scripted.drop_response_number = 3;
  for (unsigned i = 1; i <= 3; ++i) {
    auto r = run(store, i, 10, scripted);
    check(r.committed && r.result == (i == 3 ? Result::expired : Result::success));
  }
  check(store.get("key")->value == "3");
  Faults partition;
  partition.partition_end = 50ms;
  for (Direction link : {request, response, both}) {
    partition.blocked = link;
    auto r = run(store, 4, 10, partition);
    check(r.result == Result::expired && r.committed == (link == response));
  }
  Faults delayed;
  delayed.reply_delay = 110ms;
  auto late = run(store, 5, 10, delayed);
  check(late.result == Result::expired && late.committed);
  Faults stall;
  stall.stall = 150ms;
  auto slow = run(store, 6, 10, stall);
  check(slow.result == Result::expired && slow.committed);
  stall.disconnect = true;
  auto reset_call = run(store, 7, 10, stall);
  check(reset_call.result == Result::cancelled && reset_call.committed);

  Faults random;
  random.loss_percent = 5;
  unsigned delivered = 0, lost_request = 0, lost_reply = 0;
  for (Id seed = 0; seed < 256; ++seed) {
    Store a, b;
    auto r = run(a, 1, seed, random);
    auto replay = run(b, 1, seed, random, &r.trace);
    check(replay.result == r.result && replay.committed == r.committed);
    check(r.result == Result::expired || (r.committed && r.result == Result::success));
    if (!r.committed) ++lost_request;
    else if (r.result == Result::expired) ++lost_reply;
    else ++delivered;
  }
  check(delivered && lost_request && lost_reply);
  std::cout << delivered << " delivered, " << lost_request << " requests and "
            << lost_reply << " replies dropped\n";
}
