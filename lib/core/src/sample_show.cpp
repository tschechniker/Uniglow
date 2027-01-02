// SPDX-License-Identifier: GPL-3.0-or-later
#include <initializer_list>
#include <new>
#include <type_traits>
#include <utility>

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
  profile.footprint = 13;
  profile.mappingCount = 11;
  profile.mappings[0] = {Capability::Pan, 0, 1};
  profile.mappings[1] = {Capability::Tilt, 2, 3};
  profile.mappings[2] = {Capability::Dimmer, 4};
  profile.mappings[3] = {Capability::Shutter, 5};
  profile.mappings[4] = {Capability::Red, 6};
  profile.mappings[5] = {Capability::Green, 7};
  profile.mappings[6] = {Capability::Blue, 8};
  profile.mappings[7] = {Capability::Gobo, 9};
  profile.mappings[8] = {Capability::GoboRotation, 10};
  profile.mappings[9] = {Capability::Prism, 11};
  profile.mappings[10] = {Capability::Zoom, 12};
  const std::pair<const char*, uint8_t> gobos[] = {
      {"Open", 0}, {"Stars", 40}, {"Rings", 80}, {"Spirals", 120}};
  for (const auto& [name, value] : gobos) {
    Gobo& gobo = profile.gobos[profile.goboCount++];
    gobo.name.set(name);
    gobo.value = value;
  }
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
  // In place, because a temporary scene is too large for the stack of the ESP32.
  static_assert(std::is_trivially_destructible_v<Scene>);
  new (&scene) Scene();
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

Movement& addMovement(Scene& scene, MovementShape shape, float width, float height) {
  Movement& movement = scene.movements[0];
  scene.movementCount = 1;
  movement.shape = shape;
  movement.width = width;
  movement.height = height;
  movement.beatsPerCycle = 16;
  movement.spread = Spread::Alternate;
  for (size_t i = 0; i < scene.targetCount; ++i) scene.targets[i].movement = 0;
  scene.fadeBeats = 4;
  return movement;
}

BeamEffect& addBeamEffect(Scene& scene, Capability capability, uint16_t beats) {
  BeamEffect& beam = scene.beams[scene.beamCount++];
  beam.capability = capability;
  beam.beatsPerCycle = beats;
  scene.fadeBeats = 4;
  return beam;
}

BeamEffect& addGobos(Scene& scene, uint16_t beats) {
  BeamEffect& beam = addBeamEffect(scene, Capability::Gobo, beats);
  for (const char* gobo : {"Stars", "Rings", "Spirals"}) {
    Name name;
    name.set(gobo);
    scene.addGobo(beam, name);
  }
  return beam;
}

// The zoom is between 0 for narrow and 1 for wide.
SceneTarget& shapeBeam(Scene& scene, float zoom) {
  scene.fadeBeats = 4;
  return scene.targets[0].choose(Capability::Zoom,
                                 static_cast<uint16_t>(zoom * static_cast<float>(kFullValue)));
}

SceneTarget& chooseGobo(Scene& scene, const char* gobo) {
  Name name;
  name.set(gobo);
  scene.chooseGobo(scene.targets[0], name);
  return scene.targets[0];
}

}  // namespace

