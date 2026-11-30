#include "bridge.hh"

#include <lean/lean.h>

#include <cppcodec/base64_rfc4648.hpp>
#include <cstdint>
#include <cstring>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "display.hh"

extern "C" {
lean_object* initialize_Tsugumi_Entry(uint8_t builtin);
lean_object* tsugumi_lean_run(lean_object* input);
}

namespace {

using Base64 = cppcodec::base64_rfc4648;

auto ToStdString(b_lean_obj_arg s) -> std::string {
  return std::string(lean_string_cstr(s), lean_string_size(s) - 1);
}

auto ToLeanString(std::string_view s) -> lean_object* {
  return lean_mk_string_from_bytes(s.data(), s.size());
}

auto ToByteArray(const uint8_t* data, size_t size) -> lean_object* {
  lean_object* arr = lean_alloc_sarray(1, size, size);
  if (size > 0) std::memcpy(lean_sarray_cptr(arr), data, size);
  return arr;
}

auto MakePair(lean_object* a, lean_object* b) -> lean_object* {
  lean_object* pair = lean_alloc_ctor(0, 2, 0);
  lean_ctor_set(pair, 0, a);
  lean_ctor_set(pair, 1, b);
  return pair;
}

auto IoError(const std::string& msg) -> lean_object* {
  return lean_io_result_mk_error(lean_mk_io_user_error(ToLeanString(msg)));
}

struct LeanRuntime {
  LeanRuntime() {
    std::call_once(init_once_, [this] {
      try {
        lean_object* res = initialize_Tsugumi_Entry(1);
        if (lean_io_result_is_error(res)) {
          lean_io_result_show_error(res);
          lean_dec_ref(res);
          throw std::runtime_error("Lean initialization failed");
        }
        lean_dec_ref(res);
        lean_init_task_manager();
        lean_io_mark_end_initialization();
      } catch (...) {
        init_error_ = std::current_exception();
      }
    });
    if (init_error_) std::rethrow_exception(init_error_);
  }

  auto Run(const std::string& input) -> std::string {
    lean_object* arg = ToLeanString(input);
    lean_object* res = tsugumi_lean_run(arg);
    if (lean_io_result_is_error(res)) {
      lean_io_result_show_error(res);
      lean_dec_ref(res);
      throw std::runtime_error("Lean Card failed");
    }
    lean_object* val = lean_io_result_get_value(res);
    std::string out = ToStdString(val);
    lean_dec_ref(res);
    return out;
  }

 private:
  std::once_flag init_once_;
  std::exception_ptr init_error_;
};

}  // namespace

