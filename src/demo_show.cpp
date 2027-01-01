// SPDX-License-Identifier: GPL-3.0-or-later
#include "demo_show.h"

namespace uniglow {

namespace {

constexpr size_t kScenesPerPart = 2;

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

uint32_t addPair(Show& show, const FixtureProfile& profile, uint32_t address, const char* name) {
  const size_t index = show.groupCount++;
  show.groupInfo[index].id = static_cast<uint32_t>(index + 1);
  show.groups[index].name.set(name);
  for (uint32_t i = 0; i < 2; ++i) {
    const size_t fixture = show.patch.size();
    show.patch.add(profile, *DmxAddress::fromNumber(address + i * profile.footprint));
    show.fixtures[fixture].id = static_cast<uint32_t>(fixture + 1);
    show.groups[index].add(fixture);
  }
  return show.groupInfo[index].id;
}

Scene& addScene(Show& show, const char* name, ScenePart part, uint32_t heads, uint32_t pars) {
  const size_t index = show.sceneCount++;
  show.sceneInfo[index].id = static_cast<uint32_t>(index + 1);
  Scene& scene = show.scenes[index];
  scene.name.set(name);
  scene.control(part);
  scene.targetCount = 2;
  scene.targets[0].id = heads;
  scene.targets[1].id = pars;
  for (size_t i = 0; i < scene.targetCount; ++i) {
    scene.targets[i].isGroup = true;
    scene.targets[i].base.set(Capability::Dimmer, kFullValue);
  }
  return scene;
}

void addColors(Scene& scene, Rgb first, Rgb second, uint16_t wheelSlot) {
  scene.gradientCount = 1;
  scene.gradients[0].colors[0] = first;
  scene.gradients[0].colors[1] = second;
  scene.gradients[0].colorCount = 2;
  scene.gradients[0].spread = Spread::Alternate;
  scene.targets[0].base.set(Capability::ColorWheel, wheelSlot).set(Capability::Gobo, wheelSlot);
  scene.targets[1].gradient = 0;
  scene.control(ScenePart::Beam);  // for the gobo
}

void addMovement(Scene& scene, MovementShape shape, float width) {
  scene.movementCount = 1;
  scene.movements[0].shape = shape;
  scene.movements[0].width = width;
  scene.movements[0].height = 15.0F;
  scene.movements[0].spread = Spread::Alternate;
  scene.targets[0].movement = 0;
}

}  // namespace

DemoShow::DemoShow() {
  const uint32_t heads = addPair(show_, kMovingHead, 1, "Heads");
  const uint32_t pars = addPair(show_, kPar, 21, "PARs");
  addColors(addScene(show_, "Sunset", ScenePart::Color, heads, pars), {65535, 0, 0},
            {65535, 30000, 0}, 0);
  addColors(addScene(show_, "Ocean", ScenePart::Color, heads, pars), {0, 0, 65535},
            {0, 50000, 40000}, 60);
  addScene(show_, "Full", ScenePart::Brightness, heads, pars);
  Scene& breathe = addScene(show_, "Breathe", ScenePart::Brightness, heads, pars);
  breathe.dimmerCount = 1;
  breathe.dimmers[0].low = kFullValue / 5;
  breathe.targets[0].dimmer = breathe.targets[1].dimmer = 0;
  addMovement(addScene(show_, "Circle", ScenePart::Movement, heads, pars), MovementShape::Circle,
              15.0F);
  addMovement(addScene(show_, "Eight", ScenePart::Movement, heads, pars), MovementShape::Eight,
              30.0F);
}

const char* DemoShow::sceneName(ScenePart part) const {
  const size_t scene = show_.findScene(layers_.get(0, part));
  return scene == Show::kNotFound ? "" : show_.scenes[scene].name.c_str();
}

void DemoShow::update(uint32_t nowMs) {
  if (!started_) startMs_ = nowMs;
  const bool isFirst = !started_;
  started_ = true;

  // The music repeats: 12 s at 120 BPM, 12 s at 160 BPM, 8 s of silence.
  const uint32_t elapsedMs = nowMs - startMs_;
  const uint32_t position = elapsedMs % 32000;
  music_.setBpm(position < 12000 ? 120.0F : 160.0F);
  music_.setSilence(position >= 24000);

  // Color, brightness and movement take turns, and the others continue.
  constexpr uint32_t kStepMs = 5000;
  const uint32_t step = elapsedMs / kStepMs;
  constexpr uint32_t kParts = 3;
  for (uint32_t part = 0; part < kParts; ++part) {
    const uint32_t changes = (step + kParts - 1 - part) / kParts;
    startScene(layers_, show_, part * kScenesPerPart + changes % kScenesPerPart);
  }

  engine_.sync(show_, layers_, isFirst);
  features_ = music_.update(nowMs);
  engine_.update(nowMs, features_);
}

}  // namespace uniglow
