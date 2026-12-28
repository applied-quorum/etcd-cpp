#include <etcd/result.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

using etcd::Error;
using etcd::Outcome;
using etcd::Result;
using etcd::errc;

using Owned = std::unique_ptr<int>;
static_assert(!std::is_copy_constructible_v<Result<Owned>>);
static_assert(std::is_nothrow_move_constructible_v<Result<Owned>>);
static_assert(std::is_copy_constructible_v<Result<int>>);
static_assert(!std::is_assignable_v<Result<int>&, Result<int>>);
static_assert(std::is_same_v<decltype(std::declval<const Result<int>&>().value()), const int&>);
static_assert(std::is_same_v<decltype(std::declval<Result<int>&&>().value()), int&&>);

int main() {
  const Result<int> n(6);
  if (!n || n.value_or(0) != 6) return 1;
  auto doubled = n.transform([](int i) { return i * 2; });
  auto text = doubled.and_then([](int& i) { return Result<std::string>(std::to_string(++i)); });
  if (text.value() != "13" || doubled.value() != 13) return 2;

  auto moved = Result<Owned>(std::make_unique<int>(5))
      .transform([add = std::make_unique<int>(3)](Owned p) {
        *p += *add;
        return p;
      })
      .and_then([](Owned p) { return Result<Owned>(std::move(p)); });
  if (*std::move(moved).value_or(nullptr) != 8) return 3;

  for (auto reason : {errc::invalid_argument, errc::unavailable,
                      errc::deadline_exceeded, errc::cancelled}) {
    auto e = Error::no_effect(reason);
    if (e.code() != reason || e.outcome() != Outcome::NoEffect ||
        e.cause() != e.code() || e.code().message().empty()) return 4;
  }
  const std::error_code timeout = errc::deadline_exceeded;
  const Result<int> lost(Error::unknown(timeout));
  bool ran = false;
  auto skipped = lost.transform([&](int) { ran = true; return 1; })
      .and_then([&](int) { ran = true; return Result<Owned>(nullptr); });
  if (ran || skipped || skipped.error().code() != errc::outcome_unknown ||
      skipped.error().cause() != timeout || skipped.error().outcome() != Outcome::Unknown)
    return 5;
  if (lost.value_or(9) != 9 || *std::move(skipped).value_or(std::make_unique<int>(7)) != 7)
    return 6;
  auto fail = n.and_then([](int) { return Result<int>(Error::unknown(errc::cancelled)); });
  if (fail.has_value() || fail.error().cause() != errc::cancelled) return 7;
  try { lost.value(); return 8; } catch (const std::logic_error&) {}
  try { n.error(); return 9; } catch (const std::logic_error&) {}
  try { Error::no_effect(errc::outcome_unknown); return 10; }
  catch (const std::invalid_argument&) {}
}
