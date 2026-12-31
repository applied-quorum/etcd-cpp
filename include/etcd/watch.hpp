#pragma once

#include <etcd/kv.hpp>

#include <cstddef>
#include <functional>

namespace etcd {
namespace detail {
struct WatchSlot;
struct WatchFactory;
struct WatchOwner;
}

enum class WatchStop {
  Active, Cancelled, ResyncRequired, SlowConsumer, TooLarge,
  CallbackFailed, DeliveryAbandoned, Rejected, InvalidResponse
};

struct WatchEvent {
  enum class Kind { Put, Delete };
  Kind kind;
  KeyValue kv;
};

// One complete, ordered response, possibly spanning multiple revisions.
struct WatchBatch {
  std::int64_t revision;
  std::vector<WatchEvent> events;
};

struct WatchLimits {
  std::size_t events = 1024;
  std::size_t bytes = 1024 * 1024;  // encoded response bytes
};

class WatchTicket final {
 public:
  WatchTicket(WatchTicket&&) noexcept;
  WatchTicket& operator=(WatchTicket&&) noexcept;
  ~WatchTicket();
  // Transfer ownership to one worker. Repeated calls are inert.
  bool ack() noexcept;

 private:
  friend class Subscription;
  explicit WatchTicket(std::shared_ptr<detail::WatchSlot>) noexcept;
  std::shared_ptr<detail::WatchSlot> slot_;
};

// One consumer calls dispatch(). It may run separately from the stream owner.
// Cancellation requests and observation are safe from other threads.
// Externally synchronize moves and destruction of each handle.
class [[nodiscard]] Subscription final {
 public:
  Subscription(Subscription&&) noexcept;
  Subscription& operator=(Subscription&&) noexcept;
  ~Subscription();
  bool dispatch() const;
  void cancel() const noexcept;
  [[nodiscard]] WatchStop status() const noexcept;
  [[nodiscard]] bool drained() const noexcept;
  [[nodiscard]] std::int64_t safe_revision() const noexcept;

 private:
  friend class WatchStream;
  explicit Subscription(std::shared_ptr<detail::WatchSlot>) noexcept;
  std::shared_ptr<detail::WatchSlot> slot_;
};

enum class WatchPoll { Idle, Progress, Disconnected };

// Application-driven, single-owner stream. Serialize all methods and destruction.
// A stream retains its own channel reference independently of the Client handle.
class [[nodiscard]] WatchStream final {
 public:
  WatchStream(WatchStream&&) noexcept;
  WatchStream& operator=(WatchStream&&) noexcept;
  ~WatchStream();

  Subscription prefix(std::string_view key, std::int64_t snapshot_revision,
      std::function<void(const WatchBatch&)> callback, WatchLimits = {});
  Subscription manual_prefix(std::string_view key, std::int64_t snapshot_revision,
      std::function<void(WatchBatch, WatchTicket)> callback, WatchLimits = {});
  // Nonblocking. Schedule another turn after Idle. Reconnect explicitly with backoff.
  WatchPoll poll();
  void reconnect();

 private:
  friend struct detail::WatchFactory;
  explicit WatchStream(std::unique_ptr<detail::WatchOwner>) noexcept;
  std::unique_ptr<detail::WatchOwner> owner_;
};
}  // namespace etcd
