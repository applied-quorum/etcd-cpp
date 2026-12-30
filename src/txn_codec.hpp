#pragma once

#include <etcd/txn.hpp>
#include "etcd_kv.pb.h"

#include <algorithm>

namespace etcd::detail {

struct TxnCodec {
  static bool encode(const Txn& txn, etcdserverpb::ClientTxn& out) {
    if (txn.yes_.empty() && txn.no_.empty()) return false;
    for (const auto& condition : txn.conditions_) {
      if (condition.key.empty()) return false;
      compare(condition, *out.add_compare());
    }
    return branch(txn.yes_, *out.mutable_success()) &&
           branch(txn.no_, *out.mutable_failure());
  }

 private:
  static void compare(const Predicate& p, etcdserverpb::ClientCompare& c) {
    using Wire = etcdserverpb::ClientCompare;
    c.set_key(p.key);
    switch (p.relation) {
      case Relation::equal: c.set_result(Wire::EQUAL); break;
      case Relation::unequal: c.set_result(Wire::NOT_EQUAL); break;
      case Relation::less: c.set_result(Wire::LESS); break;
      case Relation::greater: c.set_result(Wire::GREATER); break;
    }
    switch (p.field) {
      case Field::modified:
        c.set_target(Wire::MOD);
        c.set_mod_revision(std::get<std::int64_t>(p.operand));
        break;
      case Field::created:
        c.set_target(Wire::CREATE);
        c.set_create_revision(std::get<std::int64_t>(p.operand));
        break;
      case Field::version:
        c.set_target(Wire::VERSION);
        c.set_version(std::get<std::int64_t>(p.operand));
        break;
      case Field::lease:
        c.set_target(Wire::LEASE);
        c.set_lease(std::get<std::int64_t>(p.operand));
        break;
      case Field::value:
        c.set_target(Wire::VALUE);
        c.set_value(std::get<std::string>(p.operand));
        break;
    }
  }

  static bool branch(const std::vector<TxnOp>& ops,
                     google::protobuf::RepeatedPtrField<etcdserverpb::ClientOp>& out) {
    std::vector<std::string_view> writes;
    for (const auto& op : ops) {
      if (auto* read = std::get_if<ReadKey>(&op)) {
        if (read->key.empty()) return false;
        out.Add()->mutable_range()->set_key(read->key);
      } else {
        const auto& write = std::get<WriteKey>(op);
        if (write.key.empty()) return false;
        if (ops.size() > 1) writes.push_back(write.key);
        auto* put = out.Add()->mutable_put();
        put->set_key(write.key);
        put->set_value(write.value);
      }
    }
    std::sort(writes.begin(), writes.end());
    return std::adjacent_find(writes.begin(), writes.end()) == writes.end();
  }
};

}  // namespace etcd::detail
