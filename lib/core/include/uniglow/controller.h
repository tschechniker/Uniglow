// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>

#include "uniglow/audio.h"
#include "uniglow/dmx.h"
#include "uniglow/engine.h"
#include "uniglow/jockey.h"
#include "uniglow/json.h"
#include "uniglow/layers.h"
#include "uniglow/show.h"
#include "uniglow/storage.h"

namespace uniglow {

// Grow with every change, so that user interfaces know what to load again.
struct Revisions {
  uint32_t any = 1;  // everything, including the live state
  uint32_t scenes = 1;
  uint32_t fixtures = 1;
  uint32_t groups = 1;
  uint32_t switches = 1;
  uint32_t settings = 1;
};

// What a user operates during a show.
struct LiveState {
  Revisions revisions;
  LayerTable layers;  // which scenes are visible where
  float master = 1.0F;
  float speed = 1.0F;
  bool blackout = false;
  // Not saved: after a restart, all switches are off.
  SwitchSet switchesOn;
  // Whether Uniglow changes scenes on its own, and which parts it leaves alone.
  bool automatic = false;
  PartSet held{};
  // The simulated music.
  float bpm = 120.0F;
  float level = 1.0F;
  bool silence = false;
  // Where the music comes from. Without an id, it is simulated.
  AudioSource audioSource;
  AudioState audioState = AudioState::Simulated;
  uint32_t audioSourcesRevision = 0;  // of the list of sources
  DmxState dmx = DmxState::Simulated;
};

struct LiveChange {
  std::optional<float> master;
  std::optional<float> speed;
  std::optional<bool> blackout;
  std::optional<bool> automatic;
  std::optional<PartSet> held;
  std::optional<float> bpm;
  std::optional<float> level;
  std::optional<bool> silence;
};

// The result of the latest frame, for display.
struct FrameSnapshot {
  uint32_t frame = 0;
  float speed = 0.0F;  // including the influence of the music
  bool fading = false;
  AudioFeatures audio;
  std::optional<EnergyLevel> energyLevel;  // see LightJockey
  FixtureStates states{};
  Universe universe;
};

enum class SwitchAction : uint8_t {
  On,
  Hold,  // still held, see Controller::kHoldMs
  Off,
};

enum class EditResult : uint8_t {
  Ok,
  NotFound,
  Conflict,  // someone else changed it in the meantime
  Full,
  Overlap,
  OutOfRange,
  Invalid,
  TooLarge,
  StorageFailed,
};

// The version of the stored documents. Must grow with every change, including
// new members. The document "format" contains {"format": <version>} and is the
// first one that is written. Uniglow leaves shows in versions that it cannot
// read alone.
constexpr uint32_t kStorageFormat = 17;
// The oldest version that is valid in the current one without a conversion.
// Version 5 only added channels with a fixed value, sections of fixtures and
// effects for whole fixtures, version 6 the source of the
// music, version 7 the automation, version 8 its limit for the
// sound, version 10 the degrees of fixtures and movements, version 11 switches,
// version 12 the range of dimmers, version 13 cyan, magenta and yellow,
// version 14 the functions of the beam, version 15 the beam in scenes,
// version 16 gobos with names, version 17 effects for the beam.
constexpr uint32_t kOldestStorageFormat = 4;
// As JSON. More than any scene that the interface creates for real lights, but
// so small that the flash has space for the largest number of them.
constexpr size_t kMaxSceneBytes = 25700;

enum class StorageState : uint8_t {
  None,  // there is no storage
  Ok,
  Unreadable,
  Older,  // written by an older version of Uniglow
  Newer,  // written by a newer one
};

// When the live state is saved. Shows are always saved at once.
struct LiveSavePolicy {
  uint32_t intervalMs = 2000;  // at least this long between two saves
  // For storage that wears out: wait until nobody has operated Uniglow for
  // this long. 0 turns it off.
  uint32_t quietMs = 0;
};

// Connects the two threads of Uniglow. The render thread computes frames and
// never waits: if the other thread holds the lock, it continues with what it
// has and picks up changes in a later frame. The API thread is the only one
// that changes the show. It holds the lock just to copy memory, never while it
// uses the storage.
//
// The object takes more than 700 KB and does not belong on a stack.
class Controller {
 public:
  static constexpr float kMinBpm = 40.0F;
  static constexpr float kMaxBpm = 240.0F;
  // A momentary switch goes off if nobody has confirmed for this long that it
  // is still held, so that fog does not continue after a lost connection.
  static constexpr uint32_t kHoldMs = 1500;

