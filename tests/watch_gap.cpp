#include <etcd/watch_gap.hpp>

#include <bitset>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>

namespace {
using etcd::analyze_watch_gap;
using etcd::GapValue;
using etcd::KeyCheckpoint;

void check(bool ok) {
  if (!ok) throw std::runtime_error("watch gap invariant failed");
}

struct Observations {
  std::bitset<9> counts;
  unsigned histories = 0;
  bool continuous = true;
};

using State = std::tuple<std::int64_t, std::int64_t, std::int64_t, std::string_view>;
using Classes = std::map<State, Observations>;

// Each path is a distinct projected history. One symbol represents all
// mutations elsewhere. Missing-key delete attempts are not key events.
void explore(Classes& groups, std::optional<GapValue> current, int now, int end,
             int changes, bool continuous) {
  if (now == end) {
    State state{};
    if (current)
      state = {current->create_revision, current->mod_revision, current->version, current->value};
    auto& out = groups[state];
    out.counts.set(changes);
    ++out.histories;
    out.continuous &= continuous;
    return;
  }
  const int rev = now + 1;
  explore(groups, current, rev, end, changes, continuous);
  if (current) explore(groups, {}, rev, end, changes + 1, false);
  for (auto value : {"A", "B"}) {
    GapValue put{current ? current->create_revision : rev, rev,
                 current ? current->version + 1 : 1, value};
    explore(groups, put, rev, end, changes + 1, continuous);
  }
}

void exhaustive() {
  unsigned histories = 0, classes = 0, exact = 0, unique = 0;
  for (int n = 1; n <= 8; ++n) {
    for (bool live : {false, true}) {
      KeyCheckpoint start{1, "key", 5, {}};
      if (live) start.entry = GapValue{2, 4, 2, "A"};
      Classes groups;
      explore(groups, start.entry, 5, 5 + n, 0, live);
      for (const auto& [state, facts] : groups) {
        const auto& [create, mod, version, bytes] = state;
        KeyCheckpoint finish{1, "key", 5 + n, {}};
        if (create) finish.entry = GapValue{create, mod, version, bytes};
        const auto gap = analyze_watch_gap(start, finish);
        check(gap.has_value());
        for (int i = 0; i <= 8; ++i)
          check(gap->mutations.contains(i) == facts.counts.test(i));
        check(gap->mutations.exact() == (facts.counts.count() == 1));
        check(gap->unique_events == (facts.histories == 1));
        check(gap->continuously_present == facts.continuous);
        histories += facts.histories;
        ++classes;
        exact += gap->mutations.exact();
        unique += gap->unique_events;
      }
    }
  }
  check(histories == 95928 && classes == 1064 && exact == 686 && unique == 126);
  std::cout << histories << " histories, " << classes << " endpoint classes\n";
}

void boundaries() {
  const KeyCheckpoint a{1, "k", 10, GapValue{3, 7, 3, "x"}};
  check(analyze_watch_gap(a, a)->mutations.contains(0));
  for (auto bad : {KeyCheckpoint{0, "k", 10, {}}, KeyCheckpoint{2, "k", 11, {}},
                   KeyCheckpoint{1, "other", 11, {}}, KeyCheckpoint{1, "k", 9, {}},
                   KeyCheckpoint{1, "k", 10, {}}})
    check(!analyze_watch_gap(a, bad));
  for (auto bad : {GapValue{3, 7, 3, "y"}, GapValue{3, 8, 3, "x"}, GapValue{3, 7, 2, "x"},
                   GapValue{3, 11, 5, "x"}, GapValue{4, 4, 1, ""}, GapValue{11, 11, 1, ""},
                   GapValue{11, 12, 1, ""}, GapValue{0, 0, 0, ""}, GapValue{11, 11, 2, ""}})
    check(!analyze_watch_gap(a, {1, "k", 11, bad}));
  const auto max = std::numeric_limits<std::int64_t>::max();
  const auto huge = analyze_watch_gap({1, "k", 1, {}}, {1, "k", max, GapValue{max, max, 1, ""}});
  check(huge && huge->mutations.maximum == max - 1 && !huge->mutations.contains(2));
  const auto recreated = analyze_watch_gap(a, {1, "k", 12, GapValue{12, 12, 1, "x"}});
  check(recreated && recreated->unique_events && !recreated->continuously_present &&
        recreated->mutations.exact() && recreated->mutations.contains(2));
}
}  // namespace

int main() {
  exhaustive();
  boundaries();
}
