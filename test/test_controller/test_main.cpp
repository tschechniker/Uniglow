// SPDX-License-Identifier: GPL-3.0-or-later
#include <pthread.h>
#include <unity.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>

#include "uniglow/controller.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static void test_sample_show_is_valid() {
  auto show = std::make_unique<Show>();
  fillSampleShow(*show);
  TEST_ASSERT_EQUAL_size_t(4, show->patch.size());
  TEST_ASSERT_EQUAL_size_t(2, show->groupCount);
  TEST_ASSERT_EQUAL_size_t(24, show->sceneCount);
  for (size_t i = 0; i < show->sceneCount; ++i) {
    TEST_ASSERT_TRUE(show->scenes[i].isValid());
    TEST_ASSERT_FALSE(show->scenes[i].name.view().empty());
    for (size_t k = 0; k < show->scenes[i].goboCount; ++k) {
      TEST_ASSERT_NOT_NULL(show->patch.profile(2).findGobo(show->scenes[i].gobos[k].view()));
    }
  }
  // For each part, the automation can change between scenes in all music.
  for (size_t part = 0; part < kScenePartCount; ++part) {
    for (size_t level = 0; level < kEnergyLevelCount; ++level) {
      int count = 0;
      for (size_t i = 0; i < show->sceneCount; ++i) {
        const Scene& scene = show->scenes[i];
        if (scene.parts[part] && scene.automation.enabled && scene.automation.energy[level]) ++count;
      }
      TEST_ASSERT_EQUAL_INT(2, count);
    }
  }
}

// Returns how many bytes of its stack a thread needs for the function.
static size_t stackUse(void* (*function)(void*), void* argument) {
  static constexpr size_t kSize = 1024 * 1024;
  static constexpr uint8_t kUnused = 0xA5;
  const auto measure = [&](void* (*start)(void*)) {
    std::vector<uint8_t> memory(kSize + 4096, kUnused);
    uint8_t* const stack = memory.data() + 4096 - reinterpret_cast<uintptr_t>(memory.data()) % 4096;
    pthread_attr_t attributes;
    pthread_t thread;
    TEST_ASSERT_EQUAL_INT(0, pthread_attr_init(&attributes));
    TEST_ASSERT_EQUAL_INT(0, pthread_attr_setstack(&attributes, stack, kSize));
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, &attributes, start, argument));
    TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, nullptr));
    pthread_attr_destroy(&attributes);
    const uint8_t* const used =
        std::find_if(stack, stack + kSize, [](uint8_t byte) { return byte != kUnused; });
    return static_cast<size_t>(stack + kSize - used);
  };
  const size_t empty = measure([](void*) -> void* { return nullptr; });
  const size_t all = measure(function);
  return all > empty ? all - empty : 0;
}

// The ESP32 creates the sample show whenever it starts, in a task with 8 KB of
// stack. A single scene on the stack already takes most of it.
static void test_sample_show_needs_little_stack() {
  auto show = std::make_unique<Show>();
  const size_t used = stackUse(
      [](void* argument) -> void* {
        fillSampleShow(*static_cast<Show*>(argument));
        return nullptr;
      },
      show.get());
  TEST_ASSERT_EQUAL_size_t(24, show->sceneCount);
  TEST_ASSERT_LESS_THAN_size_t(4096, used);
}

static void test_changes_reach_the_next_frame() {
  auto controller = std::make_unique<Controller>();
  controller->renderFrame(0);
  controller->renderFrame(3000);  // the first fade is over
  TEST_ASSERT_EQUAL_UINT8(255, controller->renderFrame(3025).get(0));

  LiveChange change;
  change.master = 0.5F;
  TEST_ASSERT_TRUE(controller->change(change));
  TEST_ASSERT_EQUAL_UINT8(128, controller->renderFrame(3050).get(0));
  change = {};
  change.blackout = true;
  TEST_ASSERT_TRUE(controller->change(change));
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(3075).get(0));
  TEST_ASSERT_EQUAL_FLOAT(0.5F, controller->live().master);

  change = {};
  change.blackout = false;
  TEST_ASSERT_TRUE(controller->change(change));
  TEST_ASSERT_TRUE(controller->startScene(2) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(2, controller->live().layers.get(0, ScenePart::Color));
  controller->renderFrame(3100);
  FrameSnapshot frame;
  controller->copyFrame(frame);
  TEST_ASSERT_TRUE(frame.fading);
  TEST_ASSERT_EQUAL_UINT32(6, frame.frame);
}

static void test_invalid_changes_have_no_effect() {
  auto controller = std::make_unique<Controller>();
  const uint32_t revision = controller->live().revisions.any;
  LiveChange invalid[9];
  invalid[0].master = -0.01F;
  invalid[1].master = 1.01F;
  invalid[2].master = NAN;
  invalid[3].speed = -0.1F;
  invalid[4].speed = Engine::kMaxBaseSpeed + 0.1F;
  invalid[5].speed = INFINITY;
  invalid[6].bpm = Controller::kMaxBpm + 1.0F;
  invalid[7].level = 1.1F;
  invalid[8].bpm = NAN;
  for (LiveChange& change : invalid) {
    change.blackout = true;
    TEST_ASSERT_FALSE(controller->change(change));
  }
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revisions.any);
  TEST_ASSERT_FALSE(controller->live().blackout);
}

