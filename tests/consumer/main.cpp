#include <etcd/client.hpp>
#include <etcd/watch_gap.hpp>

#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

using etcd::Client;
static_assert(!std::is_copy_constructible_v<Client>);
static_assert(!std::is_copy_assignable_v<Client>);
static_assert(std::is_nothrow_move_constructible_v<Client>);
static_assert(std::is_nothrow_move_assignable_v<Client>);
static_assert(std::is_nothrow_destructible_v<Client>);
#if REQUESTED_STD == 17
static_assert(__cplusplus == 201703L);
#elif REQUESTED_STD == 20
static_assert(__cplusplus == 202002L);
#elif REQUESTED_STD == 23
static_assert(__cplusplus > 202002L);
#endif

bool rejected(std::string_view host, int port) {
  try {
    auto client = Client::insecure(host, port);
    return false;
  } catch (const std::invalid_argument&) {
    return true;
  }
}

int main() {
  const auto gap = etcd::analyze_watch_gap({1, "k", 10, {}}, {1, "k", 12, {}});
  if (!gap || gap->mutations.contains(1) || !gap->mutations.contains(2)) return 10;
  for (auto host : {"", ".x", "x.", "a..b", "-a", "a-", "http://host",
                    "host:80", "a b", "unix:/tmp/socket", "[::1]", "user@host"})
    if (!rejected(host, 2379)) return 1;
  if (!rejected(std::string_view("a\0b", 3), 1) ||
      !rejected(std::string(64, 'x'), 1)) return 2;
  for (int port : {-1, 0, 65536})
    if (!rejected("localhost", port)) return 3;
  auto a = Client::insecure("127.0.0.1", 1);
  auto b = Client::insecure("test-host.example", 65535);
  auto c = std::move(a);
  if (a.is_open() || !c.is_open()) return 4;
  a.close();
  b = std::move(c);
  if (!b.is_open() || c.is_open()) return 5;
  auto& alias = b;
  b = std::move(alias);
  if (!b.is_open()) return 6;
  b.close();
  b.close();
  if (b.is_open()) return 7;
  a = Client::insecure("localhost", 2379);
  b = std::move(a);
  b = std::move(c);
  if (b.is_open() || a.is_open()) return 8;
  auto live = Client::insecure("localhost", 2379);
  return live.is_open() ? 0 : 9;
}
