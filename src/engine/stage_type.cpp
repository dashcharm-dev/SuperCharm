#include "supercharm/engine/stage_type.h"

#include <array>
#include <utility>

namespace supercharm::engine {
namespace {

using Entry = std::pair<StageType, const char*>;

constexpr std::array<Entry, 37> kStageTypeNames = {{
    {StageType::Unknown, "unknown"},
    {StageType::VoicedCore, "voiced_core"},
    {StageType::VoicedTransition, "voiced_transition"},
    {StageType::VoicedConsonant, "voiced_consonant"},
    {StageType::VoicedConsonantAfterVoiceless,
     "voiced_consonant_after_voiceless"},
    {StageType::VoicedPlosive, "voiced_plosive"},
    {StageType::EnglishBglrPlosive, "english_bglr_plosive"},
    {StageType::VoicedConsonantToVowel, "voiced_consonant_to_vowel"},
    {StageType::VoicedPlosiveToVowel, "voiced_plosive_to_vowel"},
    {StageType::EnglishBglrVoicedPlosiveToVowel,
     "english_bglr_voiced_plosive_to_vowel"},
    {StageType::EnglishBglrTransition, "english_bglr_transition"},
    {StageType::PreVoicedVoicedConsonant, "pre_voiced_voiced_consonant"},
    {StageType::VoicelessPlosive, "voiceless_plosive"},
    {StageType::EnglishBglrClearFricative, "english_bglr_clear_fricative"},
    {StageType::ClearFricative, "clear_fricative"},
    {StageType::Affricate, "affricate"},
    {StageType::TransitionToAttachedVoicedThenTransition,
     "transition_to_attached_voiced_consonant_then_transition"},
    {StageType::TransitionToAttachedVoicedThenTwoConsonantsThenTransition,
     "transition_to_attached_voiced_consonant_then_two_consonants_then_"
     "transition"},
    {StageType::AttachedVoicedThenTransition,
     "attached_voiced_consonant_then_transition"},
    {StageType::AttachedVoicedThenConsonant1ThenTransition,
     "attached_voiced_consonant_then_voiced_consonant_1_then_transition"},
    {StageType::Legacy9546, "legacy_9546"},
    {StageType::Legacy9547, "legacy_9547"},
    {StageType::Legacy9548, "legacy_9548"},
    {StageType::Legacy9549, "legacy_9549"},
    {StageType::Legacy9631, "legacy_9631"},
    {StageType::Legacy9632, "legacy_9632"},
    {StageType::Legacy9633, "legacy_9633"},
    {StageType::Legacy9634, "legacy_9634"},
    {StageType::Legacy9643, "legacy_9643"},
    {StageType::Legacy9644, "legacy_9644"},
    {StageType::Legacy9645, "legacy_9645"},
    {StageType::Legacy9647, "legacy_9647"},
    {StageType::Legacy9649, "legacy_9649"},
    {StageType::Legacy6378, "legacy_6378"},
    {StageType::Legacy9818, "legacy_9818"},
    {StageType::Legacy9824, "legacy_9824"},
    {StageType::Legacy9755, "legacy_9755"},
}};

}  // namespace

const char* stageTypeName(StageType type) {
  for (const auto& entry : kStageTypeNames) {
    if (entry.first == type) return entry.second;
  }
  return "unknown";
}

StageType stageTypeFromString(std::string_view value) {
  for (const auto& entry : kStageTypeNames) {
    if (entry.first != StageType::Unknown && value == entry.second) {
      return entry.first;
    }
  }
  return StageType::Unknown;
}

bool isSpanOnsetStageType(StageType type) {
  return type == StageType::VoicelessPlosive ||
         type == StageType::EnglishBglrClearFricative ||
         type == StageType::ClearFricative || type == StageType::Affricate ||
         type == StageType::VoicedConsonantAfterVoiceless ||
         type == StageType::VoicedPlosive || type == StageType::Legacy9548 ||
         type == StageType::Legacy9549;
}

bool isClearLaneStageType(StageType type) {
  return isSpanOnsetStageType(type) &&
         type != StageType::VoicedConsonantAfterVoiceless &&
         type != StageType::VoicedPlosive;
}

bool isClearStageType(StageType type) {
  return type == StageType::VoicelessPlosive ||
         type == StageType::EnglishBglrClearFricative ||
         type == StageType::ClearFricative || type == StageType::Affricate ||
         type == StageType::Legacy9548 || type == StageType::Legacy9549;
}

bool isCrossNoteTransitionType(StageType type) {
  return type == StageType::VoicedCore || type == StageType::VoicedConsonant ||
         type == StageType::VoicedConsonantToVowel;
}

bool isFricativeStageType(StageType type) {
  return type == StageType::ClearFricative ||
         type == StageType::EnglishBglrClearFricative ||
         type == StageType::Affricate;
}

bool isClearOnsetStageType(StageType type) {
  return type == StageType::VoicelessPlosive || isFricativeStageType(type);
}

bool isVoicedConsonantFamilyStageType(StageType type) {
  switch (type) {
    case StageType::VoicedConsonant:
    case StageType::VoicedConsonantAfterVoiceless:
    case StageType::VoicedConsonantToVowel:
    case StageType::PreVoicedVoicedConsonant:
    case StageType::TransitionToAttachedVoicedThenTransition:
    case StageType::TransitionToAttachedVoicedThenTwoConsonantsThenTransition:
    case StageType::AttachedVoicedThenTransition:
    case StageType::AttachedVoicedThenConsonant1ThenTransition:
      return true;
    default:
      return false;
  }
}

bool isVoicedOnsetStageType(StageType type) {
  return type == StageType::VoicedConsonant ||
         type == StageType::VoicedConsonantToVowel;
}

bool isVoicedChainKindStageType(StageType type) {
  return type == StageType::VoicedCore || type == StageType::VoicedConsonant ||
         type == StageType::VoicedConsonantAfterVoiceless ||
         type == StageType::VoicedPlosive ||
         type == StageType::EnglishBglrPlosive || type == StageType::Legacy9546;
}

int mapStageKind(StageType type) {
  switch (type) {
    case StageType::VoicedCore:
      return 1;
    case StageType::VoicedConsonant:
      return 2;
    case StageType::VoicedConsonantAfterVoiceless:
      return 3;
    case StageType::VoicedPlosive:
      return 4;
    case StageType::EnglishBglrPlosive:
      return 5;
    case StageType::VoicedTransition:
    case StageType::Legacy9547:
      return 6;
    default:
      return 0;
  }
}

}  // namespace supercharm::engine
