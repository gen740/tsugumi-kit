#include "adapter.hh"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace tsugumi::abi {

auto ArtifactUnavailable(const uint8_t* id) -> std::string {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string uuid;
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) uuid += '-';
    uuid += kDigits[id[i] >> 4];
    uuid += kDigits[id[i] & 15];
  }
  return "artifact " + uuid +
         " is not available: it was not kept after its run, was deleted, or "
         "is not in this project";
}

namespace {

using Tsugumi::Card::CardFailureT;
using Tsugumi::Card::CardResult;
using Tsugumi::Card::CardResultT;

struct ViewEffects {
  tsugumi_effects effects{};
  void* host = nullptr;
};

// A deadline or cancellation query may block while another thread sends.
ViewEffects view_effects;
std::mutex display_mutex;
std::mutex effects_mutex;
const tsugumi_call* active_call = nullptr;

class CallEffects {
 public:
  explicit CallEffects(const tsugumi_call& call) {
    if (call.effects) {
      const std::lock_guard lock(display_mutex);
      view_effects = {*call.effects, call.host};
    }
    const std::lock_guard lock(effects_mutex);
    active_call = &call;
  }

  ~CallEffects() {
    const std::lock_guard lock(effects_mutex);
    active_call = nullptr;
  }

  CallEffects(const CallEffects&) = delete;
  auto operator=(const CallEffects&) -> CallEffects& = delete;
};

auto FailureResult(FailureKind kind, const char* message) -> CardResultT {
  CardResultT result;
  result.failure = std::make_unique<CardFailureT>();
  result.failure->kind = kind;
  result.failure->message = message;
  return result;
}

template <class Body>
auto Run(Body body) -> CardResultT {
  try {
    body();
    return {};
  } catch (const Failure& error) {
    const bool valid_kind = error.kind != FailureKind::unspecified &&
                            *Tsugumi::Data::EnumNameFailureKind(error.kind);
    auto result = FailureResult(
        valid_kind ? error.kind : FailureKind::worker_failed, error.what());
    if (!valid_kind) {
      result.failure->message =
          "Invalid FailureKind " +
          std::to_string(static_cast<uint16_t>(error.kind)) + ": " +
          result.failure->message;
    }
    const std::filesystem::path path(error.location.file_name());
    const auto relative = path.lexically_normal();
    if (!relative.empty() && relative.is_relative() && relative != "." &&
        *relative.begin() != "..") {
      result.failure->source = relative.generic_string();
      result.failure->line = error.location.line();
    }
    result.failure->cell = error.cell;
    return result;
  } catch (const std::exception& error) {
    return FailureResult(FailureKind::worker_failed, error.what());
  } catch (...) {
    return FailureResult(FailureKind::worker_failed,
                         "Card threw a non-standard exception");
  }
}

template <class Body>
auto InvokeBody(const tsugumi_call* call, tsugumi_bytes* result,
                Body body) noexcept -> int {
  // A different ABI may provide only the leading version at this address.
  if (!call || !result) return 1;
  uint32_t version;
  std::memcpy(&version, call, sizeof(version));
  if (version != TSUGUMI_ABI_VERSION) return 1;
  *result = {};
  if (!call->effects || !call->effects->result_alloc) return 1;
  try {
    const CallEffects effects(*call);
    flatbuffers::FlatBufferBuilder builder;
    tsugumi_bytes bytes{};
    const auto failure = Run([&] { bytes = body(*call, builder); });
    if (failure.failure) {
      builder.Clear();
      builder.Finish(CardResult::Pack(builder, &failure));
      bytes = {builder.GetBufferPointer(), builder.GetSize()};
    }
    if (!bytes.data || !bytes.size) return 1;
    auto* destination = call->effects->result_alloc(call->host, bytes.size);
    if (!destination) return 1;
    std::memcpy(destination, bytes.data, bytes.size);
    *result = {destination, bytes.size};
    return 0;
  } catch (...) {
    return 1;
  }
}

}  // namespace

auto GetViewEffects() -> ViewEffects {
  const std::lock_guard lock(display_mutex);
  return view_effects;
}

auto SendDisplay(const tsugumi_view_session& session, tsugumi_bytes bytes)
    -> int {
  constexpr auto kHeader = 5 * sizeof(uint32_t);
  constexpr auto kPayload = TSUGUMI_MESSAGE_MAX - kHeader;
  constexpr uint32_t kMagic = 0x4d475354;
  const auto [effects, host] = GetViewEffects();
  if (!effects.send) return -1;
  const size_t count = bytes.size ? 1 + (bytes.size - 1) / kPayload : 1;
  if (count > std::numeric_limits<uint32_t>::max()) return -1;
  std::vector<uint8_t> chunk(kHeader + std::min(bytes.size, kPayload));
  flatbuffers::WriteScalar(chunk.data(), kMagic);
  // Several processes can send multipart values to the same session.
  if (count > 1) arc4random_buf(chunk.data() + 4, 8);
  flatbuffers::WriteScalar(chunk.data() + 16, static_cast<uint32_t>(count));
  for (size_t index = 0; index < count; ++index) {
    const size_t offset = index * kPayload;
    const size_t size = std::min(bytes.size - offset, kPayload);
    flatbuffers::WriteScalar(chunk.data() + 12, static_cast<uint32_t>(index));
    if (size) std::memcpy(chunk.data() + kHeader, bytes.data + offset, size);
    const int status =
        effects.send(host, &session, chunk.data(), kHeader + size);
    if (status != 0) return status;
  }
  return 0;
}

