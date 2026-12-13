#pragma once

#include "adapter.hh"

namespace tsugumi::abi {

// Borrows the host ports while Python copies the selected values.
class PythonInput {
 public:
  using Port = std::pair<std::string_view, Input::Port>;

  explicit PythonInput(const tsugumi_call& call) : input_(call) {}

  auto Take(std::string_view name) -> Input::Port {
    return input_.ReadPort(name);
  }

  template <class Table>
  auto Read(std::string_view name, Input::Port port, std::string_view schema)
      -> void {
    const Buffer buffer(port.bytes);
    if (!buffer.Verify<Table>())
      Reject(FailureKind::input_invalid,
             "Invalid FlatBuffer for " + std::string(name));
    port.schema = schema;
    ports_.emplace_back(name, port);
  }

  auto Ports() const -> const std::vector<Port>& { return ports_; }
  auto CheckConsumed() const -> void { input_.CheckConsumed(); }

 private:
  Input input_;
  std::vector<Port> ports_;
};

using OutputCheck = auto (*)(std::string_view, tsugumi_bytes) -> void;
auto RunPython(const PythonInput& input, flatbuffers::FlatBufferBuilder& builder,
               OutputCheck check) -> void;

template <class Table>
auto VerifyOutput(std::string_view name, tsugumi_bytes bytes,
                  bool (*valid)(const typename Table::NativeTableType&))
    -> void {
  const Buffer buffer(bytes);
  const auto* wire = buffer.Verify<Table>();
  if (!wire) Reject(FailureKind::output_invalid, "Invalid output " + std::string(name));
  typename Table::NativeTableType value;
  wire->UnPackTo(&value);
  if (!valid(value))
    Reject(FailureKind::output_invalid, "Invalid output " + std::string(name));
}

}  // namespace tsugumi::abi
