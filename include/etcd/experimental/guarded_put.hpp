#pragma once

#include <etcd/watch_gap.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace etcd::experimental {

// Each row specifies one exact mod_revision guard and its corresponding
// unconditional Put. No borrowed data survives the analysis.
struct GuardedPut {
  KeyCheckpoint before;
  KeyCheckpoint after;
  std::int64_t expected_mod_revision;
  std::string_view intended_value;
};

enum class PutVerdict { GuardOpen, Excluded, PossibleUnattributed };
enum class Exclusion { UnchangedKey, DifferentValue, DisjointRevisions };

struct PutConflict {
  Exclusion reason;
  std::size_t first;
  std::optional<std::size_t> second;
};

struct RevisionWindow {
  std::int64_t earliest;
  std::int64_t latest;
};

struct PutAnalysis {
  PutVerdict verdict;
  std::optional<RevisionWindow> possible_revisions;
  std::optional<PutConflict> conflict;
};

// Requires the entire guarded write set in strict bytewise key order,
// an empty or read-only else branch, and two complete consistent cuts.
// See docs/guarded-put.md for assumptions. nullopt means unsupported or
// inconsistent evidence. No verdict identifies a writer or permits retry.
[[nodiscard]] inline std::optional<PutAnalysis> analyze_guarded_put(
    const GuardedPut* rows, std::size_t count) noexcept {
  if (!rows || !count) return std::nullopt;
  const auto& base = rows[0].before;
  const auto end = rows[0].after.revision;
  auto lo = base.revision;  // Exclusive lower bound avoids overflow at INT64_MAX.
  auto hi = end;
  std::size_t lower_key = 0, upper_key = 0;
  std::optional<std::size_t> unchanged, different;
  bool changed = false;

  // Validate every row even after finding a contradiction. A later malformed
  // row invalidates the input as a whole.
  for (std::size_t i = 0; i < count; ++i) {
    const auto& row = rows[i];
    const auto& a = row.before;
    const auto& b = row.after;
    if (a.history != base.history || a.revision != base.revision ||
        b.revision != end || (i && !(rows[i - 1].before.key < a.key)) ||
        !a.entry || !b.entry || row.expected_mod_revision != a.entry->mod_revision)
      return std::nullopt;
    const auto gap = analyze_watch_gap(a, b);
    if (!gap || !gap->continuously_present) return std::nullopt;
    const auto delta = gap->mutations.minimum;
    if (delta == 0) {
      unchanged = i;
      continue;
    }
    changed = true;
    const auto last = b.entry->mod_revision;
    if (delta == 1) {
      if (b.entry->value != row.intended_value) different = i;
      if (last - 1 > lo) {
        lo = last - 1;
        lower_key = i;
      }
    }
    // Leave a distinct later revision for every subsequent overwrite.
    const auto latest = last - (delta - 1);
    if (latest < hi) {
      hi = latest;
      upper_key = i;
    }
  }

  if (!changed) return PutAnalysis{PutVerdict::GuardOpen, {}, {}};
  if (different)
    return PutAnalysis{PutVerdict::Excluded, {},
                       PutConflict{Exclusion::DifferentValue, *different, {}}};
  if (unchanged)
    return PutAnalysis{PutVerdict::Excluded, {},
                       PutConflict{Exclusion::UnchangedKey, *unchanged, {}}};
  if (lo >= hi)
    return PutAnalysis{PutVerdict::Excluded, {},
                       PutConflict{Exclusion::DisjointRevisions, lower_key, upper_key}};
  return PutAnalysis{PutVerdict::PossibleUnattributed, RevisionWindow{lo + 1, hi}, {}};
}

}  // namespace etcd::experimental
