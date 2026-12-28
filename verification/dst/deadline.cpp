#include "scheduler.hpp"
#include "../../src/unary_decision.hpp"

#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

namespace {
using namespace std::chrono_literals;
using namespace dst;
using Decision = etcd::detail::UnaryDecision;
using Input = Decision::Input;
using Result = Decision::Result;
constexpr Tick deadline = 100ms;

void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

enum Kind { dispatch, reply, timer, cancel, enqueue, start, returned, drain, noise };
constexpr const char* names[] = {"dispatch", "reply", "timer", "cancel", "enqueue",
                                 "start", "return", "drain", "noise"};
constexpr const char* results[] = {"pending", "success", "cancelled", "expired"};
using Sim = Scheduler<Kind>;
struct Scenario {
  std::uint64_t seed;
  Tick response = deadline;
  Tick alarm = deadline;
  std::vector<Kind> inputs{noise, drain, cancel};
  bool faulty = false;
  Tick cancellation = deadline;
};

struct Stop {};
struct Run {
  std::string trace;
  std::string failure;
  std::string order;
  Result outcome = Result::pending;
  unsigned steps = 0;
  bool drained_in_flight = false;
};

Decision::Time at(Tick t) {
  return Decision::Time{std::chrono::duration_cast<Decision::Time::duration>(t)};
}

// Replay consumes recorded choices and compares each complete transition.
// A different enabled set, state, failure or trace length is divergence.
Run simulate(const Scenario& s, const std::string* replay = nullptr) {
  Sim sim(s.seed);
  Decision op(at(deadline));
  Run run;
  std::istringstream source(replay ? *replay : "");
  std::string expected;
  auto record = [&](const std::string& line) {
    if (replay && line != expected) throw Divergence("trace mismatch at " + line);
    run.trace += line + "\n";
  };
  std::ostringstream header;
  header << "dst-v1 unary-v1 seed " << s.seed << " response_ns " << s.response.count()
         << " timer_ns " << s.alarm.count() << " cancel_ns " << s.cancellation.count() << " stale_clock " << s.faulty << " inputs";
  for (Kind k : s.inputs) header << ' ' << names[k];
  if (replay) std::getline(source, expected);
  record(header.str());

  sim.post(0ns, dispatch);
  sim.post(s.alarm, timer);
  for (Kind k : s.inputs) sim.post(k == noise ? 1ms : (k == cancel ? s.cancellation : deadline), k);

  std::ostringstream line;
  auto select = [&](Tick now, const auto& ready, std::uint64_t draw) {
    Id id = ready[draw % ready.size()].id;
    if (replay) {
      if (!std::getline(source, expected) || !(std::istringstream(expected) >> id))
        throw Divergence("missing choice");
    }
    line.str("");
    line << id << " ns " << now.count() << " draw " << draw << " ready";
    for (const auto& e : ready) line << ' ' << e.id << '/' << names[e.payload];
    if (replay && !expected.starts_with(line.str() + " event "))
      throw Divergence("time, draw or ready set changed");
    return id;
  };

  bool reserved = true, running = false, drained = false;
  unsigned notifications = 0;
  auto execute = [&](const Sim::Event& e) {
    ++run.steps;
    const auto before = op.result();
    const auto now = sim.now();
    Decision::Actions actions;
    switch (e.payload) {
      case dispatch:
        actions = op.step(Input::dispatch, at(now));
        if (actions.send) sim.post(s.response, reply);
        break;
      case reply:
        run.order += 'R';
        // Negative control samples a stale timestamp on the completion path.
        actions = op.step(Input::finish, at(s.faulty ? 0ns : now));
        break;
      case timer:
        run.order += 'T';
        actions = op.step(Input::timer, at(now));
        break;
      case cancel:
        run.order += 'C';
        actions = op.step(Input::cancel, at(now));
        break;
      case enqueue:
        require(reserved && !drained, "enqueue after drain");
        sim.post(now, start);
        break;
      case start:
        require(!running && reserved && !drained, "invalid callback start");
        running = true;
        sim.post(now + 1ms, returned);
        break;
      case returned:
        require(running && reserved, "unmatched return");
        running = reserved = false;
        sim.post(now, drain);
        break;
      case drain:
        drained = !reserved;
        if (drained && op.in_flight()) run.drained_in_flight = true;
        break;
      case noise: break;
    }
    if (actions.notify) {
      require(++notifications == 1, "duplicate completion");
      sim.post(now, enqueue);
    }
    run.outcome = op.result();
    if (before != Result::pending) require(before == run.outcome, "outcome changed");
    if (before == Result::pending && now >= deadline && run.outcome == Result::success)
      run.failure = "success_at_or_after_deadline";
    line << " event " << names[e.payload] << " parent " << e.parent
         << " result " << results[static_cast<int>(run.outcome)]
         << " flight " << op.in_flight() << " reserved " << reserved
         << " running " << running << " drained " << drained;
    if (!run.failure.empty()) line << " FAIL " << run.failure;
    record(line.str());
    if (!run.failure.empty()) throw Stop{};
  };

  try {
    sim.run(select, execute);
    require(notifications == 1 && drained && !running && !op.in_flight(), "unfinished call");
  } catch (const Stop&) {
    // Preserve only the prefix through the first violation.
  }
  if (replay && run.trace != *replay) throw Divergence("trace length mismatch");
  return run;
}

// Remove groups of independent external inputs, never internal consequences.
// Re-execute each candidate so missing causes cannot leave orphan events.
Scenario minimize(Scenario s, const std::string& failure) {
  require(!failure.empty(), "expected failure");
  for (auto width = s.inputs.size(); width; width /= 2) {
    for (std::size_t i = 0; i + width <= s.inputs.size();) {
      auto candidate = s;
      candidate.inputs.erase(candidate.inputs.begin() + i, candidate.inputs.begin() + i + width);
      if (simulate(candidate).failure == failure) s = candidate;
      else ++i;
    }
  }
  return s;
}

void check_replay(const Scenario& s, const Run& run) {
  for (int i = 0; i < 2; ++i)
    require(simulate(s, &run.trace).trace == run.trace, "replay changed");
  auto invalid = run.trace;
  invalid.replace(invalid.find('\n') + 1, 1, "999");
  auto changed = run.trace;
  changed.replace(changed.find("1/dispatch"), 1, "2");
  for (const auto& bad : {run.trace + "extra\n", run.trace.substr(0, run.trace.size() / 2),
                          invalid, changed}) {
    try {
      simulate(s, &bad);
      throw std::runtime_error("accepted invalid trace");
    } catch (const Divergence&) {}
  }
}

void scheduler_checks() {
  Sim sim(1);
  sim.post(5ms, dispatch);
  sim.post(9ms, timer);
  std::vector<Kind> events;
  auto first = [](Tick, const auto& ready, auto) { return ready.front().id; };
  sim.run(first, [&](const Sim::Event& e) {
    require(e.due == sim.now(), "early or late event");
    events.push_back(e.payload);
    if (e.payload == dispatch) sim.post(sim.now(), reply);
    if (e.payload == reply) require(e.parent == 1, "lost parent");
  });
  require(events == std::vector<Kind>{dispatch, reply, timer}, "skipped runnable work");
  try {
    sim.post(8ms, timer);
    throw std::runtime_error("accepted past event");
  } catch (const std::invalid_argument&) {}
  sim.post(10ms, noise);
  try {
    sim.run(first, [&](const auto&) { sim.post(sim.now(), noise); }, 4);
  } catch (const std::runtime_error& e) {
    if (std::string(e.what()) == "step limit") return;
    throw;
  }
  throw std::runtime_error("unbounded schedule");
}

void boundaries() {
  std::set<std::string> orders;
  for (unsigned seed = 0; seed < 256; ++seed) {
    Scenario s{seed};
    auto run = simulate(s);
    require(run.failure.empty() && run.outcome == Result::expired, "deadline lost");
    require(simulate(s).trace == run.trace, "unstable seed");
    orders.insert(run.order);
    s.response = 99ms;
    require(simulate(s).outcome == Result::success, "early reply lost");
    s.response = 101ms;
    s.alarm = 102ms;
    s.cancellation = 98ms;
    auto cancelled = simulate(s);
    require(cancelled.outcome == Result::cancelled && cancelled.drained_in_flight,
            "drain lost independence from transport cleanup");
    s.inputs.clear();
    require(simulate(s).outcome == Result::expired, "late timer allowed success");
  }
  require(orders == std::set<std::string>{"CRT", "CTR", "RCT", "RTC", "TCR", "TRC"},
          "missing boundary permutation");
}

// Recover scenario inputs from the trace instead of rediscovering the seed.
Scenario read_scenario(const std::string& trace) {
  std::istringstream in(trace.substr(0, trace.find('\n')));
  Scenario s{};
  auto field = [&](const char* name) {
    std::string key;
    if (!(in >> key) || key != name) throw Divergence("invalid trace header");
  };
  auto tick = [&](const char* name) {
    field(name);
    Tick::rep ns{};
    if (!(in >> ns) || ns < 0 || ns > (Tick::max() - 1ms).count())
      throw Divergence("invalid trace time");
    return Tick(ns);
  };
  field("dst-v1");
  field("unary-v1");
  field("seed");
  in >> s.seed;
  s.response = tick("response_ns");
  s.alarm = tick("timer_ns");
  s.cancellation = tick("cancel_ns");
  field("stale_clock");
  in >> s.faulty;
  field("inputs");
  s.inputs.clear();
  std::string name;
  while (in >> name) {
    if (name == "noise") s.inputs.push_back(noise);
    else if (name == "cancel") s.inputs.push_back(cancel);
    else if (name == "drain") s.inputs.push_back(drain);
    else throw Divergence("invalid scenario input");
  }
  return s;
}

void regression(const std::string& fixture) {
  Scenario s{3};
  s.faulty = true;
  auto original = simulate(s);
  require(original.failure == "success_at_or_after_deadline", "missed stale clock");
  auto reduced = minimize(s, original.failure);
  auto minimal = simulate(reduced);
  require(reduced.inputs.empty() && minimal.steps < original.steps &&
          minimal.failure == original.failure, "reduction failed");
  check_replay(s, original);
  check_replay(reduced, minimal);
  std::cout << original.steps << " -> " << minimal.steps << " steps\n" << minimal.trace;
  std::ifstream file(fixture);
  std::ostringstream saved;
  saved << file.rdbuf();
  const auto fixture_trace = saved.str();
  require(fixture_trace == minimal.trace, "regression fixture changed");
  require(simulate(read_scenario(fixture_trace), &fixture_trace).failure == original.failure,
          "fixture replay");
  reduced.faulty = false;
  auto fixed = simulate(reduced);
  require(fixed.failure.empty() && fixed.outcome == Result::expired, "regression");
  require(fixed.order == "RT", "corrected schedule missed the reply-first race");
  check_replay(reduced, fixed);
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 3 && std::string(argv[1]) == "--replay") {
      std::ifstream file(argv[2]);
      std::ostringstream input;
      input << file.rdbuf();
      const auto trace = input.str();
      std::cout << simulate(read_scenario(trace), &trace).trace;
      return 0;
    }
    require(argc == 2, "expected regression fixture path");
    scheduler_checks();
    boundaries();
    regression(argv[1]);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
