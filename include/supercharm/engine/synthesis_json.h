#pragma once

#include <optional>
#include <string>

#include "supercharm/engine/synthesis.h"

namespace supercharm::engine {

constexpr const char* kSynthesisRequestFormat =
    "supercharm-synthesis-request-v1";

std::optional<SynthesisRequest> parse_synthesis_request_json(
    const std::string& text, std::string* error = nullptr);

}  // namespace supercharm::engine
