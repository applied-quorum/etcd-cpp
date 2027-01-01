// A controlled bidi peer. No sleeps establish ordering between protocol events.
#include <etcd/client.hpp>
#include "etcd_kv.grpc.pb.h"
#include <grpcpp/grpcpp.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <thread>

using namespace std::chrono_literals;
namespace wire = etcdserverpb;
using Stop = etcd::WatchStop;
using Reply = wire::ClientWatchReply;
using Request = wire::ClientWatchRequest;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "check failed at line %d\n", __LINE__); std::abort(); } } while (false)

class Peer final : public wire::Watch::Service {
 public:
  std::atomic<int> calls{0};
  std::atomic<int> cancellations{0};

  grpc::Status Watch(grpc::ServerContext*, grpc::ServerReaderWriter<Reply, Request>* io) override {
    auto generation = ++calls;
    Request req;
    while (io->Read(&req)) {
      if (req.has_cancel()) {
        ++cancellations;
        continue;
      }
      const auto& create = req.create();
      auto key = create.key();
      CHECK(create.watch_id() > 0);
      Reply reply;
      reply.set_watch_id(create.watch_id());
      reply.set_created(true);
      reply.mutable_header()->set_revision(999);
      if (!io->Write(reply)) break;
      reply.set_created(false);
      if (key == "held") {
        CHECK(create.start_revision() == (generation == 1 ? 101 : 102));
      } else {
        CHECK(generation == 2 && create.start_revision() == 101);
      }
      auto* kv = reply.add_events()->mutable_kv();
      kv->set_key(key + "/a");
      kv->set_mod_revision(create.start_revision());
      kv->set_value("payload");
      if (key == "fragment") reply.set_fragment(true);
      if (!io->Write(reply)) break;
      if (generation == 1) return grpc::Status(grpc::StatusCode::UNAVAILABLE, "drop");
    }
    return grpc::Status::OK;
  }
};

int main() {
  Peer peer;
  int port = 0;
  grpc::ServerBuilder b;
  b.RegisterService(&peer);
  b.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
  auto server = b.BuildAndStart();
  CHECK(server && port);
  {
    auto c = etcd::Client::insecure("127.0.0.1", port);
    auto stream = c.watch_stream();
    c.close();
    bool disconnected = false;
    auto pump = [&](auto ready) {
      auto until = std::chrono::steady_clock::now() + 5s;
      while (!ready()) {
        CHECK(std::chrono::steady_clock::now() < until);
        disconnected = stream.poll() == etcd::WatchPoll::Disconnected;
        std::this_thread::yield();
      }
    };
    std::optional<etcd::WatchTicket> token;
    int received = 0;
    auto held = stream.manual_prefix("held", 100, [&](auto batch, auto ticket) {
      CHECK(batch.revision == 101 + received++);
      token.emplace(std::move(ticket));
    });
    pump([&] { return disconnected; });
    CHECK(held.dispatch() && held.safe_revision() == 100);
    stream.reconnect();
    auto failure = stream.prefix("fail", 100, [](const auto&) { throw 1; });
    auto abandon = stream.manual_prefix("abandon", 100, [](auto, auto) {});
    auto oversized = stream.prefix("limit", 100, [](auto&) { std::abort(); }, {1, 1});
    auto fragment = stream.prefix("fragment", 100, [](auto&) { std::abort(); });
    pump([&] {
      failure.dispatch();
      abandon.dispatch();
      return failure.drained() && abandon.drained() && oversized.drained() && fragment.drained();
    });
    CHECK(failure.status() == Stop::CallbackFailed && failure.safe_revision() == 100);
    CHECK(abandon.status() == Stop::DeliveryAbandoned && abandon.safe_revision() == 100);
    CHECK(oversized.status() == Stop::TooLarge && fragment.status() == Stop::InvalidResponse);
    CHECK(peer.calls == 2 && held.safe_revision() == 100 && !held.dispatch());
    std::thread worker([t = std::move(*token)]() mutable { CHECK(t.ack() && !t.ack()); });
    worker.join();
    CHECK(!token->ack());
    pump([&] { return held.dispatch(); });
    CHECK(held.safe_revision() == 101 && received == 2);
    held.cancel();
    pump([&] { return held.status() == Stop::Cancelled && peer.cancellations == 5; });
    CHECK(!held.drained() && token->ack() && held.drained());
    CHECK(!held.dispatch() && held.safe_revision() == 102);

    // Settle before return, then hold the callback open across cancellation.
    std::atomic<bool> entered{false}, leave{false};
    auto early = stream.manual_prefix("early", 100, [&](auto, auto t) {
      CHECK(t.ack());
      entered = true;
      while (!leave) std::this_thread::yield();
    });
    std::thread consumer([&] {
      while (!early.dispatch()) std::this_thread::yield();
    });
    pump([&] { return entered.load(); });
    early.cancel();
    pump([&] { return early.status() == Stop::Cancelled; });
    CHECK(!early.drained() && early.safe_revision() == 101);
    leave = true;
    consumer.join();
    CHECK(early.drained());

    auto queued = stream.prefix("queued", 100, [](auto&) {});
    auto barrier = stream.prefix("barrier", 100, [](auto&) {});
    pump([&] { return barrier.dispatch(); });
    queued.cancel();
    stream.poll();
    CHECK(!queued.drained() && queued.dispatch() && queued.drained());
    CHECK(queued.safe_revision() == 101 && !queued.dispatch());
  }
  server->Shutdown();
}
