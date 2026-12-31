#pragma once

#include <memory>
#include <string>
#include <string_view>

namespace grpc {
class Channel;
}

namespace etcd {
class WatchStream;
namespace detail {
// Reserve once per transport attempt. Release the final channel reference
// outside gRPC reactions, even when the client and stream have both gone.
struct Retirement {
  void* object = nullptr;
  void (*destroy)(void*) noexcept = nullptr;
};
void reserve_retirement();
void post_retirement(Retirement) noexcept;
struct WatchFactory {
  static WatchStream make(std::shared_ptr<grpc::Channel>);
};
std::string prefix_end(std::string_view key);
std::shared_ptr<grpc::Channel> make_channel(std::string_view host, int port);
}  // namespace detail
}  // namespace etcd