void fillSampleShow(Show& show) {
  // One after the other, because they are large for the stack of a small device.
  {
    FixtureProfile spot;
    fillSpot(spot);
    addFixture(show, spot, 1, "Spot 1");
    addFixture(show, spot, 5, "Spot 2");
  }
  {
    FixtureProfile head;
    fillHead(head);
    addFixture(show, head, 11, "Head 1");
    addFixture(show, head, 24, "Head 2");
  }
  const uint32_t spots = addGroup(show, "Spots", {0, 1});
  const uint32_t heads = addGroup(show, "Heads", {2, 3});

  // For each part, the automation has at least two scenes for each kind of music.
  const EnergySet calm{true, false, false};
  const EnergySet normal{false, true, false};
  const EnergySet strong{false, false, true};
  const auto addScene = [&](const char* name, ScenePart part, const EnergySet& energy) -> Scene& {
    const bool onlyHeads = part == ScenePart::Movement || part == ScenePart::Beam;
    Scene& scene = onlyHeads ? uniglow::addScene(show, name, part, {heads})
                             : uniglow::addScene(show, name, part, {spots, heads});
    scene.automation.energy = energy;
    return scene;
  };

  addGradient(addScene("Sunset", ScenePart::Color, normal), color(0xFF1800), color(0xFF8400));
  addGradient(addScene("Ocean", ScenePart::Color, normal), color(0x0020FF), color(0x00D6A4))
      .beatsPerColor = 2;
  Scene& white = addScene("Warm white", ScenePart::Color, calm);
  addGradient(white, color(0xFFAC4E), {}).colorCount = 1;
  white.gradients[0].beatsPerColor = 0;

  addScene("Full", ScenePart::Brightness, normal).fadeMs = 500;
  addDimmer(addScene("Breathe", ScenePart::Brightness, calm), DimmerShape::Sine, 8).low =
      kFullValue / 10;
  addDimmer(addScene("Chase", ScenePart::Brightness, strong), DimmerShape::Chase, 1).fade =
      kFullValue / 2;

  addMovement(addScene("Circle", ScenePart::Movement, normal), MovementShape::Circle, 15.0F, 15.0F);
  addMovement(addScene("Eight", ScenePart::Movement, normal), MovementShape::Eight, 30.0F, 15.0F);
  addMovement(addScene("Sway", ScenePart::Movement, calm), MovementShape::Line, 30.0F, 0.0F)
      .beatsPerCycle = 0;

  addGradient(addScene("Dusk", ScenePart::Color, calm), color(0x2800A0), color(0x90206C))
      .beatsPerColor = 16;
  addGradient(addScene("Neon", ScenePart::Color, strong), color(0xFF0090), color(0x00E0FF))
      .beatsPerColor = 1;
  ColorGradient& party =
      addGradient(addScene("Party", ScenePart::Color, strong), color(0xFF0000), color(0x00FF20));
  party.colors[2] = color(0x0030FF);
  party.colors[3] = color(0xFFC000);
  party.colorCount = 4;
  party.beatsPerColor = 1;

  Scene& glow = addScene("Glow", ScenePart::Brightness, calm);
  for (size_t i = 0; i < glow.targetCount; ++i) {
    glow.targets[i].base.set(Capability::Dimmer, kFullValue / 3);
  }
  DimmerEffect& wave =
      addDimmer(addScene("Wave", ScenePart::Brightness, normal), DimmerShape::Sine, 4);
  wave.low = kFullValue / 4;
  wave.spread = Spread::Row;
  addDimmer(addScene("Pulse", ScenePart::Brightness, strong), DimmerShape::RampDown, 1).low =
      kFullValue / 10;

  addMovement(addScene("Drift", ScenePart::Movement, calm), MovementShape::Circle, 10.0F, 10.0F)
      .beatsPerCycle = 64;
  addMovement(addScene("Star", ScenePart::Movement, strong), MovementShape::Star, 25.0F, 25.0F)
      .beatsPerCycle = 8;
  addMovement(addScene("Sweep", ScenePart::Movement, strong), MovementShape::Line, 35.0F, 0.0F)
      .beatsPerCycle = 4;

  // For each kind of music, one scene is fixed and one has effects.
  addBeamEffect(addScene("Swell", ScenePart::Beam, calm), Capability::Zoom, 32).low =
      kFullValue / 5;
  Scene& stars = addScene("Stars", ScenePart::Beam, calm);
  shapeBeam(stars, 0.6F);
  chooseGobo(stars, "Stars").choose(Capability::GoboRotation, kFullValue / 10);
  shapeBeam(addScene("Narrow", ScenePart::Beam, normal), 0.1F);
  Scene& parade = addScene("Gobo parade", ScenePart::Beam, normal);
  addGobos(parade, 8).spread = Spread::Alternate;
  shapeBeam(parade, 0.5F).choose(Capability::GoboRotation, kFullValue / 10);
  shapeBeam(addScene("Needles", ScenePart::Beam, strong), 0.0F).choose(Capability::Prism, 1);
  Scene& burst = addScene("Burst", ScenePart::Beam, strong);
  addGobos(burst, 2).order = GoboOrder::Random;
  addBeamEffect(burst, Capability::Zoom, 2).shape = DimmerShape::RampDown;
  addBeamEffect(burst, Capability::Prism, 4);
}

}  // namespace uniglow
