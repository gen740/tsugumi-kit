#pragma once

#include <nlohmann/json.hpp>

#include "adapter.hh"

namespace tsugumi::lean {

using Json = nlohmann::json;

auto RunLean(const std::string& input) -> Json;
auto ReadFailure(const Json& failure) -> Tsugumi::Card::CardResultT;

}  // namespace tsugumi::lean
