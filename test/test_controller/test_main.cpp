// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

#include "uniglow/controller.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static void test_sample_show_is_valid() {
  auto show = std::make_unique<Show>();
  fillSampleShow(*show);
  TEST_ASSERT_EQUAL_size_t(4, show->patch.size());
  TEST_ASSERT_EQUAL_size_t(3, show->sceneCount);
  for (size_t i = 0; i < show->sceneCount; ++i) {
    TEST_ASSERT_TRUE(show->scenes[i].isValid(show->patch.size()));
    TEST_ASSERT_FALSE(show->scenes[i].name.view().empty());
  }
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
  change.scene = 1;
  change.blackout = false;
  TEST_ASSERT_TRUE(controller->change(change));
  TEST_ASSERT_EQUAL_size_t(1, controller->live().scene);
  controller->renderFrame(3100);
  FrameSnapshot frame;
  controller->copyFrame(frame);
  TEST_ASSERT_TRUE(frame.fading);
  TEST_ASSERT_EQUAL_UINT32(6, frame.frame);
  TEST_ASSERT_EQUAL_size_t(1, controller->live().scene);
}

static void test_invalid_changes_have_no_effect() {
  auto controller = std::make_unique<Controller>();
  const uint32_t revision = controller->live().revisions.any;
  LiveChange invalid[9];
  invalid[0].scene = 3;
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
    change.scene = i % 3;
    change.master = static_cast<float>(i % 11) / 10.0F;
    TEST_ASSERT_TRUE(controller->change(change));
    TEST_ASSERT_EQUAL_size_t(i % 3, controller->live().scene);
    controller->copyFrame(frame);
    if (i % 50 == 0) {
      uint32_t scene = 1;
      TEST_ASSERT_TRUE(controller->duplicateScene(scene) == EditResult::Ok);
      TEST_ASSERT_TRUE(controller->deleteScene(scene) == EditResult::Ok);
      FixtureDraft draft;
      draft.name.set("New");
      draft.address = *DmxAddress::fromNumber(400);
      draft.profile = controller->show().patch.profile(0);
      uint32_t fixture = 0;
      TEST_ASSERT_TRUE(controller->saveFixture(fixture, 0, draft) == EditResult::Ok);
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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sample_show_is_valid);
  RUN_TEST(test_changes_reach_the_next_frame);
  RUN_TEST(test_invalid_changes_have_no_effect);
  RUN_TEST(test_simulated_music_can_be_controlled);
  RUN_TEST(test_threads_work_together);
  RUN_TEST(test_dmx_state_reaches_user_interfaces);
  return UNITY_END();
}
