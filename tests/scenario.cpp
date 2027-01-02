// V04. Test-only scenario definitions, simulation adapter and strict replay.
#include "trace.hpp"
#include "../src/lease_state.hpp"
#include "../src/unary_decision.hpp"
#include "../verification/dst/store.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {
using namespace std::chrono_literals;
using namespace verification;
using Lease = etcd::detail::LeaseState;
using Call = etcd::detail::UnaryDecision;

enum class Action { grant, renew, deliver, dispatch, cancel, finish };
struct Step { dst::Tick due; Action action; };
struct Scenario {
  std::string_view name, capability;
  std::vector<Step> steps;
  bool duplicate = false;
};

const Scenario cases[] = {
    {"paused-owner", "lease", {{0ms, Action::grant}, {3ms, Action::renew},
                              {12ms, Action::deliver}}},
    {"cancel-race", "unary", {{0ms, Action::dispatch}, {5ms, Action::cancel},
                             {5ms, Action::finish}}},
    // Negative control: only duplicate a completion if cancellation wins.
    {"double-delivery", "unary", {{0ms, Action::dispatch}, {5ms, Action::cancel},
                                 {5ms, Action::finish}}, true},
    {"live-pause", "process-pause", {}}
};

const Scenario& lookup(const std::string& name) {
  for (const auto& scenario : cases)
    if (scenario.name == name) return scenario;
  throw std::invalid_argument("unknown scenario");
}

struct Simulation {
  dst::Store store;
  Lease owner;
  Lease::Refresh request{};
  Call call{Call::Time{} + 10ms};
  Source source{1, 1, {}, std::nullopt};
  Id grant = 0, epoch = 0, send = 0, start = 0;
  Tick proposed = 0;

  bool supports(std::string_view feature) const {
    return feature == "lease" || feature == "unary";
  }

  Id observe(dst::Tick now, Observation value) {
    const Id seq = source.events.size() + 1;
    source.events.push_back({seq, 1, now.count(), value});
    return seq;
  }

  std::string_view apply(Action action, dst::Tick now, bool duplicate) {
    const auto at = [](dst::Tick t) {
      return Lease::Time{} + std::chrono::duration_cast<Lease::Time::duration>(t);
    };
    switch (action) {
      case Action::grant: {
        const auto expiry = store.grant(7, 10ms, now);
        epoch = owner.acquire(at(now), at(expiry.due)).value();
        grant = observe(now, Grant{epoch, expiry.due.count()});
        return "granted";
      }
      case Action::renew:
        request = owner.begin(epoch, at(now)).value();
        send = observe(now, Send{grant, request.sequence});
        proposed = store.renew(7, now).due.count();
        return "renewed-on-member";
      case Action::deliver: {
        const auto reply = observe(now, Reply{send, proposed});
        const bool accepted = owner.renewed(request, at(now), at(dst::Tick{proposed}));
        observe(now, Decision{reply, accepted, owner.status(at(now)) == Lease::Status::healthy});
        return accepted ? "accepted" : "rejected";
      }
      case Action::dispatch:
        if (!call.step(Call::Input::dispatch, at(now)).send)
          throw std::runtime_error("dispatch failed");
        start = observe(now, Start{});
        return "started";
      case Action::cancel:
      case Action::finish: {
        const bool cancel = action == Action::cancel;
        if (cancel) observe(now, Cancel{start});
        const auto effect = call.step(cancel ? Call::Input::cancel : Call::Input::finish, at(now));
        if (effect.notify) observe(now, Terminal{start});
        if (duplicate && !cancel && call.result() == Call::Result::cancelled)
          observe(now, Terminal{start});
        return call.result() == Call::Result::cancelled ? "cancelled" : "completed";
      }
    }
    throw std::logic_error("unknown action");
  }
};

using Queue = dst::Scheduler<Action>;
constexpr const char* names[] = {"grant", "renew", "deliver", "dispatch", "cancel", "finish"};

