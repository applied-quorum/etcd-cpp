#include <etcd/client.hpp>

#include "channel.hpp"

#include <grpcpp/create_channel.h>
#include <grpcpp/security/credentials.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace etcd {
namespace {
bool valid_host(std::string_view host) {
  if (host.empty() || host.size() > 253 || host.back() == '.') return false;
  while (!host.empty()) {
    const auto label = host.substr(0, host.find('.'));
    if (label.empty() || label.size() > 63 || label.front() == '-' ||
        label.back() == '-') return false;
    for (char c : label) {
      if (!(('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') ||
            ('0' <= c && c <= '9') || c == '-')) return false;
    }
    if (label.size() == host.size()) break;
    host.remove_prefix(label.size() + 1);
  }
  return true;
}
}  // namespace

std::shared_ptr<grpc::Channel> detail::make_channel(std::string_view host, int port) {
  if (!valid_host(host) || port < 1 || port > 65535)
    throw std::invalid_argument("expected a hostname and port in 1..65535");
  auto channel = grpc::CreateChannel("dns:///" + std::string(host) + ":" +
                                        std::to_string(port),
                                    grpc::InsecureChannelCredentials());
  if (!channel) throw std::runtime_error("channel creation failed");
  return channel;
}

struct Client::Impl {
  std::shared_ptr<grpc::Channel> channel;
};

Client Client::insecure(std::string_view host, int port) {
  return Client(std::make_unique<Impl>(detail::make_channel(host, port)));
}

Client::Client(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Client::Client(Client&&) noexcept = default;
Client& Client::operator=(Client&& other) noexcept {
  if (this != &other) impl_ = std::move(other.impl_);
  return *this;
}
Client::~Client() = default;
bool Client::is_open() const noexcept { return static_cast<bool>(impl_); }
void Client::close() noexcept { impl_.reset(); }

}  // namespace etcd
