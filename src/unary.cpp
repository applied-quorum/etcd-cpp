#include "unary.hpp"

namespace etcd::detail {

grpc::Status UnaryCompletion::wait() {
  std::unique_lock lock(mutex_);
  ready_.wait(lock, [this] { return done_; });
  return status_;
}

void UnaryCompletion::OnDone(const grpc::Status& status) {
  std::lock_guard lock(mutex_);
  status_ = status;
  done_ = true;
  // Notify under the lock so the waiter cannot destroy ready_ first.
  ready_.notify_one();
}

}  // namespace etcd::detail
