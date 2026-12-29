#include <etcd/client.hpp>
#include "etcd_kv.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <atomic>
#include <chrono>
#include <future>

using namespace std::chrono_literals;
using namespace etcd;
using Clock = std::chrono::steady_clock;
namespace wire = etcdserverpb;

// A committed request is counted before losing its reply. The gated request
// lets the caller cancel or close without timing assumptions about dispatch.
class Service final : public wire::KV::Service {
 public:
  std::atomic<int> writes{0};
  std::atomic<int> transactions{0};

  grpc::Status Txn(grpc::ServerContext*, const wire::ClientTxn* request,
                   wire::ClientTxnReply* reply) override {
    ++transactions;
    if (request->compare_size() && request->compare(0).key() == "malformed") {
      reply->mutable_header()->set_revision(22);
      reply->set_succeeded(true);
      reply->add_responses()->mutable_range();  // Expected a Put.
      return grpc::Status::OK;
    }
    return {grpc::StatusCode::UNAVAILABLE, "lost transaction reply"};
  }
  std::promise<void> entered;
  std::promise<void> release;

  grpc::Status Put(grpc::ServerContext*, const wire::ClientWrite* request,
                   wire::ClientWritten* response) override {
    ++writes;
    if (request->key() == "lost")
      return {grpc::StatusCode::UNAVAILABLE, "lost reply"};
    entered.set_value();
    release.get_future().wait_for(5s);
    response->mutable_header()->set_revision(42);
    return grpc::Status::OK;
  }
};

int run(bool close) {
  Service service;
  grpc::ServerBuilder builder;
  int port = 0;
  builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
  builder.RegisterService(&service);
  auto server = builder.BuildAndStart();
  if (!server || !port) return 1;
  auto c = Client::insecure("127.0.0.1", port);
  auto lost = c.put("lost", "v");
  if (lost || lost.error().code() != errc::outcome_unknown ||
      lost.error().cause() != errc::unavailable || service.writes != 1) return 2;

  auto read = c.txn(Txn{}.then(etcd::get("k")));
  if (read || read.error().code() != errc::unavailable ||
      read.error().outcome() != Outcome::NoEffect) return 5;
  auto uncertain = c.txn(Txn{}.when(etcd::version("k") == 0)
      .then(etcd::get("k")).otherwise(etcd::put("k", "new")));
  if (uncertain || uncertain.error().code() != errc::outcome_unknown ||
      uncertain.error().cause() != errc::unavailable) return 6;
  auto malformed = c.txn(Txn{}.when(etcd::version("malformed") == 0)
      .then(etcd::put("k", "new")));
  if (malformed || malformed.error().code() != errc::outcome_unknown ||
      malformed.error().cause() != errc::rpc_error || service.transactions != 3) return 7;

  std::promise<void> resumed;
  auto gate = resumed.get_future();
  std::promise<void> started;
  std::atomic<int> callbacks{0};
  std::atomic<bool> correct{false};
  Operation* handle = nullptr;
  auto op = c.async_put("gated", "v", [&](Result<PutResponse> r) {
    ++callbacks;
    started.set_value();
    gate.wait();
    correct = !r && r.error().outcome() == Outcome::Unknown &&
              r.error().cause() == errc::cancelled &&
              handle->drain(Clock::now()) == Drain::WouldDeadlock;
  });
  handle = &op;
  bool sent = service.entered.get_future().wait_for(3s) == std::future_status::ready;
  if (close) c.close();
  else op.cancel();
  bool delivered = started.get_future().wait_for(2s) == std::future_status::ready;
  bool blocked = op.drain(Clock::now()) == Drain::Incomplete;
  op.cancel();
  service.release.set_value();
  resumed.set_value();
  auto drained = op.drain(Clock::now() + 5s);
  server->Shutdown();
  if (!sent || !delivered || !blocked || drained != Drain::Drained) return 3;
  return correct && callbacks == 1 && service.writes == 2 ? 0 : 4;
}

int main() {
  if (auto result = run(false)) return result;
  return run(true);
}
