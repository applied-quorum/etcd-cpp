#include <etcd/experimental/guarded_put.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <tuple>

using namespace etcd;
using namespace etcd::experimental;

void require(bool condition) {
  if (!condition) std::abort();
}

GuardedPut row(std::string_view key, std::int64_t end, std::int64_t delta,
               std::int64_t last, std::string_view value) {
  return {{1, key, 100, GapValue{90, 90, 1, "0"}},
          {1, key, end, GapValue{90, last, 1 + delta, value}}, 90, "1"};
}

void boundaries() {
  GuardedPut pair[] = {row("a", 106, 1, 105, "1"), row("b", 106, 3, 106, "1")};
  auto result = analyze_guarded_put(pair, 2);
  require(result && result->verdict == PutVerdict::Excluded && result->conflict &&
          result->conflict->reason == Exclusion::DisjointRevisions &&
          result->conflict->first == 0 && result->conflict->second == 1);
  require(!analyze_guarded_put(nullptr, 1) && !analyze_guarded_put(pair, 0));
  pair[0].after.entry->value = "wrong";
  require(analyze_guarded_put(pair, 2)->conflict->reason == Exclusion::DifferentValue);
  auto invalid = [&](GuardedPut bad) {
    GuardedPut data[] = {pair[0], bad};
    require(!analyze_guarded_put(data, 2));
  };
  invalid(pair[0]);
  invalid(row("0", 106, 1, 105, "1"));
  invalid(row("b", 107, 3, 106, "1"));
  invalid(row("b", 106, 3, 102, "1"));
  invalid(row("b", 106, 0, 90, "1"));
  auto bad = pair[1];
  bad.before.history = bad.after.history = 2;
  invalid(bad);
  bad = pair[1];
  bad.expected_mod_revision = 89;
  invalid(bad);
  bad = pair[1];
  bad.after.entry.reset();
  invalid(bad);
  bad = pair[1];
  bad.after.entry = GapValue{104, 106, 2, "1"};
  invalid(bad);
  constexpr auto top = std::numeric_limits<std::int64_t>::max();
  auto single = row("k", top, 0, 90, "0");
  single.before.revision = top;
  require(analyze_guarded_put(&single, 1)->verdict == PutVerdict::GuardOpen);
  single = row("k", top, 1, top, std::string_view("v\0", 2));
  single.intended_value = std::string_view("v\0", 2);
  require(analyze_guarded_put(&single, 1)->possible_revisions->earliest == top);
}

// Independently replay every sequence of skip, Put(0), Put(1). For each
// observable endpoint, collect every feasible revision of the guarded batch.
// A skip on all keys represents a write to some unrelated key.
template <std::size_t N, unsigned H>
void exhaust(std::size_t expected) {
  using State = std::array<std::tuple<unsigned, unsigned, unsigned>, N>;
  std::map<State, unsigned> possible;
  unsigned histories = 1;
  for (unsigned i = 0; i < N * H; ++i) histories *= 3;
  for (unsigned code = 0; code < histories; ++code) {
    auto digits = code;
    State state{};
    unsigned mask = 0;
    for (unsigned t = 1; t <= H; ++t) {
      bool target = true;
      for (auto& [count, last, value] : state) {
        auto op = digits % 3;
        digits /= 3;
        if (count || op != 2) target = false;
        if (op) {
          ++count;
          last = t;
          value = op - 1;
        }
      }
      if (target) mask |= 1u << t;
    }
    possible[state] |= mask;
  }
  require(possible.size() == expected);
  for (const auto& [state, mask] : possible) {
    std::array<GuardedPut, N> data{};
    bool changed = false;
    for (std::size_t i = 0; i < N; ++i) {
      const auto [count, last, value] = state[i];
      changed |= count != 0;
      data[i] = row(std::string_view("abc").substr(i, 1), 100 + H, count,
                    count ? 100 + last : 90, value ? "1" : "0");
    }
    const auto result = analyze_guarded_put(data.data(), data.size());
    require(result.has_value());
    const auto verdict = mask ? PutVerdict::PossibleUnattributed :
        (changed ? PutVerdict::Excluded : PutVerdict::GuardOpen);
    require(result->verdict == verdict);
    require(result->conflict.has_value() == (verdict == PutVerdict::Excluded));
    require(result->possible_revisions.has_value() == (mask != 0));
    if (mask) {
      const auto window = *result->possible_revisions;
      require(window.earliest > 100 && window.latest <= 100 + H);
      unsigned actual = 0;
      for (auto t = window.earliest; t <= window.latest; ++t)
        actual |= 1u << (t - 100);
      require(actual == mask);
    }
  }
  std::cout << histories << " histories, " << expected << " endpoint classes\n";
}

// The live test supplies two binary-valued cuts as numeric text.
int cuts() {
  GuardedPut data[2]{};
  std::int64_t base, end;
  if (!(std::cin >> base >> end)) return 1;
  for (unsigned i = 0; i < 2; ++i) {
    auto key = std::string_view("ab").substr(i, 1);
    auto& item = data[i];
    for (auto* cut : {&item.before, &item.after}) {
      GapValue v{};
      int bit;
      if (!(std::cin >> v.create_revision >> v.mod_revision >> v.version >> bit)) return 1;
      v.value = bit ? "1" : "0";
      *cut = {1, key, cut == &item.before ? base : end, v};
    }
    item.expected_mod_revision = item.before.entry->mod_revision;
    item.intended_value = "1";
  }
  auto result = analyze_guarded_put(data, 2);
  if (!result) return 2;
  switch (result->verdict) {
    case PutVerdict::GuardOpen: std::cout << "open"; break;
    case PutVerdict::Excluded: std::cout << "excluded"; break;
    case PutVerdict::PossibleUnattributed: std::cout << "possible"; break;
  }
  return 0;
}

int main(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--cuts") return cuts();
  boundaries();
  exhaust<2, 6>(1849);
  exhaust<3, 4>(9261);
}
