#include <etcd/client.hpp>

#include "etcd_kv.grpc.pb.h"
#include "watch_state.hpp"
#include "channel.hpp"

#include <grpcpp/grpcpp.h>
#include <atomic>
#include <map>
#include <stdexcept>
#include <utility>

namespace etcd::detail {
namespace wire = etcdserverpb;
using Reply = wire::ClientWatchReply;
using Request = wire::ClientWatchRequest;
using Implicit = std::function<void(const WatchBatch&)>;
using Manual = std::function<void(WatchBatch, WatchTicket)>;

enum class Delivery { Idle, Queued, Running, Returned, Failed };
enum class Ticket { None, Held, Accepted, Abandoned };

// A single producer hands a complete batch to one consumer. Only the owner
// rearms the slot, after BOTH the callback and any issued ticket settle.
struct WatchSlot {
  WatchSlot(std::int64_t snapshot, Implicit i, Manual m)
      : cursor(snapshot), implicit(std::move(i)), manual(std::move(m)) {}
  std::atomic<Delivery> delivery{Delivery::Idle};
  std::atomic<Ticket> ticket{Ticket::None};
  std::atomic<WatchStop> stop{WatchStop::Active};
  std::atomic<bool> cancel{false};
  std::atomic<std::int64_t> cursor;
  Implicit implicit;
  Manual manual;
  WatchBatch batch{};
  std::int64_t issued = 0;
};

// A fresh reactor per generation isolates late reactions without a global
// registry. Each direction has one buffer and one external hold.
class Attempt final : public grpc::ClientBidiReactor<Request, Reply> {
 public:
  explicit Attempt(const std::shared_ptr<grpc::Channel>& channel)
      : stub_(wire::Watch::NewStub(channel)) {
    reserve_retirement();
    stub_->async()->Watch(&context_, this);
    AddMultipleHolds(2);
    StartRead(&input);
    StartCall();
  }
  void next() {
    readable.store(false);
    input.Clear();
    StartRead(&input);
  }
  void send() {
    writable.store(false);
    StartWrite(&output);
  }
  void retire() noexcept {
    context_.TryCancel();
    RemoveHold();
    RemoveHold();  // OnDone owns destruction from here.
  }
  void OnReadDone(bool ok) override {
    if (ok) readable.store(true);
    else lost.store(true);
  }
  void OnWriteDone(bool ok) override {
    if (ok) writable.store(true);
    else lost.store(true);
  }
  void OnDone(const grpc::Status&) override {
    post_retirement({this, [](void* ptr) noexcept { delete static_cast<Attempt*>(ptr); }});
  }

  std::atomic<bool> readable{false}, writable{true}, lost{false};
  Reply input;
  Request output;

 private:
  grpc::ClientContext context_;
  std::unique_ptr<wire::Watch::Stub> stub_;
};

struct Route {
  WatchState state;
  std::shared_ptr<WatchSlot> slot;
  std::string key, end;
  WatchLimits limits;
  bool cancel_wire = false;

  void close(WatchStop why, bool remote = false) noexcept {
    if (state.route == WatchState::Route::Closed) return;
    auto effect = state.stop(why);
    cancel_wire = !remote && effect.action == WatchState::Action::Cancel;
    slot->stop.store(why);
  }

  bool settle() noexcept {
    if (slot->cancel.load()) {
      close(WatchStop::Cancelled);
      return true;
    }
    if (!state.pending) return false;
    auto phase = slot->delivery.load();
    if (phase == Delivery::Failed) {
      close(WatchStop::CallbackFailed);
      return true;
    }
    if (phase != Delivery::Returned) return false;
    if (slot->manual) {
      auto ticket = slot->ticket.load();
      if (ticket == Ticket::Held) return false;
      if (ticket == Ticket::Abandoned) {
        close(WatchStop::DeliveryAbandoned);
        return true;
      }
    }
    state.settled(slot->cursor.load());
    slot->delivery.store(Delivery::Idle);
    return true;
  }

