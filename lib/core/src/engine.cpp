// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/engine.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr uint32_t kFadeEnd = 65536;
constexpr std::array<ScenePart, kScenePartCount> kParts = {
    ScenePart::Color, ScenePart::Brightness, ScenePart::Movement, ScenePart::Beam};

bool isScene(uint32_t id) { return id != LayerTable::kNone && id != LayerTable::kOff; }

// Without a dimmer channel, the emitters can do the same.
bool canDim(CapabilitySet capabilities) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if ((capability == Capability::Dimmer || isEmitter(capability)) &&
        capabilities.has(capability)) {
      return true;
    }
  }
  return false;
}

// Filters stay where they are. Without a dimmer, they close all the same.
void turnOff(FixtureState& state, bool hasFilters) {
  state.set(Capability::Dimmer, 0).set(Capability::Shutter, 0);
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (isEmitter(capability) && !(hasFilters && isRgb(capability))) state.set(capability, 0);
  }
}

void copyPart(const FixtureState& from, ScenePart part, FixtureState& to) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (partOf(capability) == part) to.set(capability, from.get(capability));
  }
}

// Continuous values fade, discrete ones switch in the middle.
void blendPart(const FixtureState& from, ScenePart part, uint32_t progress, FixtureState& to) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (partOf(capability) != part) continue;
    const int64_t a = from.get(capability);
    const int64_t b = to.get(capability);
    const int64_t value = isDiscrete(capability) ? (progress < kFadeEnd / 2 ? a : b)
                                                 : a + (b - a) * progress / kFadeEnd;
    to.set(capability, static_cast<uint16_t>(value));
  }
}

}  // namespace

Engine::Engine(const EngineConfig& config) : config_(config), tempoRule_(config.tempoSpeed) {}

void Engine::setConfig(const EngineConfig& config) {
  config_ = config;
  tempoRule_.setConfig(config.tempoSpeed);
}

void Engine::setBaseSpeed(float speed) {
  if (std::isfinite(speed)) baseSpeed_ = std::clamp(speed, 0.0F, kMaxBaseSpeed);
}

void Engine::setMaster(float master) {
  if (std::isfinite(master)) master_ = std::clamp(master, 0.0F, 1.0F);
}

// Fades that are counted in beats end on a beat, even if they start between two.
uint32_t Engine::fadeMs(const Scene& scene) const {
  if (scene.fadeBeats == 0) return scene.fadeMs;
  const BeatTime& time = beatClock_.time();
  float bpm = config_.tempoSpeed.referenceBpm;
  float beats = static_cast<float>(scene.fadeBeats);
  if (beatClock_.followsMusic()) {
    const float phase = static_cast<float>(time.position % BeatTime::kBeat) /
                        static_cast<float>(BeatTime::kBeat);
    bpm = time.bpm;
    beats += std::round(phase) - phase;
  }
  constexpr float kLongestMs = 600000.0F;
  const float ms = beats * 60000.0F / bpm;
  return ms > 0.0F && ms < kLongestMs ? static_cast<uint32_t>(ms) : scene.fadeMs;
}

// --- Changes ---

void Engine::sync(const Show& show, const LayerTable& layers, bool showChanged) {
  if (showChanged) {
    takePatch(show);
    takeSwitches(show);
    refreshPlayers(show);
  }
  // First all layers let go of their scenes, so that there is a free player for
  // each new one.
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    if (fixtureIds_[i] == 0) continue;
    for (const ScenePart part : kParts) {
      const uint32_t next = layers.get(i, part);
      if (layer(i, part).scene == next) continue;
      const size_t scene = isScene(next) ? show.findScene(next) : Show::kNotFound;
      const bool exists = scene != Show::kNotFound;
      changeLayer(i, part, exists || !isScene(next) ? next : LayerTable::kNone,
                  exists ? fadeMs(show.scenes[scene]) : kReleaseFadeMs);
      if (part == ScenePart::Color) {
        // Without any brightness, a color that ends just fades out.
        isWhite_[i] = isScene(layers.get(i, ScenePart::Brightness));
      } else if (part == ScenePart::Brightness && exists && !isWhite_[i]) {
        isWhite_[i] = true;
        if (layer(i, ScenePart::Color).isFading()) {
          fadeFromFrozen(i, ScenePart::Color, fadeMs(show.scenes[scene]));
        }
      }
    }
  }
  for (FixtureLayers& fixture : layers_) {
    for (Layer& changed : fixture) {
      if (isScene(changed.scene) && changed.player == kNoPlayer) {
        changed.player = playerFor(show, show.findScene(changed.scene));
      }
    }
  }
  stopUnusedPlayers();
  updateShares();
}

