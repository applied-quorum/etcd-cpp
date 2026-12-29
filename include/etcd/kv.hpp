#pragma once

#include <etcd/result.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace etcd {

using Deadline = std::chrono::steady_clock::time_point;

struct ResponseHeader {
  std::uint64_t cluster_id, member_id;
  std::int64_t revision;
  std::uint64_t raft_term;
};

struct KeyValue {
  std::string key, value;
  std::int64_t create_revision, mod_revision, version, lease;
};

struct GetResponse {
  ResponseHeader header;
  std::optional<KeyValue> kv;
};

struct RangeResponse {
  ResponseHeader header;
  std::vector<KeyValue> kvs;
};

struct PutResponse {
  ResponseHeader header;
  std::optional<KeyValue> prev_kv;
};

class GetOptions {
 public:
  GetOptions& revision(std::int64_t revision) noexcept {
    revision_ = revision;
    return *this;
  }
  GetOptions& deadline(Deadline time) noexcept {
    deadline_ = time;
    return *this;
  }

 private:
  friend class Client;
  std::int64_t revision_ = 0;
  std::optional<Deadline> deadline_;
};

class PutOptions {
 public:
  PutOptions& lease(std::int64_t id) noexcept {
    lease_ = id;
    return *this;
  }
  PutOptions& prev_kv(bool enable = true) noexcept {
    previous_ = enable;
    return *this;
  }
  PutOptions& deadline(Deadline time) noexcept {
    deadline_ = time;
    return *this;
  }

 private:
  friend class Client;
  std::int64_t lease_ = 0;
  bool previous_ = false;
  std::optional<Deadline> deadline_;
};

enum class Drain { Drained, Incomplete, WouldDeadlock };

namespace detail {
class OperationState;

// Type erase once at submission, including callbacks with move-only captures.
template <class T>
struct Callback {
  virtual ~Callback() = default;
  virtual void invoke(Result<T>) = 0;
};

template <class T, class F>
std::unique_ptr<Callback<T>> callback(F&& f) {
  struct Model final : Callback<T> {
    std::decay_t<F> fn;
    explicit Model(F&& input) : fn(std::forward<F>(input)) {}
    void invoke(Result<T> result) override { std::invoke(fn, std::move(result)); }
  };
  return std::make_unique<Model>(std::forward<F>(f));
}
}  // namespace detail

class [[nodiscard]] Operation {
 public:
  Operation(Operation&&) noexcept;
  Operation& operator=(Operation&&) noexcept;
  ~Operation();
  void cancel() const noexcept;
  Drain drain(Deadline until) const;

 private:
  friend class Client;
  explicit Operation(std::shared_ptr<detail::OperationState> state);
  std::shared_ptr<detail::OperationState> state_;
};

}  // namespace etcd
