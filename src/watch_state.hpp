#pragma once

#include <etcd/watch.hpp>
#include <limits>

namespace etcd::detail {

// Only the serialized owner mutates this state. Each transport attempt has
// distinct buffers. The owner never polls a retired generation.
struct WatchState {
  enum class Route { Waiting, Creating, Open, Closed };
  enum class Action { None, Create, Cancel, Deliver };
  struct Effect {
    Action action = Action::None;
    std::int64_t revision = 0;
  };

  explicit WatchState(std::int64_t snapshot) : safe(snapshot) {}

  Effect start() noexcept {
    if (route != Route::Waiting || pending) return {};
    if (safe == std::numeric_limits<std::int64_t>::max())
      return stop(WatchStop::ResyncRequired);
    route = Route::Creating;
    return {Action::Create, safe + 1};
  }
  void lost() noexcept {
    if (route != Route::Closed) route = Route::Waiting;
  }
  void created() noexcept {
    if (route == Route::Creating) route = Route::Open;
  }
  Effect stop(WatchStop reason) noexcept {
    if (route == Route::Closed) return {};
    auto previous = route;
    route = Route::Closed;
    terminal = reason;
    return {previous == Route::Waiting ? Action::None : Action::Cancel};
  }
  Effect frame(std::int64_t first, std::int64_t last) noexcept {
    if (route != Route::Open) return {};
    if (pending) return stop(WatchStop::SlowConsumer);
    if (first <= safe || last < first) return stop(WatchStop::InvalidResponse);
    pending = last;
    return {Action::Deliver, last};
  }
  void progress(std::int64_t through) noexcept {
    if (route == Route::Open && !pending && through > safe) safe = through;
  }
  void settled(std::int64_t revision) noexcept {
    if (pending && revision == pending) {
      safe = pending;
      pending = 0;
    }
  }

  std::int64_t safe;
  std::int64_t pending = 0;
  Route route = Route::Waiting;
  WatchStop terminal = WatchStop::Active;
};
}  // namespace etcd::detail