// The place of a deleted fixture may belong to another one now. That one starts
// in the dark.
void Engine::takePatch(const Show& show) {
  patch_ = show.patch;
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    const uint32_t id = patch_.has(i) ? show.fixtures[i].id : 0;
    if (fixtureIds_[i] == id) continue;
    fixtureIds_[i] = id;
    layers_[i] = {};
    isWhite_[i] = false;
    raw_[i] = FixtureState();
  }
}

// A fixture may have lost channels since they were chosen. These are left out,
// because they may belong to another one now.
void Engine::takeSwitches(const Show& show) {
  switches_ = {};
  for (size_t i = 0; i < show.switchCount; ++i) {
    const ShowSwitch& from = show.switches[i];
    SwitchOutput& to = switches_[i];
    to.id = from.id;
    for (size_t k = 0; k < from.channelCount; ++k) {
      const SwitchChannel& channel = from.channels[k];
      const size_t fixture = show.findFixture(channel.fixtureId);
      if (fixture == Show::kNotFound || channel.offset >= patch_.profile(fixture).footprint) {
        continue;
      }
      const size_t index = patch_.address(fixture).index() + channel.offset;
      to.channels[to.channelCount++] = {static_cast<uint16_t>(index), channel.value};
    }
  }
}

void Engine::refreshPlayers(const Show& show) {
  for (size_t p = 0; p < players_.size(); ++p) {
    ScenePlayer& player = players_[p];
    if (player.info().id == 0) continue;
    // A deleted scene continues until everything has faded to others.
    const size_t scene = show.findScene(player.info().id);
    if (scene == Show::kNotFound) continue;
    uses_.resolve(show, show.scenes[scene]);
    const SceneInfo& info = show.sceneInfo[scene];
    if (player.info().revision == info.revision && player.uses() == uses_) continue;

    for (size_t i = 0; i < kMaxFixtures; ++i) {
      for (const ScenePart part : kParts) {
        Layer& used = layer(i, part);
        if (used.player == p) {
          fadeFromFrozen(i, part, kReplaceFadeMs);
        } else if (used.previous == p) {
          player.render(i, part, frozen_[i]);
          used.previous = kNoPlayer;
        }
      }
    }
    player.replace(info, show.scenes[scene], uses_, beatClock_.time());
  }
}

// Continues with what is visible right now, even during another fade.
void Engine::fadeFromFrozen(size_t fixture, ScenePart part, uint32_t fadeMs) {
  Layer& changed = layer(fixture, part);
  copyPart(raw_[fixture], part, frozen_[fixture]);
  changed.previous = kNoPlayer;
  changed.fadeMs = fadeMs;
  changed.elapsedMs = 0;
}

void Engine::changeLayer(size_t fixture, ScenePart part, uint32_t scene, uint32_t fadeMs) {
  Layer& changed = layer(fixture, part);
  // Without a brightness, the light depends on whether there is a color.
  Layer& brightness = layer(fixture, ScenePart::Brightness);
  if (part == ScenePart::Color && isScene(changed.scene) != isScene(scene) &&
      brightness.scene == LayerTable::kNone) {
    fadeFromFrozen(fixture, ScenePart::Brightness, fadeMs);
  }
  if (changed.isFading() || changed.player == kNoPlayer) {
    fadeFromFrozen(fixture, part, fadeMs);
  } else {
    changed.previous = fadeMs > 0 ? changed.player : kNoPlayer;
    changed.fadeMs = fadeMs;
    changed.elapsedMs = 0;
  }
  changed.scene = scene;
  changed.player = kNoPlayer;
}

