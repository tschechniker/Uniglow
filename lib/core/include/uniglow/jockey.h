// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "uniglow/audio.h"
#include "uniglow/layers.h"
#include "uniglow/show.h"
#include "uniglow/tempo.h"

namespace uniglow {

// Listens for signs of a new song. They can be wrong or missing, above all when a
// DJ blends two similar songs, so nobody may rely on them.
class SongCues {
 public:
  // soundChange as in AudioFeatures, minSoundChange as in AutomationConfig.
  void update(uint32_t elapsedMs, bool silence, const Tempo& tempo, float soundChange,
              float minSoundChange);

  // The latest update found a new song: music after silence, a different tempo
  // that has lasted for a while, or a different sound. Half and double tempo are
  // the same. Several signs shortly after each other belong to one song.
  bool isNewSong() const { return isNewSong_; }
  // The latest update found the start or the end of a break: the beat became
  // clear or was lost.
  bool isTurn() const { return isTurn_; }

 private:
  // Return true if there is a sign of a new song.
  bool followTempo(uint32_t elapsedMs, float bpm);
  bool followSound(float change, float minChange);

  bool isNewSong_ = false;
  bool isTurn_ = false;
  bool wasSilent_ = false;
  bool wasCertain_ = false;
  bool isSoundNew_ = false;  // and that has been reported
  uint32_t songMs_ = UINT32_MAX;  // since a new song was reported
  uint32_t steadyMs_ = 0;  // since the beat became clear or was lost
  float songBpm_ = 0.0F;   // 0: not known yet
  float otherBpm_ = 0.0F;  // maybe of a new song
  uint32_t otherMs_ = 0;   // how long it has lasted
};

// Follows the energy of the music in steps, but no short ups and downs.
class EnergySteps {
 public:
  // energy as in AudioFeatures. Returns true if the level has changed.
  bool update(uint32_t elapsedMs, bool silence, float energy);

  // Takes over the latest energy at once.
  void settle() { level_ = latest_; }

  // False in silence and shortly after it.
  bool isKnown() const { return isKnown_; }
  EnergyLevel level() const { return level_; }

 private:
  EnergyLevel level_ = EnergyLevel::Normal;
  EnergyLevel latest_ = EnergyLevel::Normal;
  bool isKnown_ = false;
  uint32_t musicMs_ = 0;   // since the last silence
  uint32_t latestMs_ = 0;  // how long the latest level has lasted
};

// Changes scenes on its own. Beats never trigger a change.
//
// A look is a set of scenes that fit the energy of the music, for all fixtures
// and parts. It changes with a new song. Because new songs are not always
// recognizable, it also changes after a maximum time, then if possible at a turn
// of the music. In between, only the movement, the brightness or the beam
// changes from time to time, and all three if they no longer fit the energy.
class LightJockey {
 public:
  // Returns true if it has changed the layers. Never changes held parts, nor
  // the brightness of fixtures that are off, nor anything in silence.
  bool update(uint32_t nowMs, const AudioFeatures& features, const Tempo& tempo, const Show& show,
              const PartSet& held, LayerTable& layers);

  // Without it, only requestNextLook() has an effect. The current look counts as
  // new when it is turned on.
  void setAutomatic(bool automatic);

  // Somebody has chosen scenes, which stay for at least the minimum time.
  void keepLook();

  // What scenes are chosen by, also without the automation. Not known in
  // silence and shortly after it.
  std::optional<EnergyLevel> energyLevel() const {
    if (!energy_.isKnown()) return std::nullopt;
    return energy_.level();
  }

  // Changes the look with the next update, also in silence.
  void requestNextLook() { isRequested_ = true; }

 private:
  struct Shown {
    uint32_t scene = 0;
    uint32_t when = 0;  // counts the looks and variations, 0: never
  };

  void startLook();
  bool isLookDue(const AutomationConfig& config) const;
  bool changeLook(const Show& show, const PartSet& held, LayerTable& layers);
  bool vary(const Show& show, const PartSet& held, LayerTable& layers);
  // Replaces movement, brightness and beam if other scenes fit the energy better.
  bool followEnergy(const Show& show, const PartSet& held, LayerTable& layers);
  // How far the scene is from the energy of the music, 0 if it fits.
  uint8_t distance(const Scene& scene) const;
  // Chooses scenes that only control these parts.
  bool choose(const PartSet& parts, const Show& show, LayerTable& layers);
  void rememberShown(const LayerTable& layers);
  uint32_t lastShown(uint32_t scene) const;

  SongCues cues_;
  EnergySteps energy_;
  std::array<Shown, kMaxScenes> shown_{};
  uint32_t changes_ = 0;
  bool automatic_ = false;
  bool isRequested_ = false;
  bool isNewSong_ = false;  // and the look does not match it yet
  bool isEnergyNew_ = false;  // and nobody has checked whether the look fits
  bool isKept_ = false;     // the look comes from a user
  bool started_ = false;
  uint32_t lastMs_ = 0;
  uint32_t lookMs_ = 0;       // since the look changed
  uint32_t variationMs_ = 0;  // since anything changed
  ScenePart nextVariation_ = ScenePart::Movement;
};

}  // namespace uniglow