  // Starts with the sample show. Without storage, nothing is saved.
  Controller();
  Controller(const Controller&) = delete;
  Controller& operator=(const Controller&) = delete;

  // Loads the show or, if the storage is empty, saves the sample show. Damaged
  // documents are set aside. Returns false if the storage does not work or
  // belongs to another version. The sample show then runs without being saved,
  // and nothing in the storage is overwritten. Must be called before the
  // threads start.
  bool open(Storage& storage, const LiveSavePolicy& policy = {});

  // For a storage that could not even be opened.
  void setStorageUnreadable() { storageState_ = StorageState::Unreadable; }

  // For platforms that can listen to real music. Must be called before open().
  void setAudioSources(AudioSources& sources) { audioSources_ = &sources; }

  // --- Render thread ---

  // Computes the frame for this point in time. The result is valid until the
  // next call.
  const Universe& renderFrame(uint32_t nowMs);

  // Tells user interfaces with the next frame whether the lights receive it.
  void setDmxState(DmxState state) { dmxState_ = state; }

  // --- API thread ---

  // Applies everything or, if a value is invalid, nothing.
  bool change(const LiveChange& change);

  // Shows a scene on all its fixtures or, with the id of a group, only on those
  // in the group. All other scenes continue where they do not overlap.
  EditResult startScene(uint32_t id, uint32_t groupId = 0);

  // Ends all scenes for one part. The brightness is then off, also for colors.
  EditResult clearPart(ScenePart part, uint32_t groupId = 0);

  // Changes the look at once, like the automation would. The render thread
  // chooses the scenes with the next frame.
  void requestNextLook();

  // Operates a switch. Hold never turns on a switch that has gone off.
  EditResult operateSwitch(uint32_t id, SwitchAction action);

  // Listens to one of the audio sources or, without an id, to the simulation.
  // The current source can be chosen again, even if it is missing.
  EditResult selectAudioSource(std::string_view id);
  // Null if the platform has none.
  const AudioSources* audioSources() const { return audioSources_; }

  LiveState live() const;
  void copyFrame(FrameSnapshot& frame) const;
  const Show& show() const { return show_; }
  // False without storage: changes are lost when the program ends.
  bool savesShow() const { return storage_ != nullptr; }
  StorageState storageState() const { return storageState_; }

  // Working memory for texts, shared with the Api to save memory. Everything
  // that saves something overwrites the content.
  static constexpr size_t kTextBytes = 64 * 1024;
  char* textBuffer() { return text_.data(); }

  // Changes are saved first and only then become active. An id of 0 creates a
  // new entry, otherwise the revision must match. The id of the result is
  // returned in id. Scenes that are running show the changes at once.
  // New sections of a fixture join the groups of the first one.
  EditResult saveFixture(uint32_t& id, uint32_t revision, const FixtureDraft& draft);
  EditResult deleteFixture(uint32_t id);  // also from scenes, groups and switches
  EditResult saveScene(uint32_t& id, uint32_t revision, const Scene& scene);
  EditResult duplicateScene(uint32_t& id);
  EditResult deleteScene(uint32_t id);
  EditResult saveGroup(uint32_t& id, uint32_t revision, const FixtureGroup& group);
  EditResult deleteGroup(uint32_t id);  // also from scenes
  // Ignores the id and the revision in the draft. A switch with another mode than
  // before goes off.
  EditResult saveSwitch(uint32_t& id, uint32_t revision, const ShowSwitch& draft);
  EditResult deleteSwitch(uint32_t id);
  EditResult saveSettings(uint32_t revision, const EngineConfig& config);

