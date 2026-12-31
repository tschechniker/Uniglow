// SPDX-License-Identifier: GPL-3.0-or-later
// Runs NvsStorage with the original NVS code of ESP-IDF on a simulated flash.
#include "platform/esp32/nvs_storage.h"

#include <algorithm>
#include <map>
#include <random>

#include "contract.h"
#include "simulated_flash.h"
#include "uniglow/controller.h"

using namespace uniglow;

namespace {

constexpr size_t kSmall = 16 * 4096;      // so that pages are reused often
constexpr size_t kReal = 0x200000;        // as in partitions.csv
// All limits used up, with names and numbers that need many characters.
constexpr size_t kLargestScene = 26300;
constexpr size_t kLargestFixture = 12000;
// The largest fixture uses 320 channels, so only one fits into the universe.
// The others stay below this size on average.
constexpr uint32_t kLargestFixtures = 1;
constexpr size_t kOtherFixture = 1698;
constexpr size_t kLargestGroup = 1000;
constexpr size_t kLargestSwitch = 2000;

std::mt19937 generator(1);

std::string randomText(size_t size) {
  std::string text(size, '\0');
  for (char& c : text) c = static_cast<char>('a' + generator() % 26);
  return text;
}

void testPowerFailureWhileWriting() {
  generator.seed(1);  // the number of failures does not depend on other tests
  flash.clear(kSmall);
  std::map<uint32_t, std::string> documents;
  const auto open = [] {
    auto storage = std::make_unique<NvsStorage>();
    CHECK(storage->open());
    return storage;
  };
  {
    const auto storage = open();
    for (uint32_t id = 1; id <= 4; ++id) {
      documents[id] = randomText(300 + id * 1500);
      CHECK(storage->write({StorageKind::Scene, id}, documents[id]));
    }
  }
  long failures = 0;
  long kept = 0;
  for (int round = 0; round < 80; ++round) {
    const uint32_t id = 1 + generator() % 4;
    const StorageKey key{StorageKind::Scene, id};
    const bool isRemoval = round % 10 == 9;
    const std::string next = isRemoval ? "" : randomText(100 + generator() % 9000);
    const auto change = [&](Storage& storage) {
      return isRemoval ? storage.remove(key) : storage.write(key, next);
    };
    const std::vector<uint8_t> before = flash.data;
    for (const bool tear : {false, true}) {
      for (long step = 0;; ++step) {
        flash.data = before;
        auto storage = open();
        flash.cutPowerAfter(step, tear);
        const bool confirmed = change(*storage);
        storage.reset();
        const bool wasCut = !flash.hasPower;
        flash.restorePower();
        if (!wasCut) break;
        ++failures;
        storage = open();
        for (const auto& [other, content] : documents) {
          const std::string text = readAll(*storage, {StorageKind::Scene, other});
          if (other == id) {
            CHECK(text == next || (text == content && !confirmed));
            kept += text == content ? 1 : 0;
          } else {
            CHECK(text == content);
          }
        }
        // It also keeps working.
        const std::string later = randomText(700);
        CHECK(storage->write(key, later));
        CHECK(readAll(*storage, key) == later);
      }
    }
    flash.data = before;
    CHECK(change(*open()));
    if (isRemoval) CHECK(open()->write(key, documents[id] = randomText(500)));
    else documents[id] = next;
  }
  CHECK(failures > 5000 && kept > 0 && kept < failures);
  std::printf("%ld power failures: %ld times the old content, otherwise the new one\n", failures,
              kept);
}

// From the first use of a blank flash to the sample show, and while editing.
void testPowerFailureWithController() {
  std::string sample;
  const auto load = [](NvsStorage& storage) {
    auto controller = std::make_unique<Controller>();
    CHECK(storage.open());
    CHECK(controller->open(storage));
    return controller;
  };
  long failures = 0;
  for (const bool tear : {false, true}) {
    for (long step = 0;; ++step) {
      flash.clear(kSmall);
      flash.cutPowerAfter(step, tear);
      {
        NvsStorage storage;
        auto controller = std::make_unique<Controller>();
        if (storage.open()) controller->open(storage);
      }
      const bool wasCut = !flash.hasPower;
      flash.restorePower();
      NvsStorage storage;
      const auto controller = load(storage);
      CHECK(controller->show().sceneCount == 18 && controller->show().groupCount == 2 &&
            controller->show().patch.size() == 4);
      if (!wasCut) break;
      ++failures;
    }
  }
  const std::vector<uint8_t> before = flash.data;
  for (long step = 0;; ++step) {
    flash.data = before;
    uint32_t id = 1;
    // Without power, nobody could have seen the answer.
    bool sawDeleted = false;
    bool sawCopied = false;
    {
      NvsStorage storage;
      const auto controller = load(storage);
      flash.cutPowerAfter(step, true);
      sawDeleted = controller->deleteFixture(2) == EditResult::Ok && flash.hasPower;
      sawCopied = controller->duplicateScene(id) == EditResult::Ok && flash.hasPower;
    }
    const bool wasCut = !flash.hasPower;
    flash.restorePower();
    NvsStorage storage;
    const auto controller = load(storage);
    const Show& show = controller->show();
    const bool isDeleted = show.findFixture(2) == Show::kNotFound;
    CHECK(isDeleted || !sawDeleted);
    CHECK(show.sceneCount == 19 || (show.sceneCount == 18 && !sawCopied));
    if (!wasCut) {
      CHECK(sawDeleted && sawCopied);
      break;
    }
    ++failures;
  }
  std::printf("%ld power failures with a whole show\n", failures);
}

void testForeignContentStays() {
  const auto isRefused = [] {
    const std::vector<uint8_t> before = flash.data;
    CHECK(!NvsStorage().open());
    CHECK(flash.steps == 0 && flash.data == before);
  };
  flash.clear(kReal);
  for (uint8_t& value : flash.data) value = static_cast<uint8_t>(generator());
  isRefused();
  flash.clear(kReal);
  flash.data[kReal - 1] = 0;
  isRefused();
  flash.clear(kReal);
  flash.data[0] = flash.data[4096] = 0;
  isRefused();
  flash.clear(kReal);
  flash.canRead = false;
  isRefused();
  flash.clear(0);  // no such partition
  isRefused();
}

void testUnchangedContentIsNotWritten() {
  flash.clear(kSmall);
  NvsStorage storage;
  CHECK(storage.open());
  const std::string text = randomText(5000);
  CHECK(storage.write({StorageKind::Live}, text));
  const long steps = flash.steps;
  CHECK(storage.write({StorageKind::Live}, text));
  CHECK(flash.steps == steps);
  std::string other = text;
  other.back() = '!';
  CHECK(storage.write({StorageKind::Live}, other));
  CHECK(flash.steps > steps && readAll(storage, {StorageKind::Live}) == other);
}

void testFullStorageKeepsEverything() {
  flash.clear(kSmall);
  std::vector<std::string> documents;
  auto storage = std::make_unique<NvsStorage>();
  CHECK(storage->open());
  const auto key = [](size_t i) {
    return StorageKey{StorageKind::Scene, static_cast<uint32_t>(i + 1)};
  };
  for (;;) {
    const std::string text = randomText(3000);
    if (!storage->write(key(documents.size()), text)) break;
    documents.push_back(text);
  }
  CHECK(documents.size() > 10);
  for (int round = 0; round < 2; ++round) {
    CHECK(!storage->write(key(0), randomText(20000)));
    CHECK(listAll(*storage, StorageKind::Scene).size() == documents.size());
    for (size_t i = 0; i < documents.size(); ++i) CHECK(readAll(*storage, key(i)) == documents[i]);
    storage = std::make_unique<NvsStorage>();
    CHECK(storage->open());
  }
  // Deleting something helps.
  CHECK(storage->remove(key(0)) && storage->remove(key(1)) && storage->remove(key(2)));
  CHECK(storage->write(key(0), randomText(3000)));
}

void testLargestShowFits() {
  flash.clear(kReal);
  NvsStorage storage;
  CHECK(storage.open());
  for (int i = 0; i < 6; ++i) {
    CHECK(storage.write({StorageKind::Settings}, randomText(kMaxJsonBytes)));
    CHECK(storage.quarantine({StorageKind::Settings}));
  }
  CHECK(storage.write({StorageKind::Settings}, randomText(300)));
  CHECK(storage.write({StorageKind::Live}, randomText(2500)));
  for (uint32_t id = 1; id <= kMaxSwitches; ++id) {
    CHECK(storage.write({StorageKind::Switch, id}, randomText(kLargestSwitch)));
  }
  for (uint32_t id = 1; id <= kMaxFixtures; ++id) {
    const size_t size = id <= kLargestFixtures ? kLargestFixture : kOtherFixture;
    CHECK(storage.write({StorageKind::Fixture, id}, randomText(size)));
  }
  for (uint32_t id = 1; id <= kMaxGroups; ++id) {
    CHECK(storage.write({StorageKind::Group, id}, randomText(kLargestGroup)));
  }
  for (uint32_t i = 0; i < 1000; ++i) {
    const std::string text = randomText(kLargestScene);
    const StorageKey key{StorageKind::Scene, i % uint32_t{kMaxScenes} + 1};
    CHECK(storage.write(key, text));
    CHECK(readAll(storage, key) == text);
  }
  std::printf("Replacing the largest scene 1000 times erased %ld of %zu sectors\n", flash.erases,
              kReal / 4096);
}

// The set-aside documents are limited, the latest ones remain.
void testQuarantineIsLimited() {
  flash.clear(kSmall);
  NvsStorage storage;
  CHECK(storage.open());
  for (int i = 0; i < 30; ++i) {
    CHECK(storage.write({StorageKind::Scene, 3}, "broken " + std::to_string(i)));
    CHECK(storage.quarantine({StorageKind::Scene, 3}));
  }
  nvs_handle_t handle = 0;
  CHECK(nvs_open_from_partition("show", "quarantine", NVS_READONLY, &handle) == ESP_OK);
  size_t count = 0;
  CHECK(nvs_get_used_entry_count(handle, &count) == ESP_OK);
  char text[32]{};
  size_t size = sizeof(text);
  CHECK(nvs_get_blob(handle, "30", text, &size) == ESP_OK);
  CHECK(std::string(text, size).find("\nbroken 29") != std::string::npos);
  CHECK(nvs_get_blob(handle, "27", text, &(size = sizeof(text))) == ESP_OK);
  CHECK(nvs_get_blob(handle, "26", text, &(size = sizeof(text))) == ESP_ERR_NVS_NOT_FOUND);
  nvs_close(handle);
}

// NVS erases a document if its bits have changed. The others must remain.
void testChangedBitsAffectOneDocument() {
  flash.clear(kSmall);
  const std::string marked = "marker" + randomText(2000);
  {
    NvsStorage storage;
    CHECK(storage.open());
    CHECK(storage.write({StorageKind::Scene, 1}, "one"));
    CHECK(storage.write({StorageKind::Scene, 2}, marked));
    CHECK(storage.write({StorageKind::Scene, 3}, "three"));
  }
  const auto place =
      std::search(flash.data.begin(), flash.data.end(), marked.begin(), marked.begin() + 20);
  CHECK(place != flash.data.end());
  *(place + 10) ^= 1;
  NvsStorage storage;
  CHECK(storage.open());
  CHECK(readAll(storage, {StorageKind::Scene, 1}) == "one");
  CHECK(readAll(storage, {StorageKind::Scene, 2}).empty());
  CHECK(readAll(storage, {StorageKind::Scene, 3}) == "three");
}

}  // namespace

int main() {
  flash.clear(kReal);
  std::unique_ptr<NvsStorage> storage;
  testContract([&]() -> Storage& {
    storage.reset();
    storage = std::make_unique<NvsStorage>();
    CHECK(storage->open());
    return *storage;
  });
  storage.reset();

  testForeignContentStays();
  testUnchangedContentIsNotWritten();
  testFullStorageKeepsEverything();
  testLargestShowFits();
  testQuarantineIsLimited();
  testChangedBitsAffectOneDocument();
  testPowerFailureWhileWriting();
  testPowerFailureWithController();
}
