#pragma once

#include <functional>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace etcd {

enum class errc {
  invalid_argument = 1,
  cancelled,
  deadline_exceeded,
  unavailable,
  outcome_unknown,
  permission_denied,
  unauthenticated,
  out_of_range,
  resource_exhausted,
  not_found,
  rpc_error,
  closed
};

std::error_code make_error_code(errc code) noexcept;

}  // namespace etcd

namespace std {
template <>
struct is_error_code_enum<etcd::errc> : true_type {};
}  // namespace std

namespace etcd {

enum class Outcome { NoEffect, Unknown };

class Error {
 public:
  // Use only when the operation is known to have had no effect.
  static Error no_effect(errc reason);
  static Error unknown(std::error_code cause) noexcept {
    return Error(errc::outcome_unknown, cause);
  }

  std::error_code code() const noexcept { return make_error_code(code_); }
  std::error_code cause() const noexcept { return cause_; }
  Outcome outcome() const noexcept {
    return code_ == errc::outcome_unknown ? Outcome::Unknown : Outcome::NoEffect;
  }

 private:
  Error(errc code, std::error_code cause) noexcept : code_(code), cause_(cause) {}
  errc code_;
  std::error_code cause_;
};

template <class T> class Result;

namespace detail {
template <class> struct is_result : std::false_type {};
template <class U> struct is_result<Result<U>> : std::true_type {};
[[noreturn]] void bad_result_access();
}

template <class T>
class [[nodiscard]] Result {
  static_assert(std::is_object_v<T> && !std::is_array_v<T> &&
                !std::is_same_v<std::remove_cv_t<T>, Error>,
                "Result requires an object payload distinct from Error");

 public:
  explicit Result(T value) : data_(std::in_place_index<0>, std::move(value)) {}
  explicit Result(Error error) noexcept : data_(std::in_place_index<1>, error) {}

  // Never change alternatives in place. A throwing payload constructor
  // must not leave an existing result valueless.
  Result(const Result&) = default;
  Result(Result&&) = default;
  Result& operator=(const Result&) = delete;
  Result& operator=(Result&&) = delete;

  bool has_value() const noexcept { return data_.index() == 0; }
  explicit operator bool() const noexcept { return has_value(); }

  T& value() & { return checked<0>(data_); }
  const T& value() const & { return checked<0>(data_); }
  T&& value() && { return std::move(checked<0>(data_)); }
  const T&& value() const && { return std::move(checked<0>(data_)); }
  Error error() const { return checked<1>(data_); }

  template <class U>
  T value_or(U&& fallback) const & {
    return has_value() ? value() : T(std::forward<U>(fallback));
  }
  template <class U>
  T value_or(U&& fallback) && {
    return has_value() ? std::move(*this).value() : T(std::forward<U>(fallback));
  }

  template <class F>
  auto transform(F&& f) & { return map(*this, std::forward<F>(f)); }
  template <class F>
  auto transform(F&& f) const & { return map(*this, std::forward<F>(f)); }
  template <class F>
  auto transform(F&& f) && { return map(std::move(*this), std::forward<F>(f)); }

  template <class F>
  auto and_then(F&& f) & { return bind(*this, std::forward<F>(f)); }
  template <class F>
  auto and_then(F&& f) const & { return bind(*this, std::forward<F>(f)); }
  template <class F>
  auto and_then(F&& f) && { return bind(std::move(*this), std::forward<F>(f)); }

 private:
  template <std::size_t I, class V>
  static auto& checked(V& data) {
    if (auto* p = std::get_if<I>(&data)) return *p;
    detail::bad_result_access();
  }

  template <class Self, class F>
  static auto map(Self&& self, F&& f) {
    using U = std::invoke_result_t<F, decltype(std::forward<Self>(self).value())>;
    using R = Result<std::remove_cv_t<U>>;
    if (!self) return R(self.error());
    return R(std::invoke(std::forward<F>(f), std::forward<Self>(self).value()));
  }

  template <class Self, class F>
  static auto bind(Self&& self, F&& f) {
    using R = std::invoke_result_t<F, decltype(std::forward<Self>(self).value())>;
    static_assert(detail::is_result<R>::value, "and_then must return a Result");
    if (!self) return R(self.error());
    return std::invoke(std::forward<F>(f), std::forward<Self>(self).value());
  }

  std::variant<T, Error> data_;
};

}  // namespace etcd
