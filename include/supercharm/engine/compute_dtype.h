#pragma once

namespace supercharm::engine {

// Precision used for device-resident timbre matrices and sampling. F64 keeps
// the original double-precision pipeline; F32 runs the whole synthesis path on
// devices without FP64 support (for example Iluvatar CoreX GPUs).
enum class ComputeDtype { F64, F32 };

}  // namespace supercharm::engine
