// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/audio.h"
#include "uniglow/beat.h"
#include "uniglow/dmx.h"
#include "uniglow/fixtures.h"
#include "uniglow/layers.h"
#include "uniglow/player.h"
#include "uniglow/reactions.h"
#include "uniglow/show.h"

namespace uniglow {

// The time source of the main loop. Implemented by each platform. The core
// never reads it, but receives the time as a parameter.
class Clock {
 public:
  virtual ~Clock() = default;

  // Milliseconds since an arbitrary start. Wraps around after 49.7 days.
  virtual uint32_t nowMs() const = 0;
};

// Connects everything: features -> reaction rules -> scenes -> channels.
//
// Several scenes run at the same time, each for its own fixtures and parts.
// When a layer changes, only this layer fades, everything else continues. The
// engine keeps copies of all it needs and never allocates memory. It takes
// about 400 KB and does not belong on a stack.
class Engine {
 public:
  static constexpr float kMaxBaseSpeed = 4.0F;

  // Dark until sync() is called with layers.
  explicit Engine(const EngineConfig& config = {});

  void setConfig(const EngineConfig& config);

  // Fades to other layers. A layer must only name scenes that exist, see
  // cleanLayers(). showChanged tells whether the show may be different from the
  // last call. Changes of running scenes fade in quickly, and their effects
  // continue. Scenes with the same layers as before are not started again.
  void sync(const Show& show, const LayerTable& layers, bool showChanged);

  // Speed of all effects without music, 0..kMaxBaseSpeed. 0 stops them. Effects
  // that are set to beats ignore it while the music has a clear tempo.
  void setBaseSpeed(float speed);

  // Scales the brightness of all fixtures, 0..1.
  void setMaster(float master);

  // Turns all light off at once. Movement and effects continue.
  void setBlackout(bool blackout) { blackout_ = blackout; }

  // The switches that are on. If several of them use the same channel, the last
  // one counts. During a blackout, they have no effect.
  void setSwitches(const SwitchSet& switchesOn) { switchesOn_ = switchesOn; }

  // After a change of the audio source.
  void forgetTempo() { tempoMemory_.forget(); }

  // Computes the next frame.
  void update(uint32_t nowMs, const AudioFeatures& features);

  const Universe& universe() const { return universe_; }
  bool isFading() const;
  // What the fixtures show, including master and blackout.
  const FixtureStates& states() const { return output_; }
  // Of effects that follow the tempo.
  float speed() const { return baseSpeed_ * tempoRule_.factor(); }
  // Of the music, also while it has no clear beat.
  const Tempo& tempo() const { return tempoMemory_.tempo(); }

 private:
  static constexpr uint8_t kNoPlayer = 0xFF;
  static constexpr uint32_t kReplaceFadeMs = 300;
  static constexpr uint32_t kReleaseFadeMs = 1000;

  // One part of one fixture.
  struct Layer {
    uint32_t scene = LayerTable::kNone;
    uint8_t player = kNoPlayer;
    uint8_t previous = kNoPlayer;  // fades from this one or, without it, from frozen_
    uint32_t fadeMs = 0;
    uint32_t elapsedMs = 0;

    bool isFading() const { return elapsedMs < fadeMs; }
  };
  // The channels of a switch in the universe.
  struct SwitchOutput {
    struct Channel {
      uint16_t index = 0;
      uint8_t value = 0;
    };
    uint32_t id = 0;
    uint8_t channelCount = 0;
    std::array<Channel, kMaxSwitchChannels> channels{};
  };
  using FixtureLayers = std::array<Layer, kScenePartCount>;

  Layer& layer(size_t fixture, ScenePart part) {
    return layers_[fixture][static_cast<size_t>(part)];
  }
  const Layer& layer(size_t fixture, ScenePart part) const {
    return layers_[fixture][static_cast<size_t>(part)];
  }

  void takePatch(const Show& show);
  void takeSwitches(const Show& show);
  void refreshPlayers(const Show& show);
  void changeLayer(size_t fixture, ScenePart part, uint32_t scene, uint32_t fadeMs);
  void fadeFromFrozen(size_t fixture, ScenePart part, uint32_t fadeMs);
  uint8_t playerFor(const Show& show, size_t scene);
  uint8_t findPlayer(uint32_t scene) const;
  void stopUnusedPlayers();
  void freezePrevious();
  void updateShares();
  uint32_t fadeMs(const Scene& scene) const;

  void advance(uint32_t elapsedMs);
  void renderFixture(size_t fixture);
  void renderSwitches();
  // The value of a layer without a scene.
  void renderDefault(size_t fixture, ScenePart part, FixtureState& state) const;

  EngineConfig config_;
  TempoMemory tempoMemory_;
  BeatClock beatClock_;
  TempoSpeedRule tempoRule_;
  Patch patch_;
  std::array<uint32_t, kMaxFixtures> fixtureIds_{};  // 0: there is no fixture
  std::array<FixtureLayers, kMaxFixtures> layers_{};
  std::array<bool, kMaxFixtures> isWhite_{};  // while there is no color
  std::array<ScenePlayer, kMaxScenes> players_{};
  SceneUses uses_;          // working memory
  FixtureStates raw_{};     // before master and blackout
  FixtureStates frozen_{};  // each layer uses its own values
  FixtureStates output_{};
  Universe universe_;
  float master_ = 1.0F;
  bool blackout_ = false;
  std::array<SwitchOutput, kMaxSwitches> switches_{};
  SwitchSet switchesOn_;
  float baseSpeed_ = 1.0F;
  bool started_ = false;
  uint32_t lastMs_ = 0;
};

}  // namespace uniglow