  // Saves the live state if it has changed and the policy allows it. Call
  // regularly, and with force before the program ends.
  bool saveLiveState(uint32_t nowMs, bool force = false);

 private:
  void takeChanges();
  void releaseSwitches(uint32_t nowMs);
  void runAutomation(uint32_t nowMs);
  void publish();

  void useAudioSource(const AudioSource& source);
  void useSampleShow();
  bool saveSampleShow();
  bool isUnfinishedSampleShow();
  bool isStored(StorageKey key, const JsonWriter& expected);
  StorageState checkFormat();
  bool storeFormat();
  bool isEmpty();
  bool loadStorage();
  bool loadShow();
  bool loadLiveState(JsonDocument& document);
  template <typename Read>
  bool loadDocument(StorageKey key, JsonDocument& document, Read read);
  bool store(StorageKey key, const JsonWriter& json);
  JsonWriter writer() { return JsonWriter(text_.data(), kMaxJsonBytes); }
  bool storeScene(const SceneInfo& info, const Scene& scene);
  bool storeGroup(const GroupInfo& info, const FixtureGroup& group);
  // The ids of what will be deleted.
  struct IdList {
    std::array<uint32_t, kMaxSections> ids{};
    size_t count = 0;
  };
  bool storeScenesWithout(bool isGroup, const IdList& removed);
  bool storeGroupsWithout(const IdList& removed);
  bool storeSwitchesWithout(uint32_t fixtureId);
  bool storeSwitch(const ShowSwitch& entry);
  EditResult addSectionsToGroups(size_t fixture, size_t firstNew);
  bool storeSettings(const EngineConfig& config, uint32_t revision);
  bool storeLiveState(const LiveState& live);
  bool readLayers(const JsonValue& value, LayerTable& layers) const;
  // Only with the lock.
  void removeTargets(bool isGroup, const IdList& removed);
  void removeMembers(const IdList& removed);
  void useLayers(const LayerTable& layers);

  // Written by the API thread, with the lock.
  Show show_;

  // Shared, only with the lock.
  mutable std::mutex mutex_;
  LiveState live_;
  // When a momentary switch was last held, in the order of the show.
  struct SwitchHold {
    bool isNew = false;  // since the last frame
    uint32_t atMs = 0;
  };
  std::array<SwitchHold, kMaxSwitches> holds_{};
  bool layersChanged_ = false;
  bool showChanged_ = false;
  bool configChanged_ = false;
  bool audioSourceChanged_ = false;
  bool scenePicked_ = false;  // by a user
  bool nextLook_ = false;
  FrameSnapshot snapshot_;

  // API thread only.
  Storage* storage_ = nullptr;
  // Set before the threads start. Its functions say who may call them.
  AudioSources* audioSources_ = nullptr;
  uint32_t nextId_ = 1;
  StorageState storageState_ = StorageState::None;
  LiveSavePolicy policy_;
  uint32_t savedRevision_ = 0;
  uint32_t savedAtMs_ = 0;
  // Counts what a user does, unlike the revisions, which also count the state of
  // the DMX output.
  uint32_t operations_ = 0;
  uint32_t seenOperations_ = 0;
  uint32_t savedOperations_ = 0;
  uint32_t operatedAtMs_ = 0;
  Scene draft_;
  std::array<char, kTextBytes> text_{};

  // Render thread only.
  Engine engine_;
  LightJockey jockey_;
  SimulatedFeatures music_;
  bool isSimulated_ = true;
  AudioFeatures features_;
  uint32_t frame_ = 0;
  DmxState dmxState_ = DmxState::Simulated;
};

}  // namespace uniglow