  void receive(Reply& r) {
    settle();
    if (state.route == WatchState::Route::Closed) return;
    if (r.compact_revision()) return close(WatchStop::ResyncRequired, true);
    if (r.canceled()) return close(WatchStop::Rejected, true);
    if (r.fragment()) return close(WatchStop::InvalidResponse);
    if (r.created()) {
      state.created();
      if (!r.events_size()) return;  // A create header is never progress.
    }
    if (state.route != WatchState::Route::Open)
      return close(WatchStop::InvalidResponse);
    if (!r.events_size()) {
      state.progress(r.header().revision());
      if (!state.pending) slot->cursor.store(state.safe);
      return;
    }
    if (state.pending) return close(WatchStop::SlowConsumer);
    if (static_cast<std::size_t>(r.events_size()) > limits.events ||
        r.ByteSizeLong() > limits.bytes) return close(WatchStop::TooLarge);
    auto previous = state.safe;
    for (const auto& event : r.events()) {
      const auto& kv = event.kv();
      if (kv.mod_revision() <= state.safe || kv.mod_revision() < previous ||
          kv.key().compare(0, key.size(), key) != 0 ||
          (event.type() != wire::ClientEvent::PUT && event.type() != wire::ClientEvent::DELETE))
        return close(WatchStop::InvalidResponse);
      previous = kv.mod_revision();
    }
    auto& batch = slot->batch;
    batch.events.clear();
    batch.events.reserve(r.events_size());
    for (auto& event : *r.mutable_events()) {
      auto& kv = *event.mutable_kv();
      batch.events.push_back({
          event.type() == wire::ClientEvent::PUT ? WatchEvent::Kind::Put : WatchEvent::Kind::Delete,
          {std::move(*kv.mutable_key()), std::move(*kv.mutable_value()),
           kv.create_revision(), kv.mod_revision(), kv.version(), kv.lease()}});
    }
    auto effect = state.frame(batch.events.front().kv.mod_revision, previous);
    slot->issued = batch.revision = effect.revision;
    slot->delivery.store(Delivery::Queued);
  }
};

struct WatchOwner {
  explicit WatchOwner(std::shared_ptr<grpc::Channel> c)
      : channel(std::move(c)), attempt(new Attempt(channel)) {}
  ~WatchOwner() {
    for (auto& [id, route] : routes) route.close(WatchStop::Cancelled);
    if (attempt) attempt->retire();
  }

  std::shared_ptr<WatchSlot> add(std::string_view key, std::int64_t revision,
      Implicit implicit, Manual manual, WatchLimits limits) {
    if (key.empty() || revision <= 0 || revision == INT64_MAX ||
        (!implicit && !manual) || !limits.events || !limits.bytes)
      throw std::invalid_argument("invalid watch prefix, snapshot, handler or limits");
    if (routes.size() >= 256 || next_id == INT64_MAX)
      throw std::system_error(errc::resource_exhausted);
    auto slot = std::make_shared<WatchSlot>(revision, std::move(implicit), std::move(manual));
    auto end = prefix_end(key);
    routes.emplace(next_id++, Route{WatchState(revision), slot, std::string(key),
                                   std::move(end), limits});
    return slot;
  }

  WatchPoll poll() {
    bool progress = false;
    if (attempt && attempt->lost.load()) {
      std::exchange(attempt, nullptr)->retire();
      for (auto& [id, route] : routes) {
        route.state.lost();
        route.cancel_wire = false;
      }
    }
    if (attempt && !attempt->lost.load() && attempt->readable.load()) {
      auto& r = attempt->input;
      auto it = routes.find(r.watch_id());
      if (it != routes.end()) it->second.receive(r);
      if (!attempt->lost.load()) attempt->next();
      progress = true;
    }
    // Snapshot readiness once. A write completing mid-scan must not let
    // a later create overtake an earlier registration.
    bool available = attempt && attempt->writable.load();
    for (auto it = routes.begin(); it != routes.end();) {
      auto& [id, route] = *it;
      if (route.state.route != WatchState::Route::Closed && route.settle()) progress = true;
      if (available && !attempt->lost.load()) {
        auto& out = attempt->output;
        if (route.cancel_wire) {
          out.mutable_cancel()->set_watch_id(id);
          available = false;
          attempt->send();
          route.cancel_wire = false;
          progress = true;
        } else if (auto start = route.state.start();
                   start.action == WatchState::Action::Create) {
          auto& create = *out.mutable_create();
          create.set_watch_id(id);
          create.set_key(route.key);
          create.set_range_end(route.end);
          create.set_start_revision(start.revision);
          create.set_progress_notify(true);
          available = false;
          attempt->send();
          progress = true;
        } else if (route.state.route == WatchState::Route::Closed) {
          route.slot->stop.store(route.state.terminal);
        }
      }
      if (route.state.route == WatchState::Route::Closed && !route.cancel_wire)
        it = routes.erase(it);
      else ++it;
    }
    if (!attempt) return WatchPoll::Disconnected;
    return progress ? WatchPoll::Progress : WatchPoll::Idle;
  }

