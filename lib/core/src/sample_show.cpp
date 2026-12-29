// SPDX-License-Identifier: GPL-3.0-or-later
#include <initializer_list>

#include "uniglow/show.h"

namespace uniglow {

namespace {

constexpr uint32_t kFirstRevision = 1;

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

uint32_t addGroup(Show& show, const char* name, std::initializer_list<size_t> fixtures) {
  const size_t index = show.groupCount++;
  show.groupInfo[index] = {static_cast<uint32_t>(index + 1), kFirstRevision};
  show.groups[index] = FixtureGroup();
  show.groups[index].name.set(name);
  for (const size_t fixture : fixtures) show.groups[index].add(fixture);
  return show.groupInfo[index].id;
}

Scene& addScene(Show& show, const char* name, ScenePart part,
                std::initializer_list<uint32_t> groups) {
  const size_t index = show.sceneCount++;
  show.sceneInfo[index] = {static_cast<uint32_t>(index + 1), kFirstRevision};
  Scene& scene = show.scenes[index];
  scene = Scene();
  scene.name.set(name);
  scene.control(part);
  scene.automation.enabled = true;
  for (const uint32_t group : groups) {
    SceneTarget& target = scene.targets[scene.targetCount++];
    target.isGroup = true;
    target.id = group;
    if (part == ScenePart::Brightness) target.base.set(Capability::Dimmer, kFullValue);
  }
  return scene;
}

ColorGradient& addGradient(Scene& scene, Rgb first, Rgb second) {
  ColorGradient& gradient = scene.gradients[0];
  scene.gradientCount = 1;
  gradient.colors[0] = first;
  gradient.colors[1] = second;
  gradient.colorCount = 2;
  gradient.beatsPerColor = 4;
  gradient.spread = Spread::Alternate;
  for (size_t i = 0; i < scene.targetCount; ++i) scene.targets[i].gradient = 0;
  scene.fadeBeats = 4;
  return gradient;
}

DimmerEffect& addDimmer(Scene& scene, DimmerShape shape, uint16_t beats) {
  DimmerEffect& dimmer = scene.dimmers[0];
  scene.dimmerCount = 1;
  dimmer.shape = shape;
  dimmer.beatsPerCycle = beats;
  for (size_t i = 0; i < scene.targetCount; ++i) scene.targets[i].dimmer = 0;
  scene.fadeMs = 500;
  return dimmer;
}

Movement& addMovement(Scene& scene, MovementShape shape, uint16_t panRadius, uint16_t tiltRadius) {
  Movement& movement = scene.movements[0];
  scene.movementCount = 1;
  movement.shape = shape;
  movement.panRadius = panRadius;
  movement.tiltRadius = tiltRadius;
  movement.beatsPerCycle = 16;
  movement.spread = Spread::Alternate;
  for (size_t i = 0; i < scene.targetCount; ++i) scene.targets[i].movement = 0;
  scene.fadeBeats = 4;
  return movement;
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
  const uint32_t spots = addGroup(show, "Spots", {0, 1});
  const uint32_t heads = addGroup(show, "Heads", {2, 3});

  addGradient(addScene(show, "Sunset", ScenePart::Color, {spots, heads}), color(0xFF1800),
              color(0xFF8400));
  addGradient(addScene(show, "Ocean", ScenePart::Color, {spots, heads}), color(0x0020FF),
              color(0x00D6A4))
      .beatsPerColor = 2;
  Scene& white = addScene(show, "Warm white", ScenePart::Color, {spots, heads});
  addGradient(white, color(0xFFAC4E), {}).colorCount = 1;
  white.gradients[0].beatsPerColor = 0;

  addScene(show, "Full", ScenePart::Brightness, {spots, heads}).fadeMs = 500;
  addDimmer(addScene(show, "Breathe", ScenePart::Brightness, {spots, heads}), DimmerShape::Sine, 4)
      .low = kFullValue / 10;
  addDimmer(addScene(show, "Chase", ScenePart::Brightness, {spots, heads}), DimmerShape::Chase, 1)
      .fade = kFullValue / 2;

  addMovement(addScene(show, "Circle", ScenePart::Movement, {heads}), MovementShape::Circle, 8000,
              4000);
  addMovement(addScene(show, "Eight", ScenePart::Movement, {heads}), MovementShape::Eight, 14000,
              6000);
  addMovement(addScene(show, "Sway", ScenePart::Movement, {heads}), MovementShape::Line, 12000, 0)
      .beatsPerCycle = 0;

  const auto setEnergy = [&](size_t scene, const EnergySet& energy) {
    show.scenes[scene].automation.energy = energy;
  };
  // Sunset and Ocean fit all music.
  setEnergy(2, {true, false, false});  // Warm white
  setEnergy(3, {false, true, true});   // Full
  setEnergy(4, {true, true, false});   // Breathe
  setEnergy(5, {false, false, true});  // Chase
  setEnergy(6, {false, true, true});   // Circle
  setEnergy(7, {false, false, true});  // Eight
  setEnergy(8, {true, true, false});   // Sway
}

}  // namespace uniglow
