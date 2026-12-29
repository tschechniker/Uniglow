// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/jockey.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr float kSameTempo = 0.04F;        // largest difference within a song
constexpr uint32_t kNewTempoMs = 8000;     // how long a new tempo has to last
constexpr float kTempoDriftMs = 20000.0F;  // time constant, DJs change the tempo slowly
constexpr uint32_t kSameSongMs = 75000;    // all signs in this time are for one song
constexpr float kKnownSound = 0.7F;        // of the limit, below that the sound is familiar
constexpr uint32_t kTurnMs = 2000;         // shorter changes of the beat do not count
constexpr uint32_t kTempoWaitMs = 10000;   // for the tempo, after silence
constexpr uint32_t kTurnWaitMs = 30000;    // for a turn, after the maximum time

// Stops at the end instead of wrapping around.
void addTime(uint32_t& time, uint32_t elapsedMs) {
  time = elapsedMs > UINT32_MAX - time ? UINT32_MAX : time + elapsedMs;
}

// The relative difference, where half and double tempo are the same.
float difference(float bpm, float reference) {
  const float octaves = std::log2(bpm / reference);
  return std::exp2(octaves - std::round(octaves)) - 1.0F;
}

}  // namespace

// --- Cues ---

void SongCues::update(uint32_t elapsedMs, bool silence, const Tempo& tempo, float soundChange,
                      float minSoundChange) {
  isNewSong_ = isTurn_ = false;
  addTime(songMs_, elapsedMs);
  if (silence) {
    wasSilent_ = true;
    wasCertain_ = isSoundNew_ = false;
    musicMs_ = steadyMs_ = otherMs_ = 0;
    songBpm_ = otherBpm_ = 0.0F;
    return;
  }
  isNewSong_ = wasSilent_;
  wasSilent_ = false;
  addTime(musicMs_, elapsedMs);
  addTime(steadyMs_, elapsedMs);
  if (tempo.isCertain != wasCertain_) {
    isTurn_ = steadyMs_ >= kTurnMs;
    wasCertain_ = tempo.isCertain;
    steadyMs_ = 0;
  }
  const bool hasNewTempo =
      tempo.isCertain && tempo.exists() && followTempo(elapsedMs, tempo.bpm);
  const bool hasNewSound = followSound(soundChange, minSoundChange);
  if ((hasNewTempo || hasNewSound) && songMs_ >= kSameSongMs) isNewSong_ = true;
  if (isNewSong_) songMs_ = 0;
}

bool SongCues::followSound(float change, float minChange) {
  // Written so that NaN also counts as familiar.
  if (minChange <= 0.0F || !(change >= minChange * kKnownSound)) isSoundNew_ = false;
  if (isSoundNew_ || minChange <= 0.0F || !(change >= minChange)) return false;
  isSoundNew_ = true;
  return true;
}

bool SongCues::followTempo(uint32_t elapsedMs, float bpm) {
  if (songBpm_ > 0.0F) {
    const float change = difference(bpm, songBpm_);
    if (std::abs(change) <= kSameTempo) {
      songBpm_ *= 1.0F + change * std::min(static_cast<float>(elapsedMs) / kTempoDriftMs, 1.0F);
      otherBpm_ = 0.0F;
      return false;
    }
  }
  if (otherBpm_ <= 0.0F || std::abs(difference(bpm, otherBpm_)) > kSameTempo) {
    otherBpm_ = bpm;
    otherMs_ = 0;
    return false;
  }
  addTime(otherMs_, elapsedMs);
  if (otherMs_ < kNewTempoMs) return false;
  // The first tempo after silence belongs to the song that was reported then.
  const bool isNew = songBpm_ > 0.0F;
  songBpm_ = bpm;
  otherBpm_ = 0.0F;
  return isNew;
}

// --- Timing ---

void LightJockey::setAutomatic(bool automatic) {
  if (automatic && !automatic_) startLook();
  automatic_ = automatic;
}

void LightJockey::keepLook() {
  startLook();
  isKept_ = true;
}

void LightJockey::startLook() {
  lookMs_ = variationMs_ = 0;
  isNewSong_ = isKept_ = false;
}

bool LightJockey::isLookDue(const AutomationConfig& config) const {
  if (lookMs_ < config.minLookMs) return false;
  if (isNewSong_) return true;
  return lookMs_ >= config.maxLookMs &&
         (cues_.isTurn() || lookMs_ - config.maxLookMs >= kTurnWaitMs);
}

