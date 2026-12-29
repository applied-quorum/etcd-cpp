// Run only against a fresh disposable member via verification/dst/kv_member.py.
#include <etcd/client.hpp>

#include <chrono>
#include <cstdlib>
#include <string>

using namespace std::chrono_literals;
using namespace etcd;
using Clock = std::chrono::steady_clock;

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
  return count == 3 ? 0 : 13;
}