uint8_t Engine::findPlayer(uint32_t scene) const {
  for (size_t i = 0; i < players_.size(); ++i) {
    if (players_[i].info().id == scene) return static_cast<uint8_t>(i);
  }
  return kNoPlayer;
}

// The scene that is running already or, if it is not, a new start. The current
// layers never need more players than there are scenes.
uint8_t Engine::playerFor(const Show& show, size_t scene) {
  const SceneInfo& info = show.sceneInfo[scene];
  const uint8_t running = findPlayer(info.id);
  if (running != kNoPlayer) return running;
  uint8_t free = findPlayer(0);
  if (free == kNoPlayer) {
    stopUnusedPlayers();
    free = findPlayer(0);
  }
  if (free == kNoPlayer) {
    freezePrevious();
    stopUnusedPlayers();
    free = findPlayer(0);
  }
  uses_.resolve(show, show.scenes[scene]);
  players_[free].start(info, show.scenes[scene], uses_, beatClock_.time());
  return free;
}

void Engine::stopUnusedPlayers() {
  std::array<bool, kMaxScenes> isUsed{};
  for (const FixtureLayers& fixture : layers_) {
    for (const Layer& used : fixture) {
      if (used.player != kNoPlayer) isUsed[used.player] = true;
      if (used.previous != kNoPlayer) isUsed[used.previous] = true;
    }
  }
  for (size_t i = 0; i < players_.size(); ++i) {
    if (!isUsed[i]) players_[i].stop();
  }
}

void Engine::freezePrevious() {
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    for (const ScenePart part : kParts) {
      Layer& fading = layer(i, part);
      if (fading.previous == kNoPlayer) continue;
      players_[fading.previous].render(i, part, frozen_[i]);
      fading.previous = kNoPlayer;
    }
  }
}

void Engine::updateShares() {
  for (ScenePlayer& player : players_) player.clearShares();
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    const auto forEach = [&](const auto& action) {
      for (const ScenePart part : kParts) {
        const Layer& used = layer(i, part);
        for (const uint8_t p : {used.player, used.previous}) {
          if (p != kNoPlayer && players_[p].canFlash(i, part)) action(players_[p], part);
        }
      }
    };
    PartSet flashing{};
    forEach([&](const ScenePlayer&, ScenePart part) { flashing[static_cast<size_t>(part)] = true; });
    const auto count =
        static_cast<uint8_t>(std::count(flashing.begin(), flashing.end(), true));
    forEach([&](ScenePlayer& player, ScenePart part) { player.share(i, part, count); });
  }
}

// --- Rendering ---

bool Engine::isFading() const {
  return std::any_of(layers_.begin(), layers_.end(), [](const FixtureLayers& fixture) {
    return std::any_of(fixture.begin(), fixture.end(),
                       [](const Layer& used) { return used.isFading(); });
  });
}

void Engine::advance(uint32_t elapsedMs) {
  bool hasFinished = false;
  for (FixtureLayers& fixture : layers_) {
    for (Layer& fading : fixture) {
      if (!fading.isFading()) continue;
      fading.elapsedMs += std::min(elapsedMs, fading.fadeMs - fading.elapsedMs);  // cannot overflow
      if (!fading.isFading()) hasFinished = true;
    }
  }
  if (hasFinished) {
    for (FixtureLayers& fixture : layers_) {
      for (Layer& finished : fixture) {
        if (!finished.isFading()) finished.previous = kNoPlayer;
      }
    }
    stopUnusedPlayers();
    updateShares();
  }
  const EffectSpeed speed{baseSpeed_, tempoRule_.factor()};
  for (ScenePlayer& player : players_) {
    if (player.info().id == 0) continue;
    player.advance(elapsedMs, speed, config_.maxFlashHz, beatClock_.time());
  }
}

