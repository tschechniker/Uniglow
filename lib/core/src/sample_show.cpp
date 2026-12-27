// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/show.h"

namespace uniglow {

namespace {

constexpr uint32_t kHalfCycle = 0x80000000U;
constexpr size_t kFixtures = 4;
constexpr uint32_t kFirstRevision = 1;
constexpr size_t kFirstHead = 2;  // fixtures 0 and 1 are spots

// From 0xRRGGBB.
constexpr Rgb color(uint32_t rgb) {
  return {static_cast<uint16_t>((rgb >> 16 & 0xFF) * 257),
          static_cast<uint16_t>((rgb >> 8 & 0xFF) * 257), static_cast<uint16_t>((rgb & 0xFF) * 257)};
}

// Made-up fixtures, not the layout of a real product.
void fillSpot(FixtureProfile& profile) {
  profile.footprint = 4;
  profile.mappingCount = 4;
  profile.mappings[0] = {Capability::Dimmer, 0};
  profile.mappings[1] = {Capability::Red, 1};
  profile.mappings[2] = {Capability::Green, 2};
  profile.mappings[3] = {Capability::Blue, 3};
}

void fillHead(FixtureProfile& profile) {
  profile.footprint = 10;
  profile.mappingCount = 8;
  profile.mappings[0] = {Capability::Pan, 0, 1};
  profile.mappings[1] = {Capability::Tilt, 2, 3};
  profile.mappings[2] = {Capability::Dimmer, 4};
  profile.mappings[3] = {Capability::Shutter, 5};
  profile.mappings[4] = {Capability::Red, 6};
  profile.mappings[5] = {Capability::Green, 7};
  profile.mappings[6] = {Capability::Blue, 8};
  profile.mappings[7] = {Capability::Gobo, 9};
}

void addFixture(Show& show, const FixtureProfile& profile, uint32_t address, const char* name) {
  const size_t index = show.patch.size();
  if (show.patch.add(profile, *DmxAddress::fromNumber(address)) != PatchResult::Ok) return;
  show.fixtures[index].id = static_cast<uint32_t>(index + 1);
  show.fixtures[index].revision = kFirstRevision;
  show.fixtures[index].name.set(name);
}

// All fixtures share one gradient, the heads also one movement. The second
// fixture of each pair is half a cycle behind.
Scene& addScene(Show& show, const char* name, Rgb first, Rgb second, uint16_t radius,
                float cyclesPerSecond) {
  const size_t index = show.sceneCount++;
  show.sceneInfo[index].id = static_cast<uint32_t>(index + 1);
  show.sceneInfo[index].revision = kFirstRevision;
  Scene& scene = show.scenes[index];
  scene = Scene();
  scene.name.set(name);
  scene.gradientCount = 1;
  scene.gradients[0].colors[0] = first;
  scene.gradients[0].colors[1] = second;
  scene.gradients[0].colorCount = 2;
  scene.gradients[0].cyclesPerSecond = cyclesPerSecond;
  scene.movementCount = 1;
  scene.movements[0].panRadius = radius;
  scene.movements[0].tiltRadius = static_cast<uint16_t>(radius / 2);
  scene.movements[0].cyclesPerSecond = cyclesPerSecond;
  scene.assignmentCount = kFixtures;
  for (uint8_t i = 0; i < kFixtures; ++i) {
    FixtureAssignment& assignment = scene.assignments[i];
    assignment.fixture = i;
    assignment.base.set(Capability::Dimmer, kFullValue);
    assignment.gradient = 0;
    assignment.gradientOffset = i % 2 == 0 ? 0 : kHalfCycle;
    if (i >= kFirstHead) {
      assignment.movement = 0;
      assignment.movementOffset = assignment.gradientOffset;
    }
  }
  return scene;
}

void followBeats(Scene& scene, uint8_t beatsPerColor, uint16_t beatsPerCycle) {
  scene.fadeBeats = 4;
  scene.gradients[0].beatsPerColor = beatsPerColor;
  scene.movements[0].beatsPerCycle = beatsPerCycle;
}

}  // namespace

void fillSampleShow(Show& show) {
  FixtureProfile spot;
  FixtureProfile head;
  fillSpot(spot);
  fillHead(head);
  addFixture(show, spot, 1, "Spot 1");
  addFixture(show, spot, 5, "Spot 2");
  addFixture(show, head, 11, "Head 1");
  addFixture(show, head, 21, "Head 2");

  followBeats(addScene(show, "Sunset", color(0xFF1800), color(0xFF8400), 8000, 0.1F), 4, 16);
  followBeats(addScene(show, "Ocean", color(0x0020FF), color(0x00D6A4), 16000, 0.2F), 2, 8);
  Scene& white =
      addScene(show, "Warm white", color(0xFFAC4E), color(0xFFAC4E), 4000, 0.05F);
  white.followsTempo = false;

  // Scenes only change on their own once the user wants that.
  show.config.beatScene.enabled = false;
}

}  // namespace uniglow
