#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace etcd {

// Views need only remain valid during analyze_watch_gap().
struct GapValue {
  std::int64_t create_revision;
  std::int64_t mod_revision;
  std::int64_t version;
  std::string_view value;
};

struct KeyCheckpoint {
  // Caller-assigned nonzero history epoch. Change it after a restore.
  std::uint64_t history;
  std::string_view key;
  std::int64_t revision;  // Fully applied cut, including unrelated writes.
  std::optional<GapValue> entry;  // nullopt means confirmed absence.
};

struct MutationCounts {
  std::int64_t minimum;
  std::int64_t maximum;
  // An absent-to-absent interval allows zero or at least two events.
  std::optional<std::int64_t> excluded;

  [[nodiscard]] bool contains(std::int64_t n) const noexcept {
    return minimum <= n && n <= maximum && n != excluded;
  }
  [[nodiscard]] bool exact() const noexcept { return minimum == maximum; }
};

struct WatchGap {
  MutationCounts mutations;
  bool continuously_present;
  // Unique sequence of (revision, put/delete, new bytes) for this key.
  // No assertion about raw responses, previous values, leases or other keys.
  bool unique_events;
};

// Analyze (before.revision, after.revision] within one uninterrupted history.
// Requires complete snapshots of one key. Never infer absence from a partial
// range. No result means incompatible checkpoints, not an empty gap.
[[nodiscard]] inline std::optional<WatchGap> analyze_watch_gap(
    const KeyCheckpoint& before, const KeyCheckpoint& after) noexcept {
  const auto valid = [](const KeyCheckpoint& cut) {
    if (cut.revision < 1) return false;
    if (!cut.entry) return true;
    const auto& v = *cut.entry;
    return v.create_revision > 1 && v.create_revision <= v.mod_revision &&
           v.mod_revision <= cut.revision && v.version >= 1 &&
           v.version - 1 <= v.mod_revision - v.create_revision &&
           (v.version == 1) == (v.mod_revision == v.create_revision);
  };
  if (!before.history || before.history != after.history ||
      before.key.empty() || before.key != after.key ||
      !valid(before) || !valid(after) || after.revision < before.revision)
    return std::nullopt;

  const auto& a = before.entry;
  const auto& b = after.entry;
  if (a && b && a->create_revision == b->create_revision) {
    const auto puts = b->version - a->version;
    if (puts < 0) return std::nullopt;
    if (puts == 0) {
      if (a->mod_revision != b->mod_revision || a->value != b->value)
        return std::nullopt;
    } else if (puts > b->mod_revision - before.revision) {
      return std::nullopt;
    }
    return WatchGap{{puts, puts, {}}, true, puts <= 1};
  }

  // The final generation accounts for exactly its version in puts. The
  // preceding interval must end absent, even when no generation survives.
  if (b && b->create_revision <= before.revision) return std::nullopt;
  const auto slots = (b ? b->create_revision - 1 : after.revision) - before.revision;
  const auto puts = b ? b->version : 0;
  MutationCounts counts{puts, puts, {}};
  if (a) {
    if (!slots) return std::nullopt;  // No room for the required deletion.
    ++counts.minimum;
    counts.maximum += slots;
  } else if (slots >= 2) {
    counts.maximum += slots;
    counts.excluded = puts + 1;
  }
  return WatchGap{counts, false, counts.exact() && puts <= 1};
}

}  // namespace etcd
