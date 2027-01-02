#include "trace.hpp"
#include "../src/lease_state.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace {
using namespace verification;
using Lease = etcd::detail::LeaseState;
using V = Verdict;

void expect(const Trace& trace, V verdict, std::string_view rule,
            Id event = 0, Id related = 0, Id source = 1) {
  const auto result = check(trace);
  if (result.verdict != verdict || result.rule != rule ||
      result.event != event || result.related != related ||
      result.source != (verdict == V::pass ? 0 : source)) {
    std::fprintf(stderr, "expected %s, got %s (source %llu, event %llu, related %llu)\n",
                 rule.data(), result.rule, static_cast<unsigned long long>(result.source),
                 static_cast<unsigned long long>(result.event),
                 static_cast<unsigned long long>(result.related));
    std::abort();
  }
}

Trace capture(std::vector<Event> events) {
  const auto count = events.size();
  return {1, 55, {1}, {{1, 9, std::move(events), End{count}}}};
}

Lease::Time tick(Tick t) {
  return Lease::Time{} + std::chrono::seconds(t);
}

// Observe the actual C++ owner. Only the fixture knows its implementation.
void deadlines() {
  for (Tick arrival : {9, 10, 12}) {
    Lease owner;
    const auto epoch = owner.acquire(tick(0), tick(10)).value();
    const auto sent = owner.begin(epoch, tick(3)).value();
    // No timer runs before dispatch, even after a long pause.
    const bool accepted = owner.renewed(sent, tick(arrival), tick(20));
    const bool healthy = owner.status(tick(arrival)) == Lease::Status::healthy;
    auto trace = capture({{1, 7, 0, Grant{epoch, 10}},
                          {2, 7, 3, Send{1, sent.sequence}},
                          {3, 7, arrival, Reply{2, 20}},
                          {4, 7, arrival, Decision{3, accepted, healthy}}});
    expect(trace, V::pass, "ok");
    auto& decision = std::get<Decision>(trace.sources[0].events.back().observation);
    decision.healthy = !healthy;
    expect(trace, V::fail, "lease.authority", 4, 3);
    decision.accepted = !accepted;
    expect(trace, V::fail, "lease.renewal", 4, 3);
  }
}

void replacement() {
  Lease owner;
  const auto old = owner.acquire(tick(0), tick(10)).value();
  const auto first = owner.begin(old, tick(1)).value();
  owner.failed(first, tick(2));
  const auto second = owner.begin(old, tick(3)).value();
  const auto healthy = [&](int t) { return owner.status(tick(t)) == Lease::Status::healthy; };
  const Decision retired{5, owner.renewed(first, tick(4), tick(11)), healthy(4)};
  const auto fresh = owner.acquire(tick(11), tick(21)).value();
  const auto request = owner.begin(fresh, tick(12)).value();
  // Both requests are attempt 1. Only the generation distinguishes them.
  const Decision stale{9, owner.renewed(first, tick(13), tick(40)), healthy(13)};
  const Decision valid{11, owner.renewed(request, tick(14), tick(24)), healthy(14)};
  expect(capture({{1, 7, 0, Grant{old, 10}}, {2, 7, 1, Send{1, first.sequence}},
                  {3, 7, 2, Retire{2}}, {4, 7, 3, Send{1, second.sequence}},
                  {5, 7, 4, Reply{2, 11}}, {6, 7, 4, retired},
                  {7, 7, 11, Grant{fresh, 21}}, {8, 7, 12, Send{7, request.sequence}},
                  {9, 7, 13, Reply{2, 40}}, {10, 7, 13, stale},
                  {11, 7, 14, Reply{8, 24}}, {12, 7, 14, valid}}), V::pass, "ok");
}

