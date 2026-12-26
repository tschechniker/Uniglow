// SPDX-License-Identifier: GPL-3.0-or-later
#include "demo_show.h"

namespace uniglow {

namespace {

constexpr uint32_t kHalfCycle = 0x80000000U;

// Made-up fixtures, not the layout of a real product.
FixtureProfile makeMovingHead() {
  FixtureProfile profile;
  profile.footprint = 10;  // channels 9 and 10 are unused
  profile.mappingCount = 6;
  profile.mappings[0] = {Capability::Pan, 0, 1};
  profile.mappings[1] = {Capability::Tilt, 2, 3};
  profile.mappings[2] = {Capability::Dimmer, 4};
  profile.mappings[3] = {Capability::Shutter, 5};
  profile.mappings[4] = {Capability::ColorWheel, 6};
  profile.mappings[5] = {Capability::Gobo, 7};
  return profile;
}

FixtureProfile makePar() {
  FixtureProfile profile;
  profile.footprint = 7;
  profile.mappingCount = 7;
  profile.mappings[0] = {Capability::Dimmer, 0};
  profile.mappings[1] = {Capability::Red, 1};
  profile.mappings[2] = {Capability::Green, 2};
  profile.mappings[3] = {Capability::Blue, 3};
  profile.mappings[4] = {Capability::White, 4};
  profile.mappings[5] = {Capability::Amber, 5};
  profile.mappings[6] = {Capability::Uv, 6};
  return profile;
}

const FixtureProfile kMovingHead = makeMovingHead();
const FixtureProfile kPar = makePar();

// Fixtures 0 and 1 are moving heads, 2 and 3 are PARs.
Patch makePatch() {
  Patch patch;
  patch.add(kMovingHead, *DmxAddress::fromNumber(1));
  patch.add(kMovingHead, *DmxAddress::fromNumber(11));
  patch.add(kPar, *DmxAddress::fromNumber(21));
  patch.add(kPar, *DmxAddress::fromNumber(28));
  return patch;
}

// Scenes take several kilobytes. They are filled in place, because they would not
// fit on the stack of an ESP32 task.
void fillScene(Scene& scene, const char* name, Rgb first, Rgb second, uint16_t radius,
               float cyclesPerSecond, uint16_t wheelSlot) {
  scene.name = name;

  scene.gradientCount = 1;
  scene.gradients[0].colors[0] = first;
  scene.gradients[0].colors[1] = second;
  scene.gradients[0].colorCount = 2;
  scene.gradients[0].cyclesPerSecond = cyclesPerSecond;

  scene.movementCount = 1;
  scene.movements[0].panRadius = radius;
  scene.movements[0].tiltRadius = static_cast<uint16_t>(radius / 2);
  scene.movements[0].cyclesPerSecond = cyclesPerSecond;

  scene.assignmentCount = 4;
  for (uint8_t i = 0; i < 4; ++i) {
    FixtureAssignment& assignment = scene.assignments[i];
    const uint32_t offset = i % 2 == 0 ? 0 : kHalfCycle;
    assignment.fixture = i;
    assignment.base.set(Capability::Dimmer, kFullValue);
    if (i < 2) {
      assignment.movement = 0;
      assignment.movementOffset = offset;
      assignment.base.set(Capability::ColorWheel, wheelSlot).set(Capability::Gobo, wheelSlot);
    } else {
      assignment.gradient = 0;
      assignment.gradientOffset = offset;
    }
  }
}

void fillScenes(std::array<Scene, 3>& scenes) {
  fillScene(scenes[0], "Sunset", {65535, 0, 0}, {65535, 30000, 0}, 6000, 0.1F, 0);
  fillScene(scenes[1], "Ocean", {0, 0, 65535}, {0, 50000, 40000}, 12000, 0.2F, 60);
  fillScene(scenes[2], "Warm white", {}, {}, 3000, 0.05F, 120);

  Scene& white = scenes[2];
  for (size_t i = 2; i < 4; ++i) {
    white.assignments[i].gradient = FixtureAssignment::kNone;
    white.assignments[i].base.set(Capability::White, 40000).set(Capability::Amber, 20000);
  }
  white.followsTempo = false;
}

EngineConfig makeConfig() {
  EngineConfig config;
  config.beatScene.beats = 16;
  config.beatScene.minDurationMs = 5000;
  return config;
}

}  // namespace

DemoShow::DemoShow()
    : patch_(makePatch()),
      engine_(patch_, scenes_.data(), scenes_.size(), makeConfig()) {
  fillScenes(scenes_);
  engine_.selectScene(0);
}

void DemoShow::update(uint32_t nowMs) {
  if (!started_) startMs_ = nowMs;
  started_ = true;

  // The music repeats: 12 s at 120 BPM, 12 s at 160 BPM, 8 s of silence.
  const uint32_t position = (nowMs - startMs_) % 32000;
  music_.setBpm(position < 12000 ? 120.0F : 160.0F);
  music_.setSilence(position >= 24000);

  features_ = music_.update(nowMs);
  engine_.update(nowMs, features_);
}

}  // namespace uniglow
