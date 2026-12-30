#pragma once

#include <etcd/kv.hpp>

#include <algorithm>
#include <string_view>
#include <variant>

namespace etcd {

namespace detail {
struct TxnCodec;
enum class Field { version, created, modified, value, lease };
enum class Relation { equal, unequal, less, greater };

struct Predicate {
  std::string key;
  Field field;
  Relation relation;
  std::variant<std::int64_t, std::string> operand;
};

template <class V>
class CompareKey {
 public:
  CompareKey(std::string_view key, Field field) : key_(key), field_(field) {}
  Predicate operator==(V v) const { return make(Relation::equal, v); }
  Predicate operator!=(V v) const { return make(Relation::unequal, v); }
  Predicate operator<(V v) const { return make(Relation::less, v); }
  Predicate operator>(V v) const { return make(Relation::greater, v); }

 private:
  Predicate make(Relation op, V v) const {
    if constexpr (std::is_same_v<V, std::string_view>)
      return {key_, field_, op, std::string(v)};
    else
      return {key_, field_, op, v};
  }

  std::string key_;
  Field field_;
};

struct ReadKey { std::string key; };
struct WriteKey { std::string key, value; };
using TxnOp = std::variant<ReadKey, WriteKey>;
}  // namespace detail

inline auto mod_revision(std::string_view key) {
  return detail::CompareKey<std::int64_t>(key, detail::Field::modified);
}
inline auto create_revision(std::string_view key) {
  return detail::CompareKey<std::int64_t>(key, detail::Field::created);
}
inline auto version(std::string_view key) {
  return detail::CompareKey<std::int64_t>(key, detail::Field::version);
}
inline auto lease(std::string_view key) {
  return detail::CompareKey<std::int64_t>(key, detail::Field::lease);
}
inline auto value(std::string_view key) {
  return detail::CompareKey<std::string_view>(key, detail::Field::value);
}
inline detail::TxnOp get(std::string_view key) {
  return detail::ReadKey{std::string(key)};
}
inline detail::TxnOp put(std::string_view key, std::string_view bytes) {
  return detail::WriteKey{std::string(key), std::string(bytes)};
}

// Own all operands. Preserve the value category of a fluent builder so
// assigning a chain on a temporary moves its vectors.
class Txn {
 public:
  Txn& when(detail::Predicate condition) & {
    conditions_.push_back(std::move(condition));
    return *this;
  }
  Txn&& when(detail::Predicate condition) && {
    return std::move(when(std::move(condition)));
  }
  Txn& then(detail::TxnOp op) & {
    yes_.push_back(std::move(op));
    return *this;
  }
  Txn&& then(detail::TxnOp op) && { return std::move(then(std::move(op))); }
  Txn& otherwise(detail::TxnOp op) & {
    no_.push_back(std::move(op));
    return *this;
  }
  Txn&& otherwise(detail::TxnOp op) && { return std::move(otherwise(std::move(op))); }

  bool may_write() const noexcept {
    auto writes = [](const auto& op) { return std::holds_alternative<detail::WriteKey>(op); };
    return std::any_of(yes_.begin(), yes_.end(), writes) ||
           std::any_of(no_.begin(), no_.end(), writes);
  }

 private:
  friend struct detail::TxnCodec;
  std::vector<detail::Predicate> conditions_;
  std::vector<detail::TxnOp> yes_, no_;
};

class TxnOptions {
 public:
  TxnOptions& deadline(Deadline time) noexcept {
    deadline_ = time;
    return *this;
  }

 private:
  friend class Client;
  std::optional<Deadline> deadline_;
};

struct TxnResponse {
  ResponseHeader header;
  bool succeeded;
  std::vector<std::variant<GetResponse, PutResponse>> responses;
};

}  // namespace etcd
