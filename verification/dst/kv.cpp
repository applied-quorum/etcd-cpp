// Exhaust all equal-time choices. Advancing the virtual clock and delivering
// the timer are separate events, so completion can beat a late timer.
#include "scheduler.hpp"
#include <etcd/txn.hpp>
#include "../../src/kv_decision.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

using Decision = etcd::detail::KvDecision;
using Input = Decision::Input;
using etcd::errc;

enum Event { submit, cancel, close_client, expire, timer, finish };
using Order = std::array<Event, 6>;

void exercise(const Order& order, bool write, bool lost, bool classified) {
  dst::Scheduler<Event> scheduler(12);
  for (auto event : Order{submit, cancel, close_client, expire, timer, finish})
    scheduler.post({}, event);

  using namespace std::chrono_literals;
  auto now = Decision::Time{};
  auto deadline = now + 10ms;
  Decision op(deadline, classified);
  unsigned index = 0, sends = 0, notifications = 0;
  bool pending = true, sent = false;
  std::optional<errc> cause;
  auto select = [&](auto, const auto& ready, auto) {
    for (auto& e : ready) if (e.payload == order[index]) return e.id;
    throw std::logic_error("invalid replay");
  };
  auto execute = [&](auto e) {
    ++index;
    auto event = e.payload;
    if (event == expire) { now = deadline; return; }
    if (event == finish && !sent) return;
    Input input = event == submit ? Input::dispatch :
                  event == finish ? Input::finish :
                  event == timer ? Input::timer : Input::cancel;
    auto actions = op.step(input, now,
        event == finish && lost ? std::optional{errc::unavailable} : std::nullopt);
    sends += actions.send;
    notifications += actions.notify;

    // Independent oracle based on the first terminal event in the trace.
    if (pending) {
      if (event == submit && now < deadline) sent = true;
      else {
        pending = false;
        if (now >= deadline) cause = errc::deadline_exceeded;
        else if (event != finish) cause = errc::cancelled;
        else if (lost) cause = errc::unavailable;
      }
    }
    auto error = op.error();
    if (sends != unsigned(sent) || notifications != unsigned(!pending) ||
        bool(error) != bool(cause) ||
        (error && (error->cause() != *cause ||
          error->code() != (write && sent ? errc::outcome_unknown : *cause))))
      throw std::logic_error("incorrect dispatch, publication or certainty");
  };
  scheduler.run(select, execute);
  if (pending || op.in_flight()) throw std::logic_error("attempt not retired");
}

int main() {
  Order order{submit, cancel, close_client, expire, timer, finish};
  int count = 0;
  do {
    auto before = [&](Event a, Event b) {
      return std::find(order.begin(), order.end(), a) < std::find(order.begin(), order.end(), b);
    };
    if (!before(submit, finish) || !before(expire, timer)) continue;
    for (bool write : {false, true}) for (bool lost : {false, true}) {
      exercise(order, write, lost, write);
      ++count;
    }
    for (bool yes : {false, true}) for (bool no : {false, true}) {
      auto request = etcd::Txn{}.when(etcd::version("k") == 1)
          .then(yes ? etcd::put("k", "then") : etcd::get("k"))
          .otherwise(no ? etcd::put("k", "else") : etcd::get("k"));
      for (bool lost : {false, true}) {
        exercise(order, yes || no, lost, request.may_write());
        ++count;
      }
    }
  } while (std::next_permutation(order.begin(), order.end()));
  std::cout << count << " ordered KV schedules passed\n";
  return count == 2160 ? 0 : 1;
}
