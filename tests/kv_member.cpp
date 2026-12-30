// Run only against a fresh disposable member via verification/dst/kv_member.py.
#include <etcd/client.hpp>

#include "etcd_kv.grpc.pb.h"
#include <grpcpp/grpcpp.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>

using namespace std::chrono_literals;
using namespace etcd;
using Clock = std::chrono::steady_clock;

namespace wire = etcdserverpb;

class DropReply final : public wire::KV::Service {
 public:
  explicit DropReply(std::string port)
      : upstream_(wire::KV::NewStub(grpc::CreateChannel(
            "127.0.0.1:" + port, grpc::InsecureChannelCredentials()))) {}
  std::atomic<int> calls{0};

  grpc::Status Txn(grpc::ServerContext*, const wire::ClientTxn* request,
                   wire::ClientTxnReply*) override {
    ++calls;
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + 3s);
    wire::ClientTxnReply reply;
    auto status = upstream_->Txn(&context, *request, &reply);
    if (!status.ok()) return status;
    return {grpc::StatusCode::UNAVAILABLE, "suppressed successful reply"};
  }

 private:
  std::unique_ptr<wire::KV::Stub> upstream_;
};

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  auto c = Client::insecure("127.0.0.1", std::atoi(argv[1]));
  const std::string key("p\0k", 3);
  auto absent = c.get(key);
  if (!absent || absent.value().kv || absent.value().header.revision < 1) return 2;
  auto write = c.put(key, "");
  if (!write || write.value().prev_kv) return 3;
  auto rev = write.value().header.revision;
  auto update = c.put(key, std::string("a\0b", 3), PutOptions{}.prev_kv());
  if (!update || !update.value().prev_kv || !update.value().prev_kv->value.empty() ||
      update.value().prev_kv->mod_revision != rev) return 4;
  auto old = c.get(key, GetOptions{}.revision(rev));
  if (!old || !old.value().kv || !old.value().kv->value.empty()) return 5;
  auto current = c.get(key);
  if (!current || !current.value().kv || current.value().kv->version != 2 ||
      current.value().kv->value != std::string("a\0b", 3)) return 6;

  bool stored = false;
  auto put = c.async_put(std::string("p2"), std::string(500, 'v'),
      [flag = std::make_unique<bool>(true), &stored](Result<PutResponse> r) {
        stored = *flag && r.has_value();
      });
  if (put.drain(Clock::now() + 5s) != Drain::Drained || !stored) return 7;
  auto prefix = c.get_prefix("p");
  if (!prefix || prefix.value().kvs.size() != 2) return 8;
  auto range = c.get_range("p", "p2");
  if (!range || range.value().kvs.size() != 1 || range.value().kvs[0].key != key) return 9;
  if (!c.put("\xff\xff", "v") || !c.put("p\xff", "v")) return 10;
  if (c.get_prefix("\xff").value().kvs.size() != 1 ||
      c.get_prefix("p\xff").value().kvs.size() != 1) return 11;

  int count = 0;
  auto a = c.async_get(std::string("p2"), [&](Result<GetResponse> r) {
    if (r && r.value().kv && r.value().kv->value == std::string(500, 'v')) ++count;
  });
  auto b = c.async_get_prefix("p", [&](Result<RangeResponse> r) {
    if (r && r.value().kvs.size() == 3) ++count;
  });
  auto d = c.async_get_range("p", "p2", [&](Result<RangeResponse> r) {
    if (r && r.value().kvs.size() == 1) ++count;
  });
  for (auto* op : {&a, &b, &d})
    if (op->drain(Clock::now() + 5s) != Drain::Drained) return 12;
  if (count != 3) return 13;

  auto create = Txn{}.when(etcd::version("a") == 0)
      .then(etcd::put("a", std::string("v\0x", 3)))
      .then(etcd::put("b", "b1"))
      .otherwise(etcd::get("a"));
  auto first = c.txn(create);
  if (!first || !first.value().succeeded || first.value().responses.size() != 2 ||
      !std::holds_alternative<PutResponse>(first.value().responses[0])) return 14;
  auto revision = first.value().header.revision;
  auto second = c.txn(create);
  if (!second || second.value().succeeded || second.value().responses.size() != 1)
    return 15;
  const auto& found = std::get<GetResponse>(second.value().responses[0]).kv;
  if (!found || found->value != std::string("v\0x", 3) ||
      found->mod_revision != revision) return 16;
  auto check = Txn{}.when(etcd::mod_revision("b") == revision)
      .when(etcd::create_revision("a") > 0)
      .when(etcd::value("a") == std::string("v\0x", 3))
      .when(etcd::lease("a") != 1)
      .when(etcd::version("b") < 2)
      .then(etcd::get("missing")).then(etcd::put("b", "ok"));
  auto mixed = c.txn(check);
  if (!mixed || !mixed.value().succeeded ||
      std::get<GetResponse>(mixed.value().responses.at(0)).kv ||
      !std::holds_alternative<PutResponse>(mixed.value().responses.at(1))) return 17;

  bool wrote = false;
  auto handle = c.async_txn(Txn{}.when(etcd::version("a") == 0)
      .then(etcd::get("b")).otherwise(etcd::put("a", "changed")),
      [&wrote](Result<TxnResponse> r) {
        wrote = r && !r.value().succeeded && r.value().responses.size() == 1 &&
                std::holds_alternative<PutResponse>(r.value().responses[0]);
      });
  if (handle.drain(Clock::now() + 5s) != Drain::Drained || !wrote ||
      c.get("a").value().kv->value != "changed") return 18;

  // Suppress a real, successful upstream response after etcd has committed.
  DropReply proxy(argv[1]);
  grpc::ServerBuilder builder;
  int port = 0;
  builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
  builder.RegisterService(&proxy);
  auto server = builder.BuildAndStart();
  if (!server || !port) return 19;
  auto fault = Client::insecure("127.0.0.1", port);
  auto lost = fault.txn(Txn{}.when(etcd::version("a") == 0)
      .then(etcd::get("a")).otherwise(etcd::put("a", "committed")));
  server->Shutdown();
  if (lost || lost.error().code() != errc::outcome_unknown ||
      lost.error().cause() != errc::unavailable || proxy.calls != 1) return 20;
  auto observed = c.get("a");
  if (!observed || !observed.value().kv || observed.value().kv->value != "committed" ||
      observed.value().kv->version != 3) return 21;
}
