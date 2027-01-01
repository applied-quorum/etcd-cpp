#include <etcd/client.hpp>

#include "channel.hpp"
#include "etcd_kv.grpc.pb.h"
#include "operation.hpp"
#include "txn_codec.hpp"

#include <grpcpp/channel.h>
#include <grpcpp/support/channel_arguments.h>

#include <grpcpp/create_channel.h>
#include <grpcpp/security/credentials.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace etcd {
namespace {
bool valid_host(std::string_view host) {
  if (host.empty() || host.size() > 253 || host.back() == '.') return false;
  while (!host.empty()) {
    const auto label = host.substr(0, host.find('.'));
    if (label.empty() || label.size() > 63 || label.front() == '-' ||
        label.back() == '-') return false;
    for (char c : label) {
      if (!(('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') ||
            ('0' <= c && c <= '9') || c == '-')) return false;
    }
    if (label.size() == host.size()) break;
    host.remove_prefix(label.size() + 1);
  }
  return true;
}
}  // namespace

std::shared_ptr<grpc::Channel> detail::make_channel(std::string_view host, int port) {
  if (!valid_host(host) || port < 1 || port > 65535)
    throw std::invalid_argument("expected a hostname and port in 1..65535");
  grpc::ChannelArguments arguments;
  arguments.SetInt("grpc.enable_retries", 0);
  auto channel = grpc::CreateCustomChannel(
      "dns:///" + std::string(host) + ":" + std::to_string(port),
      grpc::InsecureChannelCredentials(), arguments);
  if (!channel) throw std::runtime_error("channel creation failed");
  return channel;
}

namespace {
namespace wire = etcdserverpb;
using Stub = wire::KV::Stub;
using Clock = std::chrono::steady_clock;

ResponseHeader header(const wire::ClientHeader& h) {
  return {h.cluster_id(), h.member_id(), h.revision(), h.raft_term()};
}

KeyValue entry(wire::ClientEntry& kv) {
  return {std::move(*kv.mutable_key()), std::move(*kv.mutable_value()),
          kv.create_revision(), kv.mod_revision(), kv.version(), kv.lease()};
}

}  // namespace

// Carry through trailing 0xff bytes. A single NUL is etcd's open end.
std::string detail::prefix_end(std::string_view key) {
  std::string end(key);
  while (!end.empty() && static_cast<unsigned char>(end.back()) == 0xff)
    end.pop_back();
  if (end.empty()) return std::string(1, '\0');
  end.back() = static_cast<char>(static_cast<unsigned char>(end.back()) + 1);
  return end;
}

namespace {
template <class T>
class Call final : public detail::OperationState {
  static constexpr bool write = std::is_same_v<T, PutResponse>;
  static constexpr bool transaction = std::is_same_v<T, TxnResponse>;
  using Request = std::conditional_t<transaction, wire::ClientTxn,
      std::conditional_t<write, wire::ClientWrite, wire::ClientRange>>;
  using Reply = std::conditional_t<transaction, wire::ClientTxnReply,
      std::conditional_t<write, wire::ClientWritten, wire::ClientRows>>;

 public:
  Call(Deadline deadline, std::shared_ptr<Stub> stub,
       std::unique_ptr<detail::Callback<T>> done, bool mutation = write)
      : OperationState(deadline, mutation), mutation_(mutation),
         stub_(std::move(stub)), done_(std::move(done)) {}

  Request request;

  void start(const std::shared_ptr<detail::Group>& group, bool valid) {
    std::optional<errc> rejection;
    if (!stub_) rejection = errc::closed;
    else if (!valid) rejection = errc::invalid_argument;

    // Hold the context and both buffers through final transport completion,
    // even if the blocking waiter or the async callback has already returned.
    std::function<void(grpc::Status)> complete =
        [self = std::static_pointer_cast<Call>(shared_from_this())](grpc::Status status) {
          self->finish(status);
        };
    if (done_) reserve(group);
    if (!begin(rejection)) return;
    if constexpr (transaction)
      stub_->async()->Txn(&context_, &request, &reply_, std::move(complete));
    else if constexpr (write)
      stub_->async()->Put(&context_, &request, &reply_, std::move(complete));
    else
      stub_->async()->Range(&context_, &request, &reply_, std::move(complete));
  }

  Result<T> receive() {
    wait();
    return consume();
  }