extern "C" {

LEAN_EXPORT lean_object* tsugumi_lean_b64_encode(b_lean_obj_arg bytes) {
  const size_t size = lean_sarray_size(bytes);
  const auto encoded = Base64::encode(lean_sarray_cptr(bytes), size);
  return ToLeanString(encoded);
}

LEAN_EXPORT lean_object* tsugumi_lean_b64_decode(b_lean_obj_arg str) {
  try {
    const auto decoded = Base64::decode(ToStdString(str));
    lean_object* res = lean_alloc_ctor(1, 1, 0);
    lean_ctor_set(res, 0, ToByteArray(decoded.data(), decoded.size()));
    return res;
  } catch (const std::exception& err) {
    lean_object* res = lean_alloc_ctor(0, 1, 0);
    lean_ctor_set(res, 0, ToLeanString(err.what()));
    return res;
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_artifact_dir(uint8_t keep) {
  try {
    const auto [artifact, path] = card::Artifact::dir(keep != 0);
    lean_object* id = ToByteArray(artifact.id->bytes()->Data(), 16);
    lean_object* p = ToLeanString(path.string());
    return lean_io_result_mk_ok(MakePair(id, p));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_artifact_upload(b_lean_obj_arg path,
                                                      uint8_t keep) {
  try {
    const auto artifact = card::Artifact::upload(ToStdString(path), keep != 0);
    return lean_io_result_mk_ok(
        ToByteArray(artifact.id->bytes()->Data(), 16));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_artifact_open(b_lean_obj_arg id) {
  try {
    if (lean_sarray_size(id) != 16)
      return IoError("Artifact id must be 16 bytes");
    card::Artifact artifact;
    artifact.id = std::make_unique<tsugumi::ArtifactId>(
        flatbuffers::span<const uint8_t, 16>(lean_sarray_cptr(id), 16));
    return lean_io_result_mk_ok(ToLeanString(artifact.open().string()));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_cancelled() {
  try {
    return lean_io_result_mk_ok(lean_box(card::cancelled() ? 1 : 0));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_remaining_ms() {
  try {
    return lean_io_result_mk_ok(lean_int64_to_int(card::remaining_ms()));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_emit_display(b_lean_obj_arg kind_obj,
                                                   b_lean_obj_arg payload_obj) {
  try {
    const auto kind = ToStdString(kind_obj);
    const auto value = tsugumi::lean::Json::parse(ToStdString(payload_obj));
    uint64_t status = 0;
    if (kind == "text" || kind == "markdown") {
      status = static_cast<uint64_t>(
          tsugumi::display::Emit(kind, {{"text", value.get<std::string>()}}));
    } else if (kind == "table") {
      status = static_cast<uint64_t>(tsugumi::display::Emit(
          kind,
          {{"columns", value.at("columns").get<std::vector<std::string>>()},
           {"rows",
            value.at("rows").get<std::vector<std::vector<std::string>>>()}}));
    } else if (kind == "image") {
      status = static_cast<uint64_t>(card::display::send(card::display::Image{
          value.at("media_type").get<std::string>(),
          value.at("bytes").get<std::vector<uint8_t>>(),
          value.value("alt", std::string{}),
      }));
    } else {
      return IoError("Unknown display type: " + kind);
    }
    return lean_io_result_mk_ok(lean_box_uint64(status));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_view_open(b_lean_obj_arg view_obj,
                                                uint32_t mode, uint32_t flags,
                                                uint32_t width, uint32_t height,
                                                double x, double y) {
  try {
    const auto opened = card::display::view_open(
        ToStdString(view_obj), mode, flags, width, height,
        static_cast<float>(x), static_cast<float>(y));
    lean_object* route = ToByteArray(opened.route.bytes, 16);
    lean_object* session = ToByteArray(opened.session.bytes, 16);
    return lean_io_result_mk_ok(MakePair(route, session));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_view_close(b_lean_obj_arg session_obj) {
  try {
    if (lean_sarray_size(session_obj) != 16)
      return IoError("Session id must be 16 bytes");
    tsugumi_view_session session{};
    std::memcpy(session.bytes, lean_sarray_cptr(session_obj), 16);
    card::display::view_close(session);
    return lean_io_result_mk_ok(lean_box(0));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_route_register(
    b_lean_obj_arg session_obj) {
  try {
    if (lean_sarray_size(session_obj) != 16)
      return IoError("Session id must be 16 bytes");
    tsugumi_view_session session{};
    std::memcpy(session.bytes, lean_sarray_cptr(session_obj), 16);
    const auto route = card::display::route_register(session);
    return lean_io_result_mk_ok(ToByteArray(route.bytes, 16));
  } catch (const card::display::WindowClosed&) {
    return IoError("window closed");
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_route_unregister(
    b_lean_obj_arg route_obj) {
  try {
    if (lean_sarray_size(route_obj) != 16)
      return IoError("Route id must be 16 bytes");
    tsugumi_route route{};
    std::memcpy(route.bytes, lean_sarray_cptr(route_obj), 16);
    card::display::route_unregister(route);
    return lean_io_result_mk_ok(lean_box(0));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_view_send(b_lean_obj_arg session_obj,
                                                b_lean_obj_arg data_obj) {
  try {
    if (lean_sarray_size(session_obj) != 16)
      return IoError("Session id must be 16 bytes");
    tsugumi_view_session session{};
    std::memcpy(session.bytes, lean_sarray_cptr(session_obj), 16);
    const size_t size = lean_sarray_size(data_obj);
    const auto n =
        card::display::send(session, {lean_sarray_cptr(data_obj), size});
    if (n < 0) return IoError("send failed");
    return lean_io_result_mk_ok(lean_box_uint64(static_cast<uint64_t>(n)));
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

LEAN_EXPORT lean_object* tsugumi_lean_view_recv(uint64_t timeout_raw) {
  try {
    const int64_t timeout_ms = static_cast<int64_t>(timeout_raw);
    const auto received = card::display::recv(timeout_ms);
    using card::display::ReceiveStatus;
    uint8_t tag = 0;
    if (received.status == ReceiveStatus::kClose)
      tag = 1;
    else if (received.status == ReceiveStatus::kTimeout)
      tag = 2;
    else if (received.status == ReceiveStatus::kCancelled)
      tag = 3;
    lean_object* route =
        (tag <= 1) ? ToByteArray(received.route.bytes, 16) : ToByteArray(nullptr, 0);
    lean_object* session = (tag <= 1) ? ToByteArray(received.session.bytes, 16)
                                      : ToByteArray(nullptr, 0);
    lean_object* data = ToByteArray(received.bytes.data(), received.bytes.size());
    // Tuple (UInt8 × ByteArray × ByteArray × ByteArray) = Pair(box(tag), Pair(route, Pair(session, data)))
    lean_object* tuple =
        MakePair(lean_box(tag), MakePair(route, MakePair(session, data)));
    return lean_io_result_mk_ok(tuple);
  } catch (const std::exception& err) {
    return IoError(err.what());
  }
}

}  // extern "C"

namespace tsugumi::lean {

auto RunLean(const std::string& input) -> Json {
  static auto* const runtime = new LeanRuntime;
  return Json::parse(runtime->Run(input));
}

auto ReadFailure(const Json& failure) -> Tsugumi::Card::CardResultT {
  using Tsugumi::Data::EnumNameFailureKind;
  using Tsugumi::Data::EnumValuesFailureKind;
  using Tsugumi::Data::FailureKind;

  Tsugumi::Card::CardResultT result;
  result.failure = std::make_unique<Tsugumi::Card::CardFailureT>();
  auto& report = *result.failure;
  const auto kind = failure.at("kind").get<std::string>();
  report.kind = FailureKind::worker_failed;
  for (const auto candidate : EnumValuesFailureKind()) {
    if (candidate != FailureKind::unspecified &&
        EnumNameFailureKind(candidate) == kind) {
      report.kind = candidate;
      break;
    }
  }
  report.message = failure.at("message").get<std::string>();
  report.source = failure.value("source", std::string{});
  report.line = failure.value("line", uint32_t{});
  report.cell = failure.value("cell", std::string{});
  return result;
}

}  // namespace tsugumi::lean
