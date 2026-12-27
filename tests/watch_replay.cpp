// SPDX-License-Identifier: Apache-2.0
// Executable model of the snapshot/watch boundary. No network or SDK required.
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using Revision = std::int64_t;
using Keys = std::set<std::string>;
struct Change {
    Revision revision;
    std::string key;
    bool erase;
};

enum class Result { applied, resnapshot };

Result replay(Keys& keys, const std::vector<Change>& history,
              Revision first, Revision compacted) {
    if (first <= compacted) return Result::resnapshot;
    for (const auto& change : history) {
        if (change.revision < first) continue;
        if (change.erase) keys.erase(change.key);
        else keys.insert(change.key);
    }
    return Result::applied;
}

int main() {
    const Revision snapshot_revision = 41;
    const Keys snapshot{"victim"};
    const std::vector<Change> history{
        {42, "victim", true}, {42, "replacement", false}, {43, "marker", false}};
    const Keys expected{"replacement", "marker"};

    auto from_now = snapshot;
    replay(from_now, history, 43, 0);
    if (from_now != Keys{"victim", "marker"}) return 1;

    auto resumed = snapshot;
    if (replay(resumed, history, snapshot_revision + 1, 0) != Result::applied ||
        resumed != expected) return 2;

    auto stale = snapshot;
    if (replay(stale, history, snapshot_revision + 1, 43) != Result::resnapshot ||
        stale != snapshot) return 3;

    std::cout << "Verified stale control, whole-revision replay and resnapshot signal.\n";
}
