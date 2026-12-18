#pragma once

#include <string>
#include <vector>

#include "insight/core/place.h"

namespace supercharm::engine {

std::vector<ins::Place> select_devices(const std::string& spec);
std::string place_to_string(const ins::Place& place);

}  // namespace supercharm::engine
