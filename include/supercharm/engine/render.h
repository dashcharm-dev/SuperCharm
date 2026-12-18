#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "supercharm/engine/buildplan.h"
#include "supercharm/engine/compact_timbre_model.h"
#include "supercharm/engine/renderdeps.h"
#include "supercharm/engine/spectral_parameters.h"

namespace supercharm::engine {

struct RenderPlan {
  double total = 0;
  VocalControls controls;
  double voiced_gain = 1;
  double unvoiced_gain = 1;
  std::vector<PlanStageOut> stages;
  Gains gains;
};

struct RenderTables {
  std::vector<double> cache_phases;
  std::vector<double> f0;
  std::vector<double> owners;
  std::vector<double> voiced_control;
  std::vector<double> cf_control;
};

struct RenderOut {
  std::vector<double> voiced_source;
  std::vector<double> cf_source;
  std::vector<double> mix;
};

using TimbreResponseEvaluator =
    std::function<std::vector<double>(const CompactTimbreModel& model,
                                      std::vector<double> rows,
                                      std::vector<double> weights)>;

std::optional<RenderOut> render(
    const RenderPlan& plan,
    const RenderTables& tables,
    const CompactTimbreModel& vocal_model,
    const CompactTimbreModel& fricative_model,
    const std::map<double, MorphCtl>* stage_morph_ctl,
    const TimbreResponseEvaluator* evaluator = nullptr);

}  // namespace supercharm::engine