bool LightJockey::update(uint32_t nowMs, const AudioFeatures& features, const Tempo& tempo,
                         const Show& show, const PartSet& held, LayerTable& layers) {
  const uint32_t elapsedMs = started_ ? nowMs - lastMs_ : 0;
  started_ = true;
  lastMs_ = nowMs;
  addTime(lookMs_, elapsedMs);
  addTime(variationMs_, elapsedMs);
  const AutomationConfig& config = show.config.automation;
  cues_.update(elapsedMs, features.silence, tempo, features.soundChange, config.minSoundChange);
  if (cues_.isNewSong()) isNewSong_ = true;

  if (isRequested_) {
    isRequested_ = false;
    return changeLook(tempo, show, held, layers);
  }
  if (!automatic_ || features.silence) return false;
  // Scenes are chosen by the tempo, which takes a while after silence.
  if (!tempo.exists() && cues_.musicMs() < kTempoWaitMs) return false;

  if (isLookDue(config)) return changeLook(tempo, show, held, layers);
  const bool isLookSoonDue = isNewSong_ || lookMs_ >= config.maxLookMs;
  const bool isKept = isKept_ && lookMs_ < config.minLookMs;
  if (config.variationMs == 0 || variationMs_ < config.variationMs || isLookSoonDue || isKept) {
    return false;
  }
  return vary(tempo, show, held, layers);
}

// --- Choice ---

bool LightJockey::changeLook(const Tempo& tempo, const Show& show, const PartSet& held,
                             LayerTable& layers) {
  startLook();
  PartSet parts{};
  for (size_t i = 0; i < parts.size(); ++i) parts[i] = !held[i];
  return choose(parts, tempo.bpm, show, layers);
}

// Movement and brightness take turns. If one has no alternative, the other one
// is next again.
bool LightJockey::vary(const Tempo& tempo, const Show& show, const PartSet& held,
                       LayerTable& layers) {
  variationMs_ = 0;
  for (int attempt = 0; attempt < 2; ++attempt) {
    const ScenePart part = nextVariation_;
    nextVariation_ =
        part == ScenePart::Movement ? ScenePart::Brightness : ScenePart::Movement;
    if (held[static_cast<size_t>(part)]) continue;
    PartSet parts{};
    parts[static_cast<size_t>(part)] = true;
    if (choose(parts, tempo.bpm, show, layers)) return true;
  }
  return false;
}

// The best scene comes first, the others fill what it leaves free. The best one
// is closest to the tempo and has not been visible for the longest time.
bool LightJockey::choose(const PartSet& parts, float bpm, const Show& show, LayerTable& layers) {
  rememberShown(layers);
  struct Candidate {
    uint8_t scene;
    float distance;
    uint32_t lastShown;
  };
  std::array<Candidate, kMaxScenes> candidates;
  size_t count = 0;
  for (size_t i = 0; i < show.sceneCount; ++i) {
    const Scene& scene = show.scenes[i];
    bool isAllowed = scene.automation.enabled;
    for (size_t k = 0; k < parts.size(); ++k) isAllowed = isAllowed && (parts[k] || !scene.parts[k]);
    if (!isAllowed) continue;
    candidates[count++] = {static_cast<uint8_t>(i), scene.automation.distance(bpm),
                           lastShown(show.sceneInfo[i].id)};
  }
  std::sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count),
            [](const Candidate& a, const Candidate& b) {
              if (a.distance != b.distance) return a.distance < b.distance;
              if (a.lastShown != b.lastShown) return a.lastShown < b.lastShown;
              return a.scene < b.scene;
            });

  const LayerTable before = layers;
  LayerSet taken{};
  for (size_t i = 0; i < count; ++i) addToLook(layers, taken, show, candidates[i].scene);
  rememberShown(layers);
  return layers.fixtures != before.fixtures;
}

void LightJockey::rememberShown(const LayerTable& layers) {
  ++changes_;
  for (const LayerTable::Row& row : layers.fixtures) {
    for (const uint32_t scene : row) {
      if (scene == LayerTable::kNone || scene == LayerTable::kOff) continue;
      // Replaces the oldest entry, which may belong to a deleted scene.
      Shown* entry = &shown_[0];
      for (Shown& other : shown_) {
        if (other.scene == scene) {
          entry = &other;
          break;
        }
        if (other.when < entry->when) entry = &other;
      }
      *entry = {scene, changes_};
    }
  }
}

uint32_t LightJockey::lastShown(uint32_t scene) const {
  for (const Shown& entry : shown_) {
    if (entry.scene == scene) return entry.when;
  }
  return 0;
}

}  // namespace uniglow
