#pragma once

#include <etcd/txn.hpp>
#include <etcd/watch.hpp>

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

  static Client insecure(std::string_view host, int port, std::chrono::milliseconds timeout);

  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;
  Client(Client&&) noexcept;
  Client& operator=(Client&&) noexcept;
  ~Client();

  // Reports local ownership, not server reachability.
  [[nodiscard]] bool is_open() const noexcept;
  void close() noexcept;
  // Streams own their endpoint independently after construction.
  WatchStream watch_stream() const;

  Result<GetResponse> get(std::string_view key,
      GetOptions options = {}) const;
  Result<RangeResponse> get_prefix(std::string_view prefix,
      GetOptions options = {}) const;
  Result<RangeResponse> get_range(std::string_view first, std::string_view last,
      GetOptions options = {}) const;
  Result<PutResponse> put(std::string_view key, std::string_view value,
      PutOptions options = {}) const;

  template <class F>
  Operation async_get(std::string_view key, F&& done) const {
    return async_get(key, GetOptions{}, std::forward<F>(done));
  }
  template <class F>
  Operation async_get(std::string_view key,
      GetOptions options, F&& done) const {
    return start_get(key, options,
        detail::callback<GetResponse>(std::forward<F>(done)));
  }

  template <class F>
  Operation async_get_prefix(std::string_view prefix, F&& done) const {
    return async_get_prefix(prefix, GetOptions{}, std::forward<F>(done));
  }
  template <class F>
  Operation async_get_prefix(std::string_view prefix,
      GetOptions options, F&& done) const {
    return start_get_prefix(prefix, options,
        detail::callback<RangeResponse>(std::forward<F>(done)));
  }

  template <class F>
  Operation async_get_range(std::string_view first, std::string_view last, F&& done) const {
    return async_get_range(first, last, GetOptions{}, std::forward<F>(done));
  }
  template <class F>
  Operation async_get_range(std::string_view first, std::string_view last,
      GetOptions options, F&& done) const {
    return start_get_range(first, last, options,
        detail::callback<RangeResponse>(std::forward<F>(done)));
  }

  template <class F>
  Operation async_put(std::string_view key, std::string_view value, F&& done) const {
    return async_put(key, value, PutOptions{}, std::forward<F>(done));
  }
  template <class F>
  Operation async_put(std::string_view key, std::string_view value,
      PutOptions options, F&& done) const {
    return start_put(key, value, options,
        detail::callback<PutResponse>(std::forward<F>(done)));
  }

  Result<TxnResponse> txn(const Txn& request, TxnOptions options = {}) const;

  template <class F>
  Operation async_txn(const Txn& request, F&& done) const {
    return async_txn(request, TxnOptions{}, std::forward<F>(done));
  }
  template <class F>
  Operation async_txn(const Txn& request, TxnOptions options, F&& done) const {
    return start_txn(request, options,
        detail::callback<TxnResponse>(std::forward<F>(done)));
  }

 private:
  Operation start_txn(const Txn&, TxnOptions,
      std::unique_ptr<detail::Callback<TxnResponse>>) const;
  Operation start_get(std::string_view key,
      GetOptions, std::unique_ptr<detail::Callback<GetResponse>>) const;
  Operation start_get_prefix(std::string_view prefix,
      GetOptions, std::unique_ptr<detail::Callback<RangeResponse>>) const;
  Operation start_get_range(std::string_view first, std::string_view last,
      GetOptions, std::unique_ptr<detail::Callback<RangeResponse>>) const;
  Operation start_put(std::string_view key, std::string_view value,
      PutOptions, std::unique_ptr<detail::Callback<PutResponse>>) const;
  struct Impl;
  explicit Client(std::unique_ptr<Impl>) noexcept;
  std::unique_ptr<Impl> impl_;
};

}  // namespace etcd
