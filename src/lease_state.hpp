#pragma once

#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>

namespace etcd::detail {

// Serialized by one owner. Sample monotonic time at dispatch, never when
// queueing a callback. The transport supplies conservative absolute cutoffs
// based on request send time, server TTL and a safety margin.
class LeaseState final {
 public:
  using Time = std::chrono::steady_clock::time_point;
  using Epoch = std::uint64_t;
  enum class Status { idle, healthy, suspect, unsafe, lost };
  struct Refresh {
    Epoch epoch;
    std::uint64_t sequence;
  };

  LeaseState() = default;
  LeaseState(const LeaseState&) = delete;
  LeaseState& operator=(const LeaseState&) = delete;

  // Only a confirmed grant can start a generation. Never reuse a token,
  // even when etcd assigns the same numeric lease ID again.
  std::optional<Epoch> acquire(Time now, Time cutoff) noexcept {
    if (active(now) || cutoff <= now || epoch_ == max_id) return std::nullopt;
    cutoff_ = cutoff;
    status_ = Status::healthy;
    sequence_ = 0;
    return ++epoch_;
  }

  // Check immediately before admitting dependent work, even if the owner
  // has not yet processed its timer. This is not a remote fencing token.
  Status status(Time now) noexcept {
    if ((status_ == Status::healthy || status_ == Status::suspect) && now >= cutoff_)
      finish(Status::unsafe);
    return status_;
  }

  std::optional<Refresh> begin(Epoch epoch, Time now) noexcept {
    if (!active(now) || epoch != epoch_ || pending_ || sequence_ == max_id)
      return std::nullopt;
    pending_ = true;
    return Refresh{epoch_, ++sequence_};
  }

  void suspect(Epoch epoch, Time now) noexcept {
    if (active(now) && epoch == epoch_) status_ = Status::suspect;
  }

  // Retire a failed attempt before issuing another on a replacement stream.
  void failed(Refresh request, Time now) noexcept {
    if (!matches(request, now)) return;
    pending_ = false;
    status_ = Status::suspect;
  }

  // A valid response must beat both the previous and proposed deadlines.
  bool renewed(Refresh request, Time now, Time cutoff) noexcept {
    if (!matches(request, now)) return false;
    pending_ = false;
    if (cutoff <= now) {
      status_ = Status::suspect;
      return false;
    }
    cutoff_ = cutoff;
    status_ = Status::healthy;
    return true;
  }

  // Definitive expiry or revocation, distinct from a local timeout.
  void lost(Epoch epoch) noexcept {
    if (epoch != 0 && epoch == epoch_) finish(Status::lost);
  }

 private:
  static constexpr auto max_id = std::numeric_limits<std::uint64_t>::max();

  bool active(Time now) noexcept {
    const auto s = status(now);
    return s == Status::healthy || s == Status::suspect;
  }

  bool matches(Refresh request, Time now) noexcept {
    return active(now) && pending_ && request.epoch == epoch_ &&
           request.sequence == sequence_;
  }

  void finish(Status status) noexcept {
    pending_ = false;
    status_ = status;
  }

  Time cutoff_{};
  Epoch epoch_ = 0;
  std::uint64_t sequence_ = 0;
  Status status_ = Status::idle;
  bool pending_ = false;
};

}  // namespace etcd::detail
