#include "operation.hpp"
#include "channel.hpp"

#include <array>
#include <stdexcept>
#include <thread>

namespace etcd::detail {
using Clock = std::chrono::steady_clock;
using Input = KvDecision::Input;

namespace {
thread_local bool on_worker = false;

std::optional<errc> classify(const grpc::Status& status) {
  switch (status.error_code()) {
    case grpc::StatusCode::OK: return {};
    case grpc::StatusCode::DEADLINE_EXCEEDED: return errc::deadline_exceeded;
    case grpc::StatusCode::CANCELLED: return errc::cancelled;
    case grpc::StatusCode::INVALID_ARGUMENT: return errc::invalid_argument;
    case grpc::StatusCode::PERMISSION_DENIED: return errc::permission_denied;
    case grpc::StatusCode::UNAUTHENTICATED: return errc::unauthenticated;
    case grpc::StatusCode::OUT_OF_RANGE: return errc::out_of_range;
    case grpc::StatusCode::RESOURCE_EXHAUSTED: return errc::resource_exhausted;
    case grpc::StatusCode::NOT_FOUND: return errc::not_found;
    case grpc::StatusCode::UNAVAILABLE: return errc::unavailable;
    default: return errc::rpc_error;
  }
}
}  // namespace

// A reservation covers submission through callback destruction. Posting
// cannot allocate or reject a result once an operation has been admitted.
class DeliveryQueue {
  struct Work {
    std::shared_ptr<OperationState> op;
    Retirement retire;
  };

 public:
  static DeliveryQueue& instance() {
    static DeliveryQueue queue;
    return queue;
  }

  void reserve() {
    std::lock_guard lock(mutex_);
    if (stopping_ || reserved_ == slots_.size())
      throw std::system_error(errc::resource_exhausted);
    ++reserved_;
  }

  void release() {
    std::lock_guard lock(mutex_);
    --reserved_;
    wake_.notify_one();
  }

  void post(std::shared_ptr<OperationState> op, Retirement retire = {}) {
    std::lock_guard lock(mutex_);
    slots_[(head_ + count_) % slots_.size()] = Work{std::move(op), retire};
    ++count_;
    wake_.notify_one();
  }

 private:
  DeliveryQueue() : worker_([this] { run(); }) {}
  ~DeliveryQueue() {
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
      wake_.notify_one();
    }
    worker_.join();
  }

  void run() {
    on_worker = true;
    for (;;) {
      Work work;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return count_ || (stopping_ && !reserved_); });
        if (!count_) return;
        work = std::move(slots_[head_]);
        head_ = (head_ + 1) % slots_.size();
        --count_;
      }
      if (work.op) work.op->deliver();
      else work.retire.destroy(work.retire.object);
      release();
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::array<Work, 1024> slots_;
  std::size_t head_ = 0, count_ = 0, reserved_ = 0;
  bool stopping_ = false;
  std::thread worker_;
};

void reserve_retirement() { DeliveryQueue::instance().reserve(); }

void post_retirement(Retirement job) noexcept {
  DeliveryQueue::instance().post({}, job);
}

void Group::add(const std::shared_ptr<OperationState>& op) {
  std::lock_guard lock(mutex_);
  active_.emplace(op.get(), op);
}

void Group::remove(OperationState* op) {
  std::lock_guard lock(mutex_);
  active_.erase(op);
}

void Group::cancel_all() noexcept {
  decltype(active_) pending;
  {
    std::lock_guard lock(mutex_);
    pending.swap(active_);
  }
  for (auto& entry : pending)
    if (auto op = entry.second.lock()) op->cancel();
}

OperationState::OperationState(Deadline deadline, bool mutation)
    : deadline_(deadline), decision_(deadline, mutation) {}

void OperationState::reserve(const std::shared_ptr<Group>& group) {
  queue_ = &DeliveryQueue::instance();
  queue_->reserve();
  try {
    group->add(shared_from_this());
    group_ = group;
  } catch (...) {
    queue_->release();
    throw;
  }
}

bool OperationState::begin(std::optional<errc> rejection) {
  auto now = Clock::now();
  if (rejection || now >= deadline_) {
    error_ = Error::no_effect(now >= deadline_ ? errc::deadline_exceeded : *rejection);
    publish();
    return false;
  }
  auto budget = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline_ - now);
  context_.set_deadline(gpr_time_add(gpr_now(GPR_CLOCK_MONOTONIC),
      gpr_time_from_nanos(budget.count(), GPR_TIMESPAN)));
  auto action = decision_.step(Input::dispatch, Clock::now());
  if (action.send) return true;
  error_ = decision_.error();
  publish();
  return false;
}

// Submission is exclusive until dispatch. Afterwards only the winner under
// mutex_ publishes. No user code runs on the publishing thread.
void OperationState::publish() {
  ready_ = true;
  if (queue_) queue_->post(shared_from_this());
  else changed_.notify_one();
}

void OperationState::finish(const grpc::Status& status) {
  std::lock_guard lock(mutex_);
  if (decision_.step(Input::finish, Clock::now(), classify(status)).notify) {
    error_ = decision_.error();
    publish();
  }
}

void OperationState::interrupt(Input input) noexcept {
  bool stop;
  {
    std::lock_guard lock(mutex_);
    if (ready_) return;
    auto action = decision_.step(input, Clock::now());
    if (!action.notify) return;
    stop = action.cancel_transport;
    error_ = decision_.error();
    publish();
  }
  if (stop) context_.TryCancel();
}

void OperationState::cancel() noexcept { interrupt(Input::cancel); }

void OperationState::wait() {
  std::unique_lock lock(mutex_);
  if (!changed_.wait_until(lock, deadline_, [this] { return ready_; })) {
    lock.unlock();
    interrupt(Input::timer);
  }
}

void OperationState::deliver() {
  invoke();
  group_->remove(this);
  std::lock_guard lock(mutex_);
  drained_ = true;
  changed_.notify_all();
}

Drain OperationState::drain(Deadline until) const {
  std::unique_lock lock(mutex_);
  if (drained_) return Drain::Drained;
  if (on_worker) return Drain::WouldDeadlock;
  return changed_.wait_until(lock, until, [this] { return drained_; })
      ? Drain::Drained : Drain::Incomplete;
}
}  // namespace etcd::detail

namespace etcd {
Operation::Operation(std::shared_ptr<detail::OperationState> state)
    : state_(std::move(state)) {}
Operation::Operation(Operation&&) noexcept = default;
Operation& Operation::operator=(Operation&& other) noexcept {
  if (this != &other) {
    cancel();
    state_ = std::move(other.state_);
  }
  return *this;
}
Operation::~Operation() { cancel(); }
void Operation::cancel() const noexcept {
  if (state_) state_->cancel();
}
Drain Operation::drain(Deadline until) const {
  return state_ ? state_->drain(until) : Drain::Drained;
}
}  // namespace etcd