ResultBuffer::ResultBuffer(size_t size)
    : data_(static_cast<uint8_t*>(std::malloc(size)), std::free), size_(size) {
  if (!data_) throw std::bad_alloc();
}

ResultBuffer::ResultBuffer(tsugumi_bytes bytes) : ResultBuffer(bytes.size) {
  if (bytes.size) std::memcpy(data(), bytes.data, bytes.size);
}

auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            CardBody body) noexcept -> int {
  const auto build = [body](const tsugumi_call& invocation,
                            flatbuffers::FlatBufferBuilder& builder) {
    const auto value = body(invocation);
    builder.Finish(CardResult::Pack(builder, &value));
    return tsugumi_bytes{builder.GetBufferPointer(), builder.GetSize()};
  };
  return InvokeBody(call, result, build);
}

auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            WireBody body) noexcept -> int {
  const auto build = [body](const tsugumi_call& invocation,
                            flatbuffers::FlatBufferBuilder& builder) {
    body(invocation, builder);
    return tsugumi_bytes{builder.GetBufferPointer(), builder.GetSize()};
  };
  return InvokeBody(call, result, build);
}

auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            SerializedBody body) noexcept -> int {
  ResultBuffer staging;
  const auto build = [&](const tsugumi_call& invocation,
                         flatbuffers::FlatBufferBuilder&) {
    staging = body(invocation);
    return staging.bytes();
  };
  return InvokeBody(call, result, build);
}

Buffer::Buffer(tsugumi_bytes bytes, bool align) : size_(bytes.size) {
  if (!bytes.data || size_ < FLATBUFFERS_MIN_BUFFER_SIZE ||
      size_ >= FLATBUFFERS_MAX_BUFFER_SIZE) {
    return;
  }
  data_ = bytes.data;
  if (align && needs_alignment()) {
    aligned_.resize((size_ + sizeof(Block) - 1) / sizeof(Block));
    std::memcpy(aligned_.data(), data_, size_);
    data_ = reinterpret_cast<const uint8_t*>(aligned_.data());
  }
}

auto Reject(FailureKind kind, const std::string& message) -> void {
  throw Failure(kind, message, {});
}

Input::Input(const tsugumi_call& call) {
  if (call.input_count != 0 && !call.inputs) {
    Reject(FailureKind::input_invalid, "Missing input array");
  }
  for (size_t i = 0; i < call.input_count; ++i) {
    const auto& input = call.inputs[i];
    if (!input.name) Reject(FailureKind::input_invalid, "Missing input name");
    if (input.bytes.size != 0 && !input.bytes.data) {
      Reject(FailureKind::input_invalid,
             "Missing bytes for " + std::string(input.name));
    }
    const Port port{
        input.schema ? std::string_view(input.schema) : std::string_view{},
        input.bytes};
    if (call.input_count == 1) {
      single_.emplace(input.name, port);
    } else if (!ports_.emplace(input.name, port).second) {
      Reject(FailureKind::input_invalid,
             "Duplicate input " + std::string(input.name));
    }
  }
}

auto Input::ReadPort(std::string_view name) -> Port {
  if (single_ && single_->first == name) {
    const auto port = single_->second;
    single_.reset();
    return port;
  }
  if (auto node = ports_.extract(name); !node.empty()) return node.mapped();
  Reject(FailureKind::input_missing, "Missing input " + std::string(name));
}

auto CheckSchema(const Input::Port& port, std::string_view schema,
                 std::string_view name) -> void {
  if (port.schema.data() != nullptr && port.schema != schema) {
    Reject(FailureKind::input_invalid,
           "Unknown schema for " + std::string(name));
  }
}

auto Input::CheckConsumed() const -> void {
  if (single_ || !ports_.empty()) {
    Reject(FailureKind::input_invalid, "Unknown input port");
  }
}

}  // namespace tsugumi::abi

namespace card {

using tsugumi::abi::active_call;
using tsugumi::abi::effects_mutex;

auto cancelled() -> bool {
  const std::lock_guard lock(effects_mutex);
  return !active_call || !active_call->effects ||
         !active_call->effects->cancelled ||
         active_call->effects->cancelled(active_call->host) != 0;
}

auto remaining_ms() -> int64_t {
  const std::lock_guard lock(effects_mutex);
  return active_call && active_call->effects &&
                 active_call->effects->remaining_ms
             ? active_call->effects->remaining_ms(active_call->host)
             : 0;
}

}  // namespace card

