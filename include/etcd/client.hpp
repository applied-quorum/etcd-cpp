#pragma once

#include <memory>
#include <string_view>

namespace etcd {

// A move-only owner. Construction does not wait for a connection.
// Synchronize moves, close and destruction externally.
class Client final {
 public:
  // Plaintext only. Accepts a DNS hostname or IPv4 address and a TCP port.
  // Invalid input throws std::invalid_argument.
  static Client insecure(std::string_view host, int port);

  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;
  Client(Client&&) noexcept;
  Client& operator=(Client&&) noexcept;
  ~Client();

  // Reports local ownership, not server reachability.
  [[nodiscard]] bool is_open() const noexcept;
  void close() noexcept;

 private:
  struct Impl;
  explicit Client(std::unique_ptr<Impl>) noexcept;
  std::unique_ptr<Impl> impl_;
};

}  // namespace etcd
