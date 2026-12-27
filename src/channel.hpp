#pragma once

#include <memory>
#include <string_view>

namespace grpc {
class Channel;
}

namespace etcd::detail {
std::shared_ptr<grpc::Channel> make_channel(std::string_view host, int port);
}