// Every line is canonical. Validate replay inputs before executing the choice,
// then check observed effects and the final V03 rule with its event references.
struct Manifest {
  std::ostream& out;
  std::istream* replay;
  void line(const std::string& value) {
    std::string expected;
    if (replay && (!std::getline(*replay, expected) || replay->eof() || expected != value))
      throw dst::Divergence("manifest mismatch at " + value);
    out << value << '\n';
  }
};

int run(const Scenario& scenario, Id seed, Manifest log) {
  Simulation sim;
  if (!sim.supports(scenario.capability)) {
    std::cerr << "UNSUPPORTED " << scenario.capability << '\n';
    return 3;
  }
  log.line("build " SCENARIO_BUILD " trace=1 adapter=simulation unit=ns ttl_ms=10 deadline_ms=10");
  log.line("requires " + std::string(scenario.capability) +
           (scenario.duplicate ? " fault=duplicate" : " fault=none"));
  Queue queue(seed);
  for (const auto& step : scenario.steps) queue.post(step.due, step.action);
  queue.run([&](dst::Tick now, const auto& ready, Id draw) {
    std::ostringstream choices;
    choices << "ready " << now.count() << " draw=" << draw;
    for (const auto& e : ready)
      choices << ' ' << e.id << ':' << names[static_cast<unsigned>(e.payload)];
    log.line(choices.str());
    Id selected = ready[draw % ready.size()].id;
    if (log.replay) {
      std::string line;
      if (!std::getline(*log.replay, line)) throw dst::Divergence("missing choice");
      std::istringstream input(line);
      std::string key;
      if (!(input >> key >> selected) || line != "choose " + std::to_string(selected))
        throw dst::Divergence("invalid choice");
    }
    log.out << "choose " << selected << '\n';
    return selected;  // Scheduler rejects an ineligible ID.
  }, [&](const Queue::Event& event) {
    const auto outcome = sim.apply(event.payload, queue.now(), scenario.duplicate);
    log.line("observed " + std::string(outcome));
  });
  sim.source.end = End{sim.source.events.size()};
  const auto result = check({1, 1, {1}, {sim.source}});
  std::ostringstream summary;
  summary << (result.verdict == Verdict::pass ? "PASS" :
              result.verdict == Verdict::fail ? "FAIL" : "INVALID")
          << ' ' << result.rule << ' ' << result.source << ' ' << result.event
          << ' ' << result.related;
  log.line(summary.str());
  if (log.replay && log.replay->peek() != std::char_traits<char>::eof())
    throw dst::Divergence("trailing manifest data");
  std::cerr << summary.str() << '\n';
  return result.verdict == Verdict::pass ? 0 : result.verdict == Verdict::fail ? 1 : 2;
}
}  // namespace

int main(int argc, char** argv) try {
  std::ifstream input;
  std::ofstream output;
  std::string header;
  const bool replay = argc == 3 && std::string_view(argv[1]) == "--replay";
  if (replay) {
    input.open(argv[2]);
    if (!std::getline(input, header)) throw dst::Divergence("missing manifest header");
  } else if (argc == 5 && std::string_view(argv[1]) == "--record") {
    header = std::string("scenario-v1 ") + argv[2] + " " + argv[3];
  } else {
    throw std::invalid_argument("--record NAME SEED FILE or --replay FILE");
  }
  std::istringstream fields(header);
  std::string version, name;
  Id seed;
  if (!(fields >> version >> name >> seed) ||
      header != "scenario-v1 " + name + " " + std::to_string(seed))
    throw dst::Divergence("invalid manifest header");
  const auto& scenario = lookup(name);
  if (!replay) {
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(argv[4]);
  }
  std::ostream& out = replay ? std::cout : output;
  out << header << '\n';
  const int status = run(scenario, seed, {out, replay ? &input : nullptr});
  if (!replay) output.close();
  return status;
} catch (const std::exception& ex) {
  std::cerr << "INVALID " << ex.what() << '\n';
  return 2;
}
