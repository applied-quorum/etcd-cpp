// Fresh etcd member, compacted through revision 4 by watch_member.py.
#include <etcd/client.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <thread>

using namespace std::chrono_literals;

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  auto client = etcd::Client::insecure("127.0.0.1", std::stoi(argv[1]));
  auto stream = client.watch_stream();
  auto snapshot = client.get("seed");
  if (!snapshot || snapshot.value().header.revision != 4) return 2;
  auto rev = snapshot.value().header.revision;
  auto old = stream.prefix("seed", 1, [](const auto&) { std::abort(); });
  std::optional<etcd::WatchTicket> ticket;
  auto slow = stream.manual_prefix("slow/", rev, [&](auto batch, auto t) {
    if (batch.events.size() != 1 || batch.events.front().kv.value != "first") std::abort();
    ticket.emplace(std::move(t));
  });
  int calls = 0;
  auto fast = stream.prefix("fast/", rev, [&](const auto& batch) {
    if (batch.events.size() != 2 || batch.events[0].kv.mod_revision != batch.revision ||
        batch.events[1].kv.mod_revision != batch.revision) std::abort();
    ++calls;
  });
  auto pump = [&](auto ready) {
    auto until = std::chrono::steady_clock::now() + 5s;
    while (!ready()) {
      if (stream.poll() == etcd::WatchPoll::Disconnected ||
          std::chrono::steady_clock::now() >= until) {
        std::fprintf(stderr, "old=%d slow=%d fast=%d calls=%d\n",
          int(old.status()), int(slow.status()), int(fast.status()), calls);
        std::abort();
      }
      slow.dispatch();
      fast.dispatch();
      std::this_thread::sleep_for(1ms);
    }
  };
  pump([&] { return old.drained(); });
  if (old.status() != etcd::WatchStop::ResyncRequired) return 3;
  auto first = client.put("slow/a", "first");
  if (!first) return 4;
  pump([&] { return ticket.has_value(); });
  if (slow.safe_revision() != rev || !client.put("slow/b", "overflow")) return 5;
  pump([&] { return slow.status() == etcd::WatchStop::SlowConsumer; });
  if (slow.drained()) return 6;
  for (int i = 1; i <= 3; ++i) {
    auto t = etcd::Txn{}.when(etcd::version("absent") == 0)
        .then(etcd::put("fast/a", "one")).then(etcd::put("fast/b", "two"));
    auto result = client.txn(t);
    if (!result || !result.value().succeeded) return 7;
    pump([&] { return calls == i; });
    if (fast.safe_revision() != result.value().header.revision) return 8;
  }
  std::thread worker([t = std::move(*ticket)]() mutable {
    if (!t.ack() || t.ack()) std::abort();
  });
  worker.join();
  if (!slow.drained() || slow.safe_revision() != first.value().header.revision) return 9;
  fast.cancel();
  pump([&] { return fast.drained(); });
  if (fast.status() != etcd::WatchStop::Cancelled || calls != 3) return 10;
}
