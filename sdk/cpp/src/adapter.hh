#pragma once

#include <flatbuffers/flatbuffers.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tsugumi/abi/card_abi.h"
#include "tsugumi/abi/card_runtime.hh"
#include "tsugumi/protocol/card_generated.h"

namespace tsugumi::abi {

using Tsugumi::Data::FailureKind;

using CardBody = auto (*)(const tsugumi_call&) -> Tsugumi::Card::CardResultT;
auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            CardBody body) noexcept -> int;

using WireBody = auto (*)(const tsugumi_call&, flatbuffers::FlatBufferBuilder&)
    -> void;
auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            WireBody body) noexcept -> int;

// SDK-owned staging for serialized runtimes.
class ResultBuffer {
 public:
  ResultBuffer() = default;
  explicit ResultBuffer(size_t size);
  explicit ResultBuffer(tsugumi_bytes bytes);

  auto data() const -> uint8_t* { return data_.get(); }
  auto bytes() const -> tsugumi_bytes { return {data(), size_}; }

 private:
  std::unique_ptr<uint8_t, decltype(&std::free)> data_{nullptr, std::free};
  size_t size_ = 0;
};

using SerializedBody = auto (*)(const tsugumi_call&) -> ResultBuffer;
auto Invoke(const tsugumi_call* call, tsugumi_bytes* result,
            SerializedBody body) noexcept -> int;

auto SendDisplay(const tsugumi_view_session& session, tsugumi_bytes bytes)
    -> int;

// A byte span, especially a nested ubyte vector, can start at an address
// that cannot hold the alignment of the types in the FlatBuffer.
class Buffer {
 public:
  explicit Buffer(tsugumi_bytes bytes, bool align = true);
  auto needs_alignment() const -> bool {
    return reinterpret_cast<uintptr_t>(data_) % alignof(Block) != 0;
  }
  Buffer(const Buffer&) = delete;
  auto operator=(const Buffer&) -> Buffer& = delete;

  template <class Table>
  auto Verify() const -> const Table* {
    if (!data_) return nullptr;
    flatbuffers::Verifier verifier(data_, size_);
    return verifier.VerifyBuffer<Table>() ? flatbuffers::GetRoot<Table>(data_)
                                          : nullptr;
  }

 private:
  struct alignas(FLATBUFFERS_MAX_ALIGNMENT) Block {
    uint8_t bytes[FLATBUFFERS_MAX_ALIGNMENT];
  };

  std::vector<Block> aligned_;
  const uint8_t* data_ = nullptr;
  size_t size_;
};

[[noreturn]] auto Reject(FailureKind kind, const std::string& message) -> void;

template <class Table, bool AllowEmpty = false>
auto ReadValue(tsugumi_bytes bytes, std::string_view name) ->
    typename Table::NativeTableType {
  if constexpr (AllowEmpty) {
    if (bytes.size == 0) return {};
  }
  Buffer buffer(bytes);
  const auto* value = buffer.Verify<Table>();
  if (!value) {
    Reject(FailureKind::input_invalid,
           "Invalid FlatBuffer for " + std::string(name));
  }
  typename Table::NativeTableType result;
  value->UnPackTo(&result);
  return result;
}

// Borrows the call's input ports and owns any payload alignment copies.
class Input {
 public:
  explicit Input(const tsugumi_call& call);

  struct Port {
    std::string_view schema;  // Default-constructed when the ABI schema is null.
    tsugumi_bytes bytes;
  };

  auto ReadPort(std::string_view name) -> Port;
  auto CheckConsumed() const -> void;

  template <class Table>
  auto ReadTable(tsugumi_bytes bytes, std::string_view name) -> const Table* {
    const Buffer direct(bytes, false);
    const auto& buffer =
        direct.needs_alignment()
            ? *aligned_.emplace_back(std::make_unique<Buffer>(bytes))
            : direct;
    if (const auto* value = buffer.Verify<Table>()) return value;
    Reject(FailureKind::input_invalid,
           "Invalid FlatBuffer for " + std::string(name));
  }

 private:
  std::vector<std::unique_ptr<Buffer>> aligned_;
  std::optional<std::pair<std::string_view, Port>> single_;
  std::unordered_map<std::string_view, Port> ports_;
};

auto CheckSchema(const Input::Port& port, std::string_view schema,
                 std::string_view name) -> void;

// Generated adapters write each declared output at most once.
template <size_t N>
class OutputPorts {
 public:
  explicit OutputPorts(flatbuffers::FlatBufferBuilder& builder)
      : builder_(builder) {}

  template <class Table>
  auto Write(std::string_view name,
             const std::optional<typename Table::NativeTableType>& value,
             bool required,
             bool (*valid)(const typename Table::NativeTableType&)) -> void {
    if (!value) {
      if (required)
        Reject(FailureKind::output_invalid,
               "Missing output " + std::string(name));
      return;
    }
    if (!valid(*value))
      Reject(FailureKind::output_invalid, "Invalid output " + std::string(name));

    flatbuffers::FlatBufferBuilder payload;
    payload.Finish(Table::Pack(payload, &*value));
    flatbuffers::Verifier verifier(payload.GetBufferPointer(), payload.GetSize());
    if (!verifier.VerifyBuffer<Table>())
      Reject(FailureKind::output_invalid, "Invalid output " + std::string(name));

    ports_[count_++] = Tsugumi::Card::CreateCardPort(
        builder_, builder_.CreateString(name), {},
        builder_.CreateVector(payload.GetBufferPointer(), payload.GetSize()));
  }

  auto Finish() -> void {
    builder_.Finish(Tsugumi::Card::CreateCardResult(
        builder_, builder_.CreateVector(ports_.data(), count_)));
  }

  auto FinishFailure(const Tsugumi::Card::CardResultT& failure) -> void {
    builder_.Finish(Tsugumi::Card::CardResult::Pack(builder_, &failure));
  }

 private:
  flatbuffers::FlatBufferBuilder& builder_;
  std::array<flatbuffers::Offset<Tsugumi::Card::CardPort>, N> ports_;
  size_t count_ = 0;
};

// The open failure message for an Artifact ID of 16 bytes.
auto ArtifactUnavailable(const uint8_t* id) -> std::string;

}  // namespace tsugumi::abi