  std::shared_ptr<grpc::Channel> channel;
  Attempt* attempt;
  std::map<std::int64_t, Route> routes;
  std::int64_t next_id = 1;
};
}  // namespace etcd::detail

namespace etcd {
using detail::Delivery;
using detail::Ticket;

WatchTicket::WatchTicket(std::shared_ptr<detail::WatchSlot> slot) noexcept
    : slot_(std::move(slot)) {}
WatchTicket::WatchTicket(WatchTicket&&) noexcept = default;
WatchTicket& WatchTicket::operator=(WatchTicket&& other) noexcept {
  if (this != &other) {
    if (slot_) slot_->ticket.store(Ticket::Abandoned);
    slot_ = std::move(other.slot_);
  }
  return *this;
}
WatchTicket::~WatchTicket() {
  if (slot_) slot_->ticket.store(Ticket::Abandoned);
}
bool WatchTicket::ack() noexcept {
  if (!slot_) return false;
  auto slot = std::move(slot_);
  slot->cursor.store(slot->issued);
  slot->ticket.store(Ticket::Accepted);
  return true;
}

Subscription::Subscription(std::shared_ptr<detail::WatchSlot> slot) noexcept
    : slot_(std::move(slot)) {}
Subscription::Subscription(Subscription&&) noexcept = default;
Subscription& Subscription::operator=(Subscription&& other) noexcept {
  if (this != &other) {
    cancel();
    slot_ = std::move(other.slot_);
  }
  return *this;
}
Subscription::~Subscription() { cancel(); }
void Subscription::cancel() const noexcept {
  if (slot_) slot_->cancel.store(true);
}
WatchStop Subscription::status() const noexcept {
  return slot_ ? slot_->stop.load() : WatchStop::Cancelled;
}
bool Subscription::drained() const noexcept {
  if (status() == WatchStop::Active) return false;
  if (!slot_) return true;
  auto phase = slot_->delivery.load();
  return phase != Delivery::Queued && phase != Delivery::Running &&
         slot_->ticket.load() != Ticket::Held;
}
std::int64_t Subscription::safe_revision() const noexcept {
  return slot_ ? slot_->cursor.load() : 0;
}
bool Subscription::dispatch() const {
  if (!slot_ || slot_->delivery.load() != Delivery::Queued) return false;
  auto slot = slot_;
  auto queued = Delivery::Queued;
  if (!slot->delivery.compare_exchange_strong(queued, Delivery::Running))
    return false;
  try {
    if (slot->manual) {
      slot->ticket.store(Ticket::Held);
      slot->manual(std::move(slot->batch), WatchTicket(slot));
    } else {
      slot->implicit(slot->batch);
      slot->cursor.store(slot->issued);
    }
    slot->delivery.store(Delivery::Returned);
  } catch (...) {
    slot->delivery.store(Delivery::Failed);
  }
  return true;
}

WatchStream::WatchStream(std::unique_ptr<detail::WatchOwner> o) noexcept
    : owner_(std::move(o)) {}
WatchStream::WatchStream(WatchStream&&) noexcept = default;
WatchStream& WatchStream::operator=(WatchStream&&) noexcept = default;
WatchStream::~WatchStream() = default;
WatchStream detail::WatchFactory::make(std::shared_ptr<grpc::Channel> channel) {
  return WatchStream(std::make_unique<detail::WatchOwner>(std::move(channel)));
}
Subscription WatchStream::prefix(std::string_view key, std::int64_t rev,
                                  detail::Implicit fn, WatchLimits limits) {
  return Subscription(owner_->add(key, rev, std::move(fn), {}, limits));
}
Subscription WatchStream::manual_prefix(std::string_view key, std::int64_t rev,
                                         detail::Manual fn, WatchLimits limits) {
  return Subscription(owner_->add(key, rev, {}, std::move(fn), limits));
}
WatchPoll WatchStream::poll() { return owner_->poll(); }
void WatchStream::reconnect() {
  if (!owner_->attempt) owner_->attempt = new detail::Attempt(owner_->channel);
}
}  // namespace etcd
