#pragma once

#include "kv_decision.hpp"
#include <etcd/kv.hpp>
#include <grpcpp/client_context.h>

#include <condition_variable>
#include <mutex>
#include <unordered_map>

namespace etcd::detail {

class DeliveryQueue;
class Group {
 public:
  void add(const std::shared_ptr<OperationState>& op);
  void remove(OperationState* op);
  void cancel_all() noexcept;

 private:
  std::mutex mutex_;
  std::unordered_map<OperationState*, std::weak_ptr<OperationState>> active_;
};

class OperationState : public std::enable_shared_from_this<OperationState> {
 public:
  OperationState(Deadline deadline, bool mutation);
  virtual ~OperationState() = default;
  void cancel() noexcept;
  Drain drain(Deadline until) const;
  void deliver();

 protected:
  void reserve(const std::shared_ptr<Group>& group);
  bool begin(std::optional<errc> rejection);
  void finish(const grpc::Status& status);
  void wait();
  grpc::ClientContext context_;
  std::optional<Error> error_;

 private:
  virtual void invoke() = 0;
  void publish();
  void interrupt(KvDecision::Input input) noexcept;
  Deadline deadline_;
  KvDecision decision_;
  mutable std::mutex mutex_;
  mutable std::condition_variable changed_;
  bool ready_ = false;
  bool drained_ = false;
  DeliveryQueue* queue_ = nullptr;
  std::shared_ptr<Group> group_;
};

}  // namespace etcd::detail
