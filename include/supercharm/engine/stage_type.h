#pragma once

#include <string_view>

namespace supercharm::engine {

enum class StageType {
  Unknown = 0,
  VoicedCore,
  VoicedTransition,
  VoicedConsonant,
  VoicedConsonantAfterVoiceless,
  VoicedPlosive,
  EnglishBglrPlosive,
  VoicedConsonantToVowel,
  VoicedPlosiveToVowel,
  EnglishBglrVoicedPlosiveToVowel,
  EnglishBglrTransition,
  PreVoicedVoicedConsonant,
  VoicelessPlosive,
  EnglishBglrClearFricative,
  ClearFricative,
  Affricate,
  TransitionToAttachedVoicedThenTransition,
  TransitionToAttachedVoicedThenTwoConsonantsThenTransition,
  AttachedVoicedThenTransition,
  AttachedVoicedThenConsonant1ThenTransition,
  Legacy9546,
  Legacy9547,
  Legacy9548,
  Legacy9549,
  Legacy9631,
  Legacy9632,
  Legacy9633,
  Legacy9634,
  Legacy9643,
  Legacy9644,
  Legacy9645,
  Legacy9647,
  Legacy9649,
  Legacy6378,
  Legacy9818,
  Legacy9824,
  Legacy9755,
};

const char* stageTypeName(StageType type);
StageType stageTypeFromString(std::string_view value);

bool isSpanOnsetStageType(StageType type);
bool isClearLaneStageType(StageType type);
bool isClearStageType(StageType type);
bool isCrossNoteTransitionType(StageType type);
bool isFricativeStageType(StageType type);
bool isClearOnsetStageType(StageType type);
bool isVoicedConsonantFamilyStageType(StageType type);
bool isVoicedOnsetStageType(StageType type);
bool isVoicedChainKindStageType(StageType type);
int mapStageKind(StageType type);

}  // namespace supercharm::engine
