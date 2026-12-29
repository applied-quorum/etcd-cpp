#include <etcd/client.hpp>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <type_traits>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using namespace etcd;

static_assert(!std::is_copy_constructible_v<Operation>);
static_assert(std::is_nothrow_move_constructible_v<Operation>);

int main() {
  auto client = Client::insecure("127.0.0.1", 1, 200ms);
  auto missing = client.get("");
  if (missing || missing.error().code() != errc::invalid_argument) return 1;
  if (client.get_range("z", "a") || client.get_prefix("")) return 2;
  if (client.get("k", GetOptions{}.revision(-1))) return 3;
  auto past = Clock::now() - 1s;
  auto put = client.put("key", "", PutOptions{}.lease(42).prev_kv().deadline(past));
  if (put || put.error().code() != errc::deadline_exceeded ||
      put.error().outcome() != Outcome::NoEffect) return 4;

  int count = 0;
  auto op = client.async_get("key", GetOptions{}.deadline(past),
      [token = std::make_unique<int>(1), &count](Result<GetResponse> result) {
        if (!result && result.error().code() == errc::deadline_exceeded)
          count += *token;
        throw std::runtime_error("exercise exceptional callback cleanup");
      });
  auto moved = std::move(op);
  moved.cancel();
  if (moved.drain(Clock::now() + 5s) != Drain::Drained || count != 1) return 5;
  auto request = Txn{}.when(etcd::mod_revision("config") == 42)
      .then(etcd::get("config")).otherwise(etcd::put("config", "v2"));
  auto expired = client.txn(request, TxnOptions{}.deadline(past));
  if (!request.may_write() || expired || expired.error().outcome() != Outcome::NoEffect ||
      expired.error().code() != errc::deadline_exceeded) return 7;
  auto duplicate = client.txn(Txn{}.then(etcd::put("x", "1")).then(etcd::put("x", "2")));
  if (duplicate || duplicate.error().code() != errc::invalid_argument) return 8;
  bool called = false;
  auto txn = client.async_txn(Txn{}.then(etcd::get("")), TxnOptions{},
      [token = std::make_unique<int>(1), &called](Result<TxnResponse> r) {
        called = *token && !r && r.error().code() == errc::invalid_argument;
      });
  if (txn.drain(Clock::now() + 5s) != Drain::Drained || !called) return 9;
  client.close();
  auto closed = client.async_put("k", "v", [&count](Result<PutResponse> r) {
    if (!r && r.error().code() == errc::closed) ++count;
  });
  if (closed.drain(Clock::now() + 5s) != Drain::Drained || count != 2) return 6;
}