namespace card::display {

auto view_open(std::string_view view, uint32_t mode, uint32_t flags,
               uint32_t width, uint32_t height, float x, float y)
    -> OpenedView {
  if (view.find('\0') != std::string_view::npos)
    throw std::invalid_argument("View names cannot contain a NUL byte");
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  OpenedView opened{};
  const tsugumi_view_options options{mode, flags, width, height, x, y};
  if (!effects.view_open ||
      effects.view_open(host, std::string(view).c_str(), &options,
                        &opened.route, &opened.session) != 0) {
    throw std::runtime_error("The host could not open the view");
  }
  return opened;
}

auto view_close(const tsugumi_view_session& session) -> void {
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  if (!effects.view_close || effects.view_close(host, &session) != 0)
    throw std::runtime_error("The host could not close the view");
}

auto route_register(const tsugumi_view_session& session) -> tsugumi_route {
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  tsugumi_route route{};
  const int status =
      effects.route_register ? effects.route_register(host, &session, &route) : -1;
  if (status == TSUGUMI_VIEW_WINDOW_CLOSED) throw WindowClosed();
  if (status != 0)
    throw std::runtime_error("The host could not register the route");
  return route;
}

auto route_unregister(const tsugumi_route& route) -> void {
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  if (!effects.route_unregister || effects.route_unregister(host, &route) != 0)
    throw std::runtime_error("The host could not unregister the route");
}

auto send_raw(const tsugumi_view_session& session,
              std::span<const uint8_t> bytes) -> int {
  if (bytes.size() > TSUGUMI_MESSAGE_MAX) return -1;
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  return effects.send ? effects.send(host, &session, bytes.data(), bytes.size())
                      : -1;
}

auto send(const tsugumi_view_session& session, std::span<const uint8_t> bytes)
    -> int {
  return send_raw(session, bytes);
}

auto recv(int64_t timeout_ms) -> Received {
  const auto [effects, host] = tsugumi::abi::GetViewEffects();
  tsugumi_view_event event{};
  const int status = effects.recv ? effects.recv(host, &event, timeout_ms) : -1;
  switch (status) {
    case 0: {
      if (event.kind > 1)
        throw std::runtime_error("The host returned an unknown view event");
      Received result{
          event.kind == 0 ? ReceiveStatus::kMessage : ReceiveStatus::kClose,
          event.route,
          event.session,
          {}};
      if (event.data.size)
        result.bytes.assign(event.data.data, event.data.data + event.data.size);
      return result;
    }
    case 1:
      return {ReceiveStatus::kTimeout, {}, {}, {}};
    case 2:
      return {ReceiveStatus::kCancelled, {}, {}, {}};
    default:
      throw std::runtime_error("The host rejected the view receive");
  }
}

}  // namespace card::display

namespace tsugumi {

auto ArtifactT::dir(bool keep) -> std::pair<ArtifactT, std::filesystem::path> {
  const std::lock_guard lock(abi::effects_mutex);
  const auto* call = abi::active_call;
  tsugumi_artifact_id id{};
  tsugumi_bytes path{};
  const uint32_t flags = keep ? TSUGUMI_ARTIFACT_KEEP : 0;
  if (!call || !call->effects || !call->effects->artifact_create ||
      call->effects->artifact_create(call->host, flags, &id, &path) != 0)
    throw std::runtime_error("The host could not create an Artifact");
  ArtifactT artifact;
  artifact.id = std::make_unique<ArtifactId>(
      flatbuffers::span<const uint8_t, 16>(id.bytes));
  return {std::move(artifact),
          std::filesystem::path(std::string_view(
              reinterpret_cast<const char*>(path.data), path.size))};
}

auto ArtifactT::upload(const std::filesystem::path& source, bool keep)
    -> ArtifactT {
  auto [artifact, path] = dir(keep);
  if (std::filesystem::is_directory(source)) {
    std::filesystem::copy(source, path,
                          std::filesystem::copy_options::recursive);
  } else {
    std::filesystem::copy_file(source, path / source.filename());
  }
  return artifact;
}

auto ArtifactT::open() const -> std::filesystem::path {
  const std::lock_guard lock(abi::effects_mutex);
  const auto* call = abi::active_call;
  tsugumi_artifact_id capability{};
  tsugumi_bytes path{};
  if (id) std::ranges::copy(*id->bytes(), capability.bytes);
  if (!id || !call || !call->effects || !call->effects->artifact_open ||
      call->effects->artifact_open(call->host, &capability, &path) != 0)
    throw std::runtime_error(abi::ArtifactUnavailable(capability.bytes));
  return std::filesystem::path(
      std::string_view(reinterpret_cast<const char*>(path.data), path.size));
}

}  // namespace tsugumi
