#include "channel.hpp"
#include "unary.hpp"
#include "probe.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <chrono>

namespace {
using namespace std::chrono_literals;
using package_test::Ping;
using package_test::Probe;

class EchoService final : public Probe::Service {
  grpc::Status Echo(grpc::ServerContext*, const Ping* in, Ping* out) override {
    out->set_id(in->id());
    return grpc::Status::OK;
  }
};

grpc::Status call(Probe::Stub& stub, Ping& response, bool expired) {
  grpc::ClientContext context;
  context.set_deadline(std::chrono::system_clock::now() + (expired ? -5s : 5s));
  Ping request;
  request.set_id(42);
  etcd::detail::UnaryCompletion completion;
  stub.async()->Echo(&context, &request, &response, &completion);
  completion.StartCall();
  return completion.wait();
}
}  // namespace

int main() {
  EchoService service;
  grpc::ServerBuilder builder;
  int port = 0;
  builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
  builder.RegisterService(&service);
  auto server = builder.BuildAndStart();
  if (!server || !port) return 1;
  auto stub = Probe::NewStub(etcd::detail::make_channel("127.0.0.1", port));
  Ping first, expired, last;
  if (!call(*stub, first, false).ok() || first.id() != 42) return 2;
  if (call(*stub, expired, true).error_code() != grpc::DEADLINE_EXCEEDED) return 3;
  if (!call(*stub, last, false).ok() || last.id() != 42) return 4;
  server->Shutdown();
}
