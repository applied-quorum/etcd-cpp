#include <etcd/result.hpp>

#include <stdexcept>
#include <string>

namespace etcd {
namespace {
class Category final : public std::error_category {
 public:
  const char* name() const noexcept override { return "etcd"; }
  std::string message(int code) const override {
    switch (static_cast<errc>(code)) {
      case errc::invalid_argument: return "invalid argument";
      case errc::cancelled: return "operation cancelled";
      case errc::deadline_exceeded: return "deadline exceeded";
      case errc::unavailable: return "service unavailable";
      case errc::outcome_unknown: return "mutation outcome unknown";
    }
    return "unrecognized etcd error";
  }
};
}  // namespace

std::error_code make_error_code(errc code) noexcept {
  static const Category category;
  return {static_cast<int>(code), category};
}

Error Error::no_effect(errc reason) {
  if (reason == errc::outcome_unknown || static_cast<int>(reason) == 0)
    throw std::invalid_argument("expected a definite failure");
  return Error(reason, make_error_code(reason));
}

void detail::bad_result_access() {
  throw std::logic_error("wrong etcd result alternative");
}

}  // namespace etcd
