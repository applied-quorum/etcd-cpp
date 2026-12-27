#pragma once

#include <grpcpp/support/client_callback.h>

#include <condition_variable>
#include <mutex>

namespace etcd::detail {

// One per unary call. The caller owns the context and buffers until wait()
// returns. Always set a deadline before binding and wait off the gRPC threads.
class UnaryCompletion final : public grpc::ClientUnaryReactor {
 public:
  grpc::Status wait();

 private:
  void OnDone(const grpc::Status& status) override;

  std::mutex mutex_;
  std::condition_variable ready_;
  grpc::Status status_;
  bool done_ = false;
};

}  // namespace etcd::detail
