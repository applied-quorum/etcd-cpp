#pragma once

#include "scheduler.hpp"

#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace dst {
using Number = std::int64_t;
using Revision = std::pair<Number, std::size_t>;
struct Write {
  std::string key;
  std::optional<std::string> value;  // nullopt deletes, empty string stores.
  Number lease = 0;
};
struct Change : Write {
  Number created, modified, version;
};
struct Expiry {
  Number lease;
  Id generation;
  Tick due;
};
struct Compacted {};
struct FutureRevision {};

// One scheduler event owns each mutation. Copies leave the store on reads,
// so later compaction cannot invalidate an in-flight response.
class Store {
  struct Lease {
    Tick ttl;
    Expiry expiry;
    std::set<std::string> keys;
  };
  Number head_ = 1, floor_ = 0;
  Id generation_ = 0;
  std::map<Revision, Change> log_;
  std::map<std::string, std::vector<Revision>> index_;
  std::map<Number, Lease> leases_;

  void check(Number rev) const {
    if (rev < floor_) throw Compacted{};
    if (rev > head_) throw FutureRevision{};
  }

 public:
  Number head() const { return head_; }
  std::size_t records() const { return log_.size(); }

  std::optional<Change> get(const std::string& key, Number rev = 0) const {
    if (!rev) rev = head_;
    check(rev);
    auto it = index_.find(key);
    if (it == index_.end()) return {};
    const auto& refs = it->second;
    auto end = std::upper_bound(refs.begin(), refs.end(), rev,
                                [](Number n, Revision r) { return n < r.first; });
    if (end == refs.begin()) return {};
    const auto& c = log_.at(*std::prev(end));
    if (!c.value) return {};
    return c;
  }

  std::vector<Change> range(const std::string& first, const std::string& end,
                            Number rev = 0) const {
    check(rev ? rev : head_);
    std::vector<Change> out;
    for (auto i = index_.lower_bound(first); i != index_.end() && i->first < end; ++i)
      if (auto c = get(i->first, rev)) out.push_back(*c);
    return out;
  }

  // Bounded historical watch, inclusive start. Preserve transaction batches.
  std::map<Number, std::vector<Change>> watch(Number from) const {
    if (from && from < floor_) throw Compacted{};
    std::map<Number, std::vector<Change>> out;
    if (from)
      for (auto it = log_.lower_bound({from, 0}); it != log_.end(); ++it)
        out[it->first.first].push_back(it->second);
    return out;
  }

  void commit(const std::vector<Write>& writes) {
    std::set<std::string> touched;
    std::vector<Change> staged;
    for (const auto& w : writes) {
      if (w.key.empty() || !touched.insert(w.key).second ||
          (w.lease && (!w.value || !leases_.contains(w.lease))))
        throw std::invalid_argument("invalid mutation");
      auto old = get(w.key);
      if (!w.value && !old) continue;
      staged.push_back({w, old ? old->created : head_ + 1, head_ + 1,
                        w.value ? (old ? old->version + 1 : 1) : 0});
    }
    if (staged.empty()) return;
    Revision rev{++head_, 0};
    for (auto& c : staged) {
      if (auto old = get(c.key, head_ - 1); old && old->lease)
        leases_.at(old->lease).keys.erase(c.key);
      if (c.lease) leases_.at(c.lease).keys.insert(c.key);
      index_[c.key].push_back(rev);
      log_.emplace(rev, std::move(c));
      ++rev.second;
    }
  }

  bool txn(const std::string& key, Number version, const std::vector<Write>& yes,
           const std::vector<Write>& no = {}) {
    auto c = get(key);
    bool matched = (c ? c->version : 0) == version;
    commit(matched ? yes : no);
    return matched;
  }

  void compact(Number floor) {
    check(floor);
    if (floor <= floor_) throw Compacted{};
    floor_ = floor;
    for (auto it = index_.begin(); it != index_.end();) {
      auto& refs = it->second;
      auto keep = std::lower_bound(refs.begin(), refs.end(), Revision{floor, 0});
      // Keep a live baseline only when no change at the floor replaces it.
      if (keep != refs.begin() && (keep == refs.end() || keep->first > floor) &&
          log_.at(*std::prev(keep)).value) --keep;
      for (auto r = refs.begin(); r != keep; ++r) log_.erase(*r);
      refs.erase(refs.begin(), keep);
      if (refs.empty()) it = index_.erase(it);
      else ++it;
    }
  }

  Expiry grant(Number id, Tick ttl, Tick now) {
    if (!id || ttl <= Tick::zero() || leases_.contains(id))
      throw std::invalid_argument("invalid grant");
    leases_.emplace(id, Lease{ttl, {}, {}});
    return renew(id, now);
  }

  Expiry renew(Number id, Tick now) {
    auto& lease = leases_.at(id);
    lease.expiry = {id, ++generation_, now + lease.ttl};
    return lease.expiry;
  }

  bool revoke(Number id) {
    auto it = leases_.find(id);
    if (it == leases_.end()) return false;
    std::vector<Write> deletes;
    for (const auto& key : it->second.keys) deletes.push_back({key, std::nullopt});
    commit(deletes);
    leases_.erase(it);
    return true;
  }

  bool expire(Expiry token, Tick now) {
    auto it = leases_.find(token.lease);
    return it != leases_.end() && it->second.expiry.generation == token.generation &&
           now >= it->second.expiry.due && revoke(token.lease);
  }
};
}  // namespace dst