 private:
  Result<T> malformed() const {
    return Result<T>(mutation_ ? Error::unknown(errc::rpc_error)
                               : Error::no_effect(errc::rpc_error));
  }

  Result<T> consume() {
    if (error_) return Result<T>(*error_);
    if (!reply_.has_header()) return malformed();
    T response{};
    response.header = header(reply_.header());
    if constexpr (transaction) {
      response.succeeded = reply_.succeeded();
      const auto& branch = response.succeeded ? request.success() : request.failure();
      if (branch.size() != reply_.responses_size()) return malformed();
      response.responses.reserve(branch.size());
      for (int i = 0; i < branch.size(); ++i) {
        const auto& op = branch.Get(i);
        auto* part = reply_.mutable_responses(i);
        if (op.has_range() && part->has_range()) {
          auto* rows = part->mutable_range();
          if (rows->more() || rows->kvs_size() > 1) return malformed();
          GetResponse read{response.header, {}};
          if (rows->kvs_size()) {
            if (rows->kvs(0).key() != op.range().key()) return malformed();
            read.kv = entry(*rows->mutable_kvs(0));
          }
          response.responses.emplace_back(std::move(read));
        } else if (op.has_put() && part->has_put()) {
          response.responses.emplace_back(PutResponse{response.header, {}});
        } else {
          return malformed();
        }
      }
    } else if constexpr (write) {
      if (reply_.has_prev_kv()) response.prev_kv = entry(*reply_.mutable_prev_kv());
    } else if constexpr (std::is_same_v<T, GetResponse>) {
      if (reply_.more() || reply_.kvs_size() > 1)
        return Result<T>(Error::no_effect(errc::rpc_error));
      if (reply_.kvs_size()) response.kv = entry(*reply_.mutable_kvs(0));
    } else {
      if (reply_.more()) return Result<T>(Error::no_effect(errc::resource_exhausted));
      response.kvs.reserve(reply_.kvs_size());
      for (auto& row : *reply_.mutable_kvs()) response.kvs.push_back(entry(row));
    }
    return Result<T>(std::move(response));
  }

  void invoke() override {
    auto callback = std::move(done_);
    try {
      callback->invoke(consume());
    } catch (...) {
      // User exceptions cannot unwind the shared delivery worker.
    }
  }

  bool mutation_;
  std::shared_ptr<Stub> stub_;
  Reply reply_;
  std::unique_ptr<detail::Callback<T>> done_;
};

enum class Selection { single, prefix, range };

struct Endpoint {
  std::shared_ptr<Stub> stub;
  std::chrono::milliseconds timeout;
  std::shared_ptr<detail::Group> group = std::make_shared<detail::Group>();
};

template <class T, class Options>
auto launch(const Endpoint* endpoint, std::string_view key, std::string_view extra,
            const Options& options, Selection selection,
            std::unique_ptr<detail::Callback<T>> callback = {}) {
  auto timeout = endpoint ? endpoint->timeout : std::chrono::seconds(5);
  auto deadline = options.until.value_or(Clock::now() + timeout);
  auto call = std::make_shared<Call<T>>(deadline, endpoint ? endpoint->stub : nullptr,
                                        std::move(callback));
  auto& request = call->request;
  if (!key.empty()) request.set_key(key.data(), key.size());
  bool valid = true;
  if constexpr (std::is_same_v<T, PutResponse>) {
    if (!extra.empty()) request.set_value(extra.data(), extra.size());
    request.set_prev_kv(options.previous);
    request.set_lease(options.lease);
  } else {
    valid = options.revision >= 0;
    request.set_revision(options.revision);
    if (selection == Selection::prefix) request.set_range_end(detail::prefix_end(key));
    if (selection == Selection::range) {
      valid = valid && key < extra;
      if (valid) request.set_range_end(extra.data(), extra.size());
    }
  }
  call->start(endpoint ? endpoint->group : std::make_shared<detail::Group>(), valid && !key.empty());
  return call;
}

auto launch_txn(const Endpoint* endpoint, const Txn& txn, std::optional<Deadline> until,
                std::unique_ptr<detail::Callback<TxnResponse>> callback = {}) {
  auto timeout = endpoint ? endpoint->timeout : std::chrono::seconds(5);
  auto deadline = until.value_or(Clock::now() + timeout);
  auto call = std::make_shared<Call<TxnResponse>>(deadline, endpoint ? endpoint->stub : nullptr,
                                                  std::move(callback), txn.may_write());
  bool valid = detail::TxnCodec::encode(txn, call->request);
  call->start(endpoint ? endpoint->group : std::make_shared<detail::Group>(), valid);
  return call;
}

struct Read {
  std::optional<Deadline> until;
  std::int64_t revision;
};
struct Write {
  std::optional<Deadline> until;
  std::int64_t lease;
  bool previous;
};
}  // namespace