void Engine::renderDefault(size_t fixture, ScenePart part, FixtureState& state) const {
  const CapabilitySet capabilities = patch_.capabilities(fixture);
  copyPart(patch_.profile(fixture).restState(), part, state);
  const bool hasFilters = patch_.hasFilters(fixture);
  if (part == ScenePart::Color && hasFilters) {
    // White, even in the dark.
    for (const Capability color : {Capability::Red, Capability::Green, Capability::Blue}) {
      state.set(color, kFullValue);
    }
  } else if (part == ScenePart::Color && isWhite_[fixture]) {
    if (capabilities.has(Capability::White)) {
      state.set(Capability::White, kFullValue);
      return;
    }
    const bool hasRgb = capabilities.has(Capability::Red) || capabilities.has(Capability::Green) ||
                        capabilities.has(Capability::Blue);
    for (size_t i = 0; i < kCapabilityCount; ++i) {
      const auto capability = static_cast<Capability>(i);
      if (isEmitter(capability) && isRgb(capability) == hasRgb) state.set(capability, kFullValue);
    }
  } else if (part == ScenePart::Brightness) {
    const bool isOff = layer(fixture, part).scene == LayerTable::kOff;
    if (!isOff && isScene(layer(fixture, ScenePart::Color).scene)) {
      state.set(Capability::Dimmer, kFullValue);
    } else if (!canDim(capabilities) || (hasFilters && !capabilities.has(Capability::Dimmer))) {
      // Filters alone let some light through.
      state.set(Capability::Shutter, 0);
    }
  }
}

void Engine::renderFixture(size_t fixture) {
  FixtureState state;
  for (const ScenePart part : kParts) {
    const Layer& used = layer(fixture, part);
    if (used.player != kNoPlayer) {
      players_[used.player].render(fixture, part, state);
    } else {
      renderDefault(fixture, part, state);
    }
    if (!used.isFading()) continue;
    FixtureState from = frozen_[fixture];
    if (used.previous != kNoPlayer) players_[used.previous].render(fixture, part, from);
    // Filters only open when the light has faded out. Otherwise, it would turn
    // white on the way.
    const bool keepsColor = part == ScenePart::Color && used.player == kNoPlayer &&
                            !isWhite_[fixture] && patch_.hasFilters(fixture);
    const auto progress =
        keepsColor ? 0U
                   : static_cast<uint32_t>(uint64_t{used.elapsedMs} * kFadeEnd / used.fadeMs);
    blendPart(from, part, progress, state);
  }
  raw_[fixture] = state;
}

void Engine::update(uint32_t nowMs, const AudioFeatures& features) {
  const uint32_t elapsedMs = started_ ? nowMs - lastMs_ : 0;  // correct across the overflow
  started_ = true;
  lastMs_ = nowMs;

  const Tempo& tempo = tempoMemory_.update(features, config_.tempoSpeed.minConfidence);
  tempoRule_.update(tempo, elapsedMs);
  beatClock_.update(tempo, elapsedMs, config_.tempoSpeed.referenceBpm * baseSpeed_);
  advance(elapsedMs);

  const bool dark = blackout_ || master_ <= 0.0F;
  universe_.clear();  // fixtures may have moved to other addresses
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    FixtureState& state = output_[i];
    state = FixtureState();
    if (!patch_.has(i)) continue;
    renderFixture(i);
    state = raw_[i];
    if (dark) {
      turnOff(state, patch_.hasFilters(i));
    } else {
      const float dimmer = static_cast<float>(state.get(Capability::Dimmer)) * master_;
      state.set(Capability::Dimmer, static_cast<uint16_t>(std::lround(dimmer)));
    }
  }
  for (size_t i = 0; i < patch_.size(); ++i) patch_.write(i, output_, universe_);
  if (!blackout_) renderSwitches();
}

void Engine::renderSwitches() {
  for (const uint32_t id : switchesOn_.ids()) {
    for (const SwitchOutput& output : switches_) {
      if (id == 0 || output.id != id) continue;
      for (size_t i = 0; i < output.channelCount; ++i) {
        universe_.set(output.channels[i].index, output.channels[i].value);
      }
    }
  }
}

}  // namespace uniglow