static void test_simulated_music_can_be_controlled() {
  auto controller = std::make_unique<Controller>();
  LiveChange change;
  change.bpm = 90.0F;
  change.level = 0.5F;
  TEST_ASSERT_TRUE(controller->change(change));
  controller->renderFrame(0);
  FrameSnapshot frame;
  controller->copyFrame(frame);
  TEST_ASSERT_EQUAL_FLOAT(90.0F, frame.audio.bpm);
  TEST_ASSERT_EQUAL_FLOAT(0.5F, frame.audio.bass);
  change = {};
  change.silence = true;
  controller->change(change);
  controller->renderFrame(25);
  controller->copyFrame(frame);
  TEST_ASSERT_TRUE(frame.audio.silence);
}

// Most useful with the thread sanitizer.
static void test_threads_work_together() {
  auto controller = std::make_unique<Controller>();
  std::atomic<bool> stop{false};
  std::thread render([&] {
    for (uint32_t now = 0; !stop; now += 25) controller->renderFrame(now);
  });
  FrameSnapshot frame;
  for (uint32_t i = 0; i < 5000; ++i) {
    LiveChange change;
    change.master = static_cast<float>(i % 11) / 10.0F;
    TEST_ASSERT_TRUE(controller->change(change));
    TEST_ASSERT_TRUE(controller->startScene(1 + i % 24, i % 4 == 0 ? 0 : 1 + i % 2) ==
                     EditResult::Ok);
    if (i % 5 == 0) controller->requestNextLook();
    if (i % 7 == 0) controller->clearPart(static_cast<ScenePart>(i % kScenePartCount));
    TEST_ASSERT_TRUE(controller->live().master == *change.master);
    controller->copyFrame(frame);
    if (i % 50 == 0) {
      uint32_t scene = 1;
      TEST_ASSERT_TRUE(controller->duplicateScene(scene) == EditResult::Ok);
      TEST_ASSERT_TRUE(controller->startScene(scene) == EditResult::Ok);
      TEST_ASSERT_TRUE(controller->deleteScene(scene) == EditResult::Ok);
      FixtureDraft draft;
      draft.name.set("New");
      draft.address = *DmxAddress::fromNumber(400);
      draft.profile = controller->show().patch.profile(0);
      uint32_t fixture = 0;
      TEST_ASSERT_TRUE(controller->saveFixture(fixture, 0, draft) == EditResult::Ok);
      FixtureGroup group = controller->show().groups[0];
      TEST_ASSERT_TRUE(group.add(controller->show().findFixture(fixture)));
      uint32_t groupId = 1;
      TEST_ASSERT_TRUE(controller->saveGroup(groupId, controller->show().groupInfo[0].revision,
                                             group) == EditResult::Ok);
      TEST_ASSERT_TRUE(controller->deleteFixture(fixture) == EditResult::Ok);
    }
  }
  stop = true;
  render.join();
}

static void test_dmx_state_reaches_user_interfaces() {
  auto controller = std::make_unique<Controller>();
  controller->renderFrame(0);
  TEST_ASSERT_TRUE(controller->live().dmx == DmxState::Simulated);
  const uint32_t revision = controller->live().revisions.any;
  controller->setDmxState(DmxState::Failed);
  controller->renderFrame(25);
  TEST_ASSERT_TRUE(controller->live().dmx == DmxState::Failed);
  TEST_ASSERT_EQUAL_UINT32(revision + 1, controller->live().revisions.any);
  controller->renderFrame(50);
  TEST_ASSERT_EQUAL_UINT32(revision + 1, controller->live().revisions.any);
}

static void test_automation_changes_the_look() {
  auto controller = std::make_unique<Controller>();
  uint32_t now = 0;
  const auto run = [&](uint32_t seconds) {
    for (uint32_t i = 0; i < seconds * 40; ++i) controller->renderFrame(now += 25);
  };
  const auto color = [&] { return controller->live().layers.get(0, ScenePart::Color); };
  run(400);
  TEST_ASSERT_EQUAL_UINT32(1, color());  // manual at first

  LiveChange change;
  change.automatic = true;
  controller->change(change);
  run(80);
  TEST_ASSERT_TRUE(controller->startScene(1) == EditResult::Ok);
  change.bpm = 90.0F;
  change.level = 0.1F;  // calm
  controller->change(change);
  run(80);  // the choice of the user stays for a while
  TEST_ASSERT_EQUAL_UINT32(1, color());
  const uint32_t revision = controller->live().revisions.any;
  run(15);
  TEST_ASSERT_EQUAL_UINT32(3, color());
  TEST_ASSERT_GREATER_THAN_UINT32(revision, controller->live().revisions.any);
  FrameSnapshot frame;
  controller->requestNextLook();
  controller->renderFrame(now += 25);
  TEST_ASSERT_EQUAL_UINT32(10, color());
  controller->renderFrame(now += 25);
  controller->copyFrame(frame);
  TEST_ASSERT_TRUE(frame.fading);

  change = {};
  change.held = PartSet{true, false, false};
  controller->change(change);
  controller->requestNextLook();
  run(1);
  TEST_ASSERT_EQUAL_UINT32(10, color());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sample_show_is_valid);
  RUN_TEST(test_sample_show_needs_little_stack);
  RUN_TEST(test_changes_reach_the_next_frame);
  RUN_TEST(test_invalid_changes_have_no_effect);
  RUN_TEST(test_simulated_music_can_be_controlled);
  RUN_TEST(test_threads_work_together);
  RUN_TEST(test_dmx_state_reaches_user_interfaces);
  RUN_TEST(test_automation_changes_the_look);
  return UNITY_END();
}