struct Client::Impl : Endpoint {
  Impl(std::shared_ptr<grpc::Channel> channel, std::chrono::milliseconds timeout)
      : Endpoint{wire::KV::NewStub(channel), timeout}, transport(std::move(channel)) {}
  std::shared_ptr<grpc::Channel> transport;
  ~Impl() { group->cancel_all(); }
};

Client Client::insecure(std::string_view host, int port) {
  return insecure(host, port, std::chrono::seconds(5));
}

Client Client::insecure(std::string_view host, int port, std::chrono::milliseconds timeout) {
  if (timeout.count() <= 0 || timeout > std::chrono::hours(24 * 365))
    throw std::invalid_argument("default timeout must be positive and at most 365 days");
  return Client(std::make_unique<Impl>(detail::make_channel(host, port), timeout));
}

Client::Client(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Client::Client(Client&&) noexcept = default;
Client& Client::operator=(Client&& other) noexcept {
  if (this != &other) impl_ = std::move(other.impl_);
  return *this;
}
Client::~Client() = default;
bool Client::is_open() const noexcept { return static_cast<bool>(impl_); }
void Client::close() noexcept { impl_.reset(); }
WatchStream Client::watch_stream() const {
  if (!impl_) throw std::system_error(errc::closed);
  return detail::WatchFactory::make(impl_->transport);
}

Result<GetResponse> Client::get(std::string_view key,
    GetOptions o) const {
  return launch<GetResponse>(impl_.get(), key, {},
      Read{o.deadline_, o.revision_}, Selection::single)->receive();
}

Operation Client::start_get(std::string_view key,
    GetOptions o, std::unique_ptr<detail::Callback<GetResponse>> done) const {
  return Operation(launch<GetResponse>(impl_.get(), key, {},
      Read{o.deadline_, o.revision_}, Selection::single, std::move(done)));
}

Result<RangeResponse> Client::get_prefix(std::string_view prefix,
    GetOptions o) const {
  return launch<RangeResponse>(impl_.get(), prefix, {},
      Read{o.deadline_, o.revision_}, Selection::prefix)->receive();
}

Operation Client::start_get_prefix(std::string_view prefix,
    GetOptions o, std::unique_ptr<detail::Callback<RangeResponse>> done) const {
  return Operation(launch<RangeResponse>(impl_.get(), prefix, {},
      Read{o.deadline_, o.revision_}, Selection::prefix, std::move(done)));
}

Result<RangeResponse> Client::get_range(std::string_view first, std::string_view last,
    GetOptions o) const {
  return launch<RangeResponse>(impl_.get(), first, last,
      Read{o.deadline_, o.revision_}, Selection::range)->receive();
}

Operation Client::start_get_range(std::string_view first, std::string_view last,
    GetOptions o, std::unique_ptr<detail::Callback<RangeResponse>> done) const {
  return Operation(launch<RangeResponse>(impl_.get(), first, last,
      Read{o.deadline_, o.revision_}, Selection::range, std::move(done)));
}

Result<PutResponse> Client::put(std::string_view key, std::string_view value,
    PutOptions o) const {
  return launch<PutResponse>(impl_.get(), key, value,
      Write{o.deadline_, o.lease_, o.previous_}, Selection::single)->receive();
}

Operation Client::start_put(std::string_view key, std::string_view value,
    PutOptions o, std::unique_ptr<detail::Callback<PutResponse>> done) const {
  return Operation(launch<PutResponse>(impl_.get(), key, value,
      Write{o.deadline_, o.lease_, o.previous_}, Selection::single, std::move(done)));
}

Result<TxnResponse> Client::txn(const Txn& request, TxnOptions options) const {
  return launch_txn(impl_.get(), request, options.deadline_)->receive();
}

Operation Client::start_txn(const Txn& request, TxnOptions options,
    std::unique_ptr<detail::Callback<TxnResponse>> done) const {
  return Operation(launch_txn(impl_.get(), request, options.deadline_, std::move(done)));
}

}  // namespace etcd
