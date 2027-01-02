#pragma once

// Test-only, in-memory trace v1. One serialized observer owns each lifecycle.
// Links name earlier sequence numbers in that source, never a wall-clock time.
// Keep synthetic identifiers only. There is no payload or free text field.
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <variant>
#include <vector>

namespace verification {
using Id = std::uint64_t;
using Tick = std::int64_t;

struct Grant { Id generation; Tick cutoff; };
struct Send { Id grant, attempt; };
struct Retire { Id send; };
struct Lost { Id grant; };
struct Reply { Id send; Tick proposed_cutoff; };
struct Decision { Id reply; bool accepted, healthy; };
struct Start {};
struct Cancel { Id start; };
struct Terminal { Id start; };

using Observation = std::variant<Grant, Send, Retire, Lost, Reply, Decision,
                                 Start, Cancel, Terminal>;
struct Event {
  Id sequence, operation;
  Tick tick;  // Monotonic dispatch time, in source-local ticks.
  Observation observation;
};
struct End { Id count; };
struct Source {
  Id id, clock_domain;
  std::vector<Event> events;
  std::optional<End> end;
};
struct Trace {
  Id version, run;
  std::set<Id> required_sources;
  std::vector<Source> sources;
};

enum class Verdict { pass, fail, invalid };
struct Result {
  Verdict verdict;
  const char* rule;
  Id source = 0, event = 0, related = 0;
};

namespace detail {
struct History {
  Id grant = 0, generation = 0, last_attempt = 0, pending = 0;
  Tick cutoff = 0;
  bool healthy = false, lost = false;
  Id reply = 0, start = 0, terminal = 0;
};

inline Result inspect(const Source& source) {
  const auto& events = source.events;
  if (!source.id || !source.clock_domain || events.empty() || !source.end ||
      source.end->count != events.size())
    return {Verdict::invalid, "source.complete", source.id};

  Result result{Verdict::pass, "ok"};
  std::map<Id, History> histories;
  Id previous = 0;
  Tick last_tick = 0;
  for (const auto& event : events) {
    const auto seq = event.sequence;
    auto invalid = [&](const char* rule, Id related = 0) {
      return Result{Verdict::invalid, rule, source.id, seq, related};
    };
    auto fail = [&](const char* rule, Id related) {
      if (result.verdict == Verdict::pass)
        result = {Verdict::fail, rule, source.id, seq, related};
    };
    if (!event.operation || seq != previous + 1 || (previous && event.tick < last_tick))
      return invalid("event.order_or_identity", previous);
    previous = seq;
    last_tick = event.tick;

    auto& h = histories[event.operation];
    const auto& obs = event.observation;
    // Dispatch and the resulting decision are one serialized transition.
    if (h.reply && !std::holds_alternative<Decision>(obs))
      return invalid("reply.missing_decision", h.reply);
    auto is_send = [&](Id ref) {
      return ref && ref < seq && events[ref - 1].operation == event.operation &&
             std::holds_alternative<Send>(events[ref - 1].observation);
    };

    if (std::holds_alternative<Start>(obs)) {
      if (h.start || h.grant) return invalid("call.identity");
      h.start = seq;
    } else if (auto cancel = std::get_if<Cancel>(&obs)) {
      if (!h.start || cancel->start != h.start) return invalid("cancel.start", cancel->start);
    } else if (auto done = std::get_if<Terminal>(&obs)) {
      if (!h.start || done->start != h.start) return invalid("terminal.start", done->start);
      if (h.terminal) fail("call.single_terminal", h.terminal);
      else h.terminal = seq;
    } else if (auto grant = std::get_if<Grant>(&obs)) {
      if (h.start || !grant->generation || grant->cutoff <= event.tick)
        return invalid("grant.fields");
      if (grant->generation <= h.generation || (h.grant && !h.lost && event.tick < h.cutoff))
        fail("lease.fresh_grant", h.grant);
      h = History{};
      h.generation = grant->generation;
      h.grant = seq;
      h.cutoff = grant->cutoff;
      h.healthy = true;
    } else if (!h.grant) {
      return invalid("lease.missing_grant");
    } else if (auto send = std::get_if<Send>(&obs)) {
      if (send->grant != h.grant || !send->attempt)
        return invalid("send.fields", send->grant);
      if (send->attempt <= h.last_attempt || h.pending || h.lost || event.tick >= h.cutoff)
        fail("lease.valid_send", h.grant);
      h.pending = seq;
      h.last_attempt = send->attempt;
    } else if (auto retired = std::get_if<Retire>(&obs)) {
      if (!is_send(retired->send)) return invalid("retire.send", retired->send);
      if (retired->send == h.pending) {
        h.pending = 0;
        h.healthy = false;
      }
    } else if (auto lost = std::get_if<Lost>(&obs)) {
      if (lost->grant != h.grant) return invalid("loss.grant", lost->grant);
      h.lost = true;
      h.pending = 0;
      h.healthy = false;
    } else if (auto reply = std::get_if<Reply>(&obs)) {
      if (!is_send(reply->send)) return invalid("reply.send", reply->send);
      h.reply = seq;
    } else if (auto decision = std::get_if<Decision>(&obs)) {
      if (!h.reply || decision->reply != h.reply)
        return invalid("decision.reply", decision->reply);
      const auto& dispatch = events[h.reply - 1];
      const auto& reply = std::get<Reply>(dispatch.observation);
      const bool live = !h.lost && dispatch.tick < h.cutoff;
      const bool current = reply.send == h.pending;
      const bool eligible = current && live && dispatch.tick < reply.proposed_cutoff;
      // Derive the next expectation from inputs, never the observed decision.
      if (current) {
        h.pending = 0;
        h.healthy = eligible;
        if (eligible) h.cutoff = reply.proposed_cutoff;
      }
      if (decision->accepted != eligible) fail("lease.renewal", h.reply);
      if (decision->healthy != (h.healthy && live && event.tick < h.cutoff))
        fail("lease.authority", h.reply);
      h.reply = 0;
    }
  }
  for (const auto& entry : histories) {
    const auto& h = entry.second;
    if (h.reply) return {Verdict::invalid, "reply.missing_decision", source.id, h.reply};
    if (h.pending) return {Verdict::invalid, "send.unresolved", source.id, h.pending};
    if (h.start && !h.terminal)
      return {Verdict::invalid, "call.missing_terminal", source.id, h.start};
  }
  return result;
}
}  // namespace detail

// Incomplete evidence takes precedence over a provisional violation.
// Source order breaks diagnostic ties. Clocks are never compared across sources.
inline Result check(const Trace& trace) {
  if (trace.version != 1 || !trace.run || trace.required_sources.empty())
    return {Verdict::invalid, "trace.header"};
  auto missing = trace.required_sources;
  Result result{Verdict::pass, "ok"};
  for (const auto& source : trace.sources) {
    if (!missing.erase(source.id)) return {Verdict::invalid, "trace.source", source.id};
    const auto local = detail::inspect(source);
    if (local.verdict == Verdict::invalid) return local;
    if (result.verdict == Verdict::pass) result = local;
  }
  if (!missing.empty()) return {Verdict::invalid, "trace.missing_source", *missing.begin()};
  return result;
}
}  // namespace verification
