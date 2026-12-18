#include "supercharm/engine/device_selection.h"

#include <stdexcept>

#include "insight/init.h"

namespace supercharm::engine {

std::string place_to_string(const ins::Place& place) {
  if (place.is_cpu()) {
    return "cpu:" + std::to_string(place.device_id());
  }
  return "gpu:" + std::to_string(place.device_id());
}

std::vector<ins::Place> select_devices(const std::string& spec) {
  const size_t gpu_count = ins::is_device_available(ins::DeviceKind::GPU)
                               ? ins::device_count(ins::DeviceKind::GPU)
                               : 0;

  if (spec == "auto") {
    if (gpu_count > 0) {
      std::vector<ins::Place> gpus;
      gpus.reserve(gpu_count);
      for (size_t i = 0; i < gpu_count; ++i) {
        gpus.emplace_back(ins::DeviceKind::GPU, static_cast<int>(i));
      }
      return gpus;
    }
    return {ins::CPUPlace(0)};
  }

  if (spec == "gpu") {
    if (gpu_count == 0) {
      throw std::runtime_error(
          "--device gpu requested but no GPU is available");
    }
    std::vector<ins::Place> gpus;
    gpus.reserve(gpu_count);
    for (size_t i = 0; i < gpu_count; ++i) {
      gpus.emplace_back(ins::DeviceKind::GPU, static_cast<int>(i));
    }
    return gpus;
  }

  if (spec == "cpu" || spec == "cpu:0") {
    return {ins::CPUPlace(0)};
  }

  if (spec.rfind("gpu:", 0) == 0) {
    const std::string index_text = spec.substr(4);
    if (index_text.empty()) {
      throw std::invalid_argument("missing GPU index in --device value: " +
                                  spec);
    }
    size_t consumed = 0;
    long index = 0;
    try {
      index = std::stol(index_text, &consumed);
    } catch (const std::exception&) {
      throw std::invalid_argument("invalid GPU index in --device value: " +
                                  spec);
    }
    if (consumed != index_text.size() || index < 0) {
      throw std::invalid_argument("invalid GPU index in --device value: " +
                                  spec);
    }
    if (gpu_count == 0 || static_cast<size_t>(index) >= gpu_count) {
      throw std::invalid_argument("GPU device is not available: " + spec);
    }
    return {ins::Place(ins::DeviceKind::GPU, static_cast<int>(index))};
  }

  if (spec.rfind("cpu:", 0) == 0) {
    throw std::invalid_argument("only cpu:0 is supported in --device value: " +
                                spec);
  }
  throw std::invalid_argument("unknown --device value: " + spec);
}

}  // namespace supercharm::engine