void retries() {
  // Retired attempt, valid renewal, duplicate, new generation, stale reply.
  auto trace = capture({
      {1, 7, 0, Grant{1, 10}}, {2, 7, 1, Send{1, 1}}, {3, 7, 2, Retire{2}},
      {4, 7, 3, Send{1, 2}}, {5, 7, 4, Reply{2, 50}}, {6, 7, 4, Decision{5, false, false}},
      {7, 7, 5, Reply{4, 20}}, {8, 7, 5, Decision{7, true, true}},
      {9, 7, 6, Reply{4, 50}}, {10, 7, 6, Decision{9, false, true}},
      {11, 7, 12, Send{1, 3}}, {12, 7, 13, Lost{1}}, {13, 7, 14, Grant{2, 24}},
      {14, 7, 15, Send{13, 1}}, {15, 7, 16, Reply{11, 50}},
      {16, 7, 16, Decision{15, false, true}}, {17, 7, 17, Reply{14, 17}},
      {18, 7, 17, Decision{17, false, false}}});
  expect(trace, V::pass, "ok");
  for (Id seq : {6, 10, 16, 18}) {
    auto bad = trace;
    std::get<Decision>(bad.sources[0].events[seq - 1].observation).accepted = true;
    expect(bad, V::fail, "lease.renewal", seq, seq - 1);
  }
  auto& src = trace.sources[0];
  src.events.pop_back();
  --src.end->count;
  expect(trace, V::invalid, "reply.missing_decision", 17);
  src.events.back().operation = 8;
  expect(trace, V::invalid, "lease.missing_grant", 17);
}

void cancellation() {
  auto trace = capture({{1, 8, 0, Start{}}, {2, 8, 1, Cancel{1}},
                        {3, 8, 2, Terminal{1}}});
  expect(trace, V::pass, "ok");
  // The observer can also see cancellation after completion.
  auto& src = trace.sources[0];
  std::swap(src.events[1].observation, src.events[2].observation);
  expect(trace, V::pass, "ok");
  src.events.push_back({4, 8, 3, Terminal{1}});
  src.end = End{4};
  expect(trace, V::fail, "call.single_terminal", 4, 2);

  trace.required_sources.insert(2);
  expect(trace, V::invalid, "trace.missing_source", 0, 0, 2);
  trace.sources.push_back({2, 10, {{1, 8, 0, Start{}}, {2, 8, 0, Terminal{1}}}, End{2}});
  expect(trace, V::fail, "call.single_terminal", 4, 2);
  trace.sources.back().end.reset();
  expect(trace, V::invalid, "source.complete", 0, 0, 2);
}

void malformed() {
  expect(capture({{1, 7, 0, Grant{1, 10}}, {2, 7, 1, Send{1, 1}}}),
         V::invalid, "send.unresolved", 2);
  auto trace = capture({{1, 5, 1, Start{}}, {2, 5, 2, Cancel{1}}});
  expect(trace, V::invalid, "call.missing_terminal", 1);
  auto& src = trace.sources.front();
  src.events.back().sequence = 3;
  expect(trace, V::invalid, "event.order_or_identity", 3, 1);
  src.events.back() = {2, 5, 0, Terminal{1}};
  expect(trace, V::invalid, "event.order_or_identity", 2, 1);
  src.events.back() = {2, 5, 2, Terminal{0}};
  expect(trace, V::invalid, "terminal.start", 2);
  src.end = End{3};
  expect(trace, V::invalid, "source.complete");
  src.end = End{2};
  src.clock_domain = 0;
  expect(trace, V::invalid, "source.complete");
  trace.version = 2;
  expect(trace, V::invalid, "trace.header", 0, 0, 0);
  expect(capture({{1, 7, 0, Grant{1, 10}}, {2, 7, 1, Send{1, 0}}}),
         V::invalid, "send.fields", 2, 1);
  expect(capture({{1, 7, 0, Grant{1, 10}}, {2, 7, 1, Send{1, 1}},
                  {3, 8, 2, Grant{1, 10}}, {4, 8, 3, Reply{2, 20}}}),
         V::invalid, "reply.send", 4, 2);
}
}  // namespace

int main() {
  deadlines();
  replacement();
  retries();
  cancellation();
  malformed();
  std::puts("Lease, cancellation and trace integrity checks passed.");
}
