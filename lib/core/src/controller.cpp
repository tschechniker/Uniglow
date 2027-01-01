// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/controller.h"

#include <algorithm>
#include <memory>

#include "uniglow/show_json.h"

namespace uniglow {

namespace {

// Far more than anyone will create, and far from an overflow.
constexpr uint32_t kMaxStoredId = 1000000000;

// Also rejects NaN.
bool isWithin(float value, float low, float high) { return value >= low && value <= high; }

bool isAllowed(const std::optional<float>& value, float low, float high) {
  return !value || isWithin(*value, low, high);
}

uint32_t readRevision(const JsonValue& value) {
  uint32_t revision = 0;
  return value["revision"].get(revision) && revision > 0 ? revision : 1;
}

template <typename T, size_t N>
void eraseAt(std::array<T, N>& entries, size_t count, size_t index) {
  const auto begin = entries.begin();
  std::copy(begin + static_cast<std::ptrdiff_t>(index) + 1,
            begin + static_cast<std::ptrdiff_t>(count),
            begin + static_cast<std::ptrdiff_t>(index));
}

// Appends a number and shortens the name if necessary, without cutting a
// character into pieces.
void setCopyName(Name& name) {
  constexpr std::string_view kSuffix = " 2";
  char buffer[Name::kMaxBytes];
  const std::string_view old = name.view();
  size_t length = std::min(old.size(), sizeof(buffer) - kSuffix.size());
  while (length > 0 && !isUtf8(old.substr(0, length))) --length;
  char* const end = std::copy_n(old.data(), length, buffer);
  std::copy(kSuffix.begin(), kSuffix.end(), end);
  name.set({buffer, length + kSuffix.size()});
}

}  // namespace

Controller::Controller() { useSampleShow(); }

// At first and after a failed attempt to load another one.
void Controller::useSampleShow() {
  show_.clear();
  fillSampleShow(show_);
  show_.config = EngineConfig();
  // The sample show counts the ids of fixtures, groups and scenes from 1.
  nextId_ = static_cast<uint32_t>(
                std::max({show_.patch.size(), show_.groupCount, show_.sceneCount})) + 1;
  live_.layers = LayerTable();
  startFirstScenes(live_.layers, show_);
  live_.master = live_.speed = 1.0F;
  live_.blackout = live_.automatic = false;
  live_.held = {};
  live_.switchesOn = {};
  useAudioSource({});
  live_.revisions.settings = 1;
  ++live_.revisions.any;
  layersChanged_ = showChanged_ = configChanged_ = true;
}

// --- Render thread ---

const Universe& Controller::renderFrame(uint32_t nowMs) {
  const std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  const bool available = lock.owns_lock();
  if (available) {
    releaseSwitches(nowMs);
    takeChanges();
  }
  if (isSimulated_) {
    features_ = music_.update(nowMs);
  } else {
    audioSources_->read(features_);
  }
  engine_.update(nowMs, features_);
  ++frame_;
  if (available) {
    runAutomation(nowMs);
    publish();
  }
  return engine_.universe();
}

void Controller::takeChanges() {
  if (configChanged_) engine_.setConfig(show_.config);
  if (showChanged_ || layersChanged_) engine_.sync(show_, live_.layers, showChanged_);
  if (audioSourceChanged_) {
    features_ = {};
    engine_.forgetTempo();
  }
  showChanged_ = layersChanged_ = configChanged_ = audioSourceChanged_ = false;

  engine_.setMaster(live_.master);
  engine_.setBaseSpeed(live_.speed);
  engine_.setBlackout(live_.blackout);
  engine_.setSwitches(live_.switchesOn);
  music_.setBpm(live_.bpm);
  music_.setLevel(live_.level);
  music_.setSilence(live_.silence);
  isSimulated_ = live_.audioSource.id.isEmpty();
}

// Ends momentary switches that nobody holds any more. Only this thread knows the
// time.
void Controller::releaseSwitches(uint32_t nowMs) {
  for (size_t i = 0; i < show_.switchCount; ++i) {
    const ShowSwitch& entry = show_.switches[i];
    if (entry.mode != SwitchMode::Momentary || !live_.switchesOn.has(entry.id)) continue;
    SwitchHold& hold = holds_[i];
    if (hold.isNew) {
      hold = {false, nowMs};
    } else if (nowMs - hold.atMs >= kHoldMs) {  // correct across the overflow
      live_.switchesOn.set(entry.id, false);
      ++live_.revisions.any;
    }
  }
}

// Without the lock, the automation waits for the next frame.
void Controller::runAutomation(uint32_t nowMs) {
  if (scenePicked_) jockey_.keepLook();
  if (nextLook_) jockey_.requestNextLook();
  scenePicked_ = nextLook_ = false;
  jockey_.setAutomatic(live_.automatic);
  if (jockey_.update(nowMs, features_, engine_.tempo(), show_, live_.held, live_.layers)) {
    layersChanged_ = true;
    ++live_.revisions.any;
  }
}

void Controller::publish() {
  if (live_.dmx != dmxState_) {
    live_.dmx = dmxState_;
    ++live_.revisions.any;
  }
  if (audioSources_) {
    const AudioState state = isSimulated_ ? AudioState::Simulated : audioSources_->state();
    const uint32_t revision = audioSources_->revision();
    if (live_.audioState != state || live_.audioSourcesRevision != revision) {
      live_.audioState = state;
      live_.audioSourcesRevision = revision;
      ++live_.revisions.any;
    }
  }
  snapshot_.frame = frame_;
  snapshot_.speed = engine_.speed();
  snapshot_.fading = engine_.isFading();
  snapshot_.audio = features_;
  snapshot_.energyLevel = jockey_.energyLevel();
  // Shows the tempo that the light follows, also while the music has no clear beat.
  if (engine_.tempo().exists()) snapshot_.audio.bpm = engine_.tempo().bpm;
  snapshot_.states = engine_.states();
  snapshot_.universe = engine_.universe();
}

// --- Live state ---

bool Controller::change(const LiveChange& change) {
  if (!isAllowed(change.master, 0.0F, 1.0F)) return false;
  if (!isAllowed(change.speed, 0.0F, Engine::kMaxBaseSpeed)) return false;
  if (!isAllowed(change.bpm, kMinBpm, kMaxBpm)) return false;
  if (!isAllowed(change.level, 0.0F, 1.0F)) return false;

  const std::lock_guard<std::mutex> lock(mutex_);
  if (change.master || change.speed || change.blackout || change.automatic || change.held) {
    ++operations_;
  }
  live_.master = change.master.value_or(live_.master);
  live_.speed = change.speed.value_or(live_.speed);
  live_.blackout = change.blackout.value_or(live_.blackout);
  live_.automatic = change.automatic.value_or(live_.automatic);
  live_.held = change.held.value_or(live_.held);
  live_.bpm = change.bpm.value_or(live_.bpm);
  live_.level = change.level.value_or(live_.level);
  live_.silence = change.silence.value_or(live_.silence);
  ++live_.revisions.any;
  return true;
}

void Controller::useLayers(const LayerTable& layers) {
  live_.layers = layers;
  layersChanged_ = true;
  ++live_.revisions.any;
}

EditResult Controller::startScene(uint32_t id, uint32_t groupId) {
  const size_t scene = show_.findScene(id);
  const size_t group = groupId == 0 ? kAllGroups : show_.findGroup(groupId);
  if (scene == Show::kNotFound || (groupId != 0 && group == Show::kNotFound)) {
    return EditResult::NotFound;
  }
  ++operations_;
  // The automation changes the layers as well.
  const std::lock_guard<std::mutex> lock(mutex_);
  LayerTable layers = live_.layers;
  uniglow::startScene(layers, show_, scene, group);
  useLayers(layers);
  scenePicked_ = true;
  return EditResult::Ok;
}

EditResult Controller::clearPart(ScenePart part, uint32_t groupId) {
  const size_t group = groupId == 0 ? kAllGroups : show_.findGroup(groupId);
  if (groupId != 0 && group == Show::kNotFound) return EditResult::NotFound;
  ++operations_;
  const std::lock_guard<std::mutex> lock(mutex_);
  LayerTable layers = live_.layers;
  uniglow::clearPart(layers, show_, part, group);
  useLayers(layers);
  scenePicked_ = true;
  return EditResult::Ok;
}

void Controller::requestNextLook() {
  ++operations_;
  const std::lock_guard<std::mutex> lock(mutex_);
  nextLook_ = true;
}

// Does not count as an operation, because the state of switches is not saved.
EditResult Controller::operateSwitch(uint32_t id, SwitchAction action) {
  const size_t index = show_.findSwitch(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  const std::lock_guard<std::mutex> lock(mutex_);
  const bool wasOn = live_.switchesOn.has(id);
  const bool isOn = action == SwitchAction::On || (action == SwitchAction::Hold && wasOn);
  if (isOn) holds_[index].isNew = true;
  if (isOn == wasOn) return EditResult::Ok;
  live_.switchesOn.set(id, isOn);
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::selectAudioSource(std::string_view id) {
  AudioSource source;
  if (!id.empty()) {
    if (id == live_.audioSource.id.view()) return EditResult::Ok;
    if (!audioSources_) return EditResult::NotFound;
    size_t index = 0;
    while (audioSources_->get(index, source) && source.id.view() != id) ++index;
    if (source.id.view() != id) return EditResult::NotFound;
  }
  ++operations_;
  const std::lock_guard<std::mutex> lock(mutex_);
  useAudioSource(source);
  ++live_.revisions.any;
  return EditResult::Ok;
}

void Controller::useAudioSource(const AudioSource& source) {
  live_.audioSource = source;
  audioSourceChanged_ = true;
  if (audioSources_) audioSources_->select(source.id.view());
}

LiveState Controller::live() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return live_;
}

void Controller::copyFrame(FrameSnapshot& frame) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  frame = snapshot_;
}

// --- Editing ---

EditResult Controller::saveFixture(uint32_t& id, uint32_t revision, const FixtureDraft& draft) {
  const bool isNew = id == 0;
  const size_t index = isNew ? show_.patch.freeIndex() : show_.findFixture(id);
  if (index == Patch::kNone) return isNew ? EditResult::Full : EditResult::NotFound;
  if (!isNew && !show_.patch.isFixture(index)) return EditResult::NotFound;
  if (!isNew && show_.fixtures[index].revision != revision) return EditResult::Conflict;
  switch (show_.patch.check(index, draft.profile, draft.address)) {
    case PatchResult::Ok:
      break;
    case PatchResult::InvalidProfile:
      return EditResult::Invalid;
    case PatchResult::OutOfRange:
      return EditResult::OutOfRange;
    case PatchResult::Overlap:
      return EditResult::Overlap;
    case PatchResult::Full:
      return EditResult::Full;
  }

  // Sections keep their ids in the order of their numbers.
  const size_t count = draft.profile.sectionCount;
  const size_t before = isNew ? 0 : show_.patch.profile(index).sectionCount;
  uint32_t nextId = nextId_;
  SectionInfos sections = draft.sections;
  for (size_t i = 0; i < count; ++i) {
    sections[i].id = i < before ? show_.fixtures[show_.patch.section(index, i)].id : nextId++;
  }
  // Scenes and groups lose what they cannot control any more.
  const bool hasFunctions = draft.profile.mappingCount > 0;
  IdList removed;
  for (size_t i = hasFunctions ? count : 0; i < before; ++i) {
    removed.ids[removed.count++] = show_.fixtures[show_.patch.section(index, i)].id;
  }

  FixtureInfo info;
  info.id = sections[0].id;
  info.revision = isNew ? 1 : revision + 1;
  info.name = draft.name;
  if (!storeScenesWithout(false, removed) || !storeGroupsWithout(removed)) {
    return EditResult::StorageFailed;
  }
  JsonWriter json = writer();
  writeFixture(json, info, draft.profile, draft.address, sections);
  if (!store({StorageKind::Fixture, info.id}, json)) return EditResult::StorageFailed;

  nextId_ = nextId;
  id = info.id;
  if (removed.count > 0) ++operations_;  // saves nextId_, so that no id is used again
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    removeTargets(false, removed);
    removeMembers(removed);
    show_.patch.set(index, draft.profile, draft.address);
    for (size_t i = 0; i < count; ++i) {
      info.id = sections[i].id;
      info.section = sections[i].name;
      show_.fixtures[show_.patch.section(index, i)] = info;
    }
    showChanged_ = true;
    LayerTable layers = live_.layers;
    cleanLayers(layers, show_);
    useLayers(layers);
    ++live_.revisions.fixtures;
  }
  return isNew || count <= before ? EditResult::Ok : addSectionsToGroups(index, before);
}

// Puts the new sections right behind the others.
EditResult Controller::addSectionsToGroups(size_t fixture, size_t firstNew) {
  const Patch& patch = show_.patch;
  for (size_t i = 0; i < show_.groupCount; ++i) {
    const FixtureGroup& old = show_.groups[i];
    if (!old.contains(fixture)) continue;
    size_t last = 0;
    for (size_t k = 0; k < old.fixtureCount; ++k) {
      if (patch.fixtureOf(old.fixtures[k]) == fixture) last = k;
    }
    FixtureGroup group;
    group.name = old.name;
    for (size_t k = 0; k < old.fixtureCount; ++k) {
      group.add(old.fixtures[k]);
      if (k != last) continue;
      for (size_t n = firstNew; n < patch.profile(fixture).sectionCount; ++n) {
        group.add(patch.section(fixture, n));
      }
    }
    uint32_t id = show_.groupInfo[i].id;
    const EditResult result = saveGroup(id, show_.groupInfo[i].revision, group);
    if (result != EditResult::Ok) return result;
  }
  return EditResult::Ok;
}

EditResult Controller::deleteFixture(uint32_t id) {
  const size_t index = show_.findFixture(id);
  if (index == Show::kNotFound || !show_.patch.isFixture(index)) return EditResult::NotFound;
  IdList removed;
  for (size_t i = 0; i < show_.patch.profile(index).sectionCount; ++i) {
    removed.ids[removed.count++] = show_.fixtures[show_.patch.section(index, i)].id;
  }

  // Scenes, groups and switches come first. After a crash, they never refer to a
  // missing fixture.
  if (!storeScenesWithout(false, removed) || !storeGroupsWithout(removed) ||
      !storeSwitchesWithout(id)) {
    return EditResult::StorageFailed;
  }
  if (storage_ && !storage_->remove({StorageKind::Fixture, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  removeTargets(false, removed);
  removeMembers(removed);
  for (size_t i = 0; i < show_.switchCount; ++i) {
    if (!show_.switches[i].uses(id)) continue;
    show_.switches[i].removeFixture(id);
    ++show_.switches[i].revision;
    ++live_.revisions.switches;
  }
  show_.patch.remove(index);
  showChanged_ = true;
  LayerTable layers = live_.layers;
  cleanLayers(layers, show_);
  useLayers(layers);
  ++live_.revisions.fixtures;
  return EditResult::Ok;
}

EditResult Controller::saveScene(uint32_t& id, uint32_t revision, const Scene& scene) {
  const bool isNew = id == 0;
  const size_t index = isNew ? show_.sceneCount : show_.findScene(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (index >= show_.scenes.size()) return EditResult::Full;
  if (!isNew && show_.sceneInfo[index].revision != revision) return EditResult::Conflict;
  if (!scene.isValid()) return EditResult::Invalid;

  const SceneInfo info{isNew ? nextId_ : id, isNew ? 1 : revision + 1};
  JsonWriter json = writer();
  writeScene(json, info, scene);
  if (!json.ok() || json.text().size() > kMaxSceneBytes) return EditResult::TooLarge;
  if (!store({StorageKind::Scene, info.id}, json)) return EditResult::StorageFailed;

  if (isNew) ++nextId_;
  id = info.id;
  const std::lock_guard<std::mutex> lock(mutex_);
  // A scene that is completely visible also takes the parts and fixtures that
  // were added to it.
  const bool wasComplete = !isNew && isComplete(live_.layers, show_, index);
  show_.scenes[index] = scene;
  show_.sceneInfo[index] = info;
  if (isNew) ++show_.sceneCount;
  showChanged_ = true;
  LayerTable layers = live_.layers;
  cleanLayers(layers, show_);
  if (wasComplete) uniglow::startScene(layers, show_, index);
  useLayers(layers);
  ++live_.revisions.scenes;
  return EditResult::Ok;
}

EditResult Controller::duplicateScene(uint32_t& id) {
  const size_t index = show_.findScene(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  draft_ = show_.scenes[index];
  setCopyName(draft_.name);
  uint32_t newId = 0;
  const EditResult result = saveScene(newId, 0, draft_);
  if (result == EditResult::Ok) id = newId;
  return result;
}

EditResult Controller::deleteScene(uint32_t id) {
  const size_t index = show_.findScene(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (storage_ && !storage_->remove({StorageKind::Scene, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  eraseAt(show_.scenes, show_.sceneCount, index);
  eraseAt(show_.sceneInfo, show_.sceneCount, index);
  --show_.sceneCount;
  showChanged_ = true;
  LayerTable layers = live_.layers;
  cleanLayers(layers, show_);
  useLayers(layers);
  ++live_.revisions.scenes;
  return EditResult::Ok;
}

EditResult Controller::saveGroup(uint32_t& id, uint32_t revision, const FixtureGroup& group) {
  const bool isNew = id == 0;
  const size_t index = isNew ? show_.groupCount : show_.findGroup(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (index >= show_.groups.size()) return EditResult::Full;
  if (!isNew && show_.groupInfo[index].revision != revision) return EditResult::Conflict;
  for (size_t i = 0; i < group.fixtureCount; ++i) {
    if (!show_.patch.has(group.fixtures[i])) return EditResult::Invalid;
  }

  const GroupInfo info{isNew ? nextId_ : id, isNew ? 1 : revision + 1};
  if (!storeGroup(info, group)) return EditResult::StorageFailed;

  if (isNew) ++nextId_;
  id = info.id;
  const std::lock_guard<std::mutex> lock(mutex_);
  const FixtureGroup before = isNew ? group : show_.groups[index];
  show_.groups[index] = group;
  show_.groupInfo[index] = info;
  if (isNew) ++show_.groupCount;
  showChanged_ = true;
  LayerTable layers = live_.layers;
  cleanLayers(layers, show_);
  joinGroup(layers, show_, index, before);
  useLayers(layers);
  ++live_.revisions.groups;
  return EditResult::Ok;
}

EditResult Controller::deleteGroup(uint32_t id) {
  const size_t index = show_.findGroup(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  IdList removed;
  removed.ids[removed.count++] = id;
  if (!storeScenesWithout(true, removed)) return EditResult::StorageFailed;
  if (storage_ && !storage_->remove({StorageKind::Group, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  eraseAt(show_.groups, show_.groupCount, index);
  eraseAt(show_.groupInfo, show_.groupCount, index);
  --show_.groupCount;
  removeTargets(true, removed);
  showChanged_ = true;
  LayerTable layers = live_.layers;
  cleanLayers(layers, show_);
  useLayers(layers);
  ++live_.revisions.groups;
  return EditResult::Ok;
}

EditResult Controller::saveSwitch(uint32_t& id, uint32_t revision, const ShowSwitch& draft) {
  const bool isNew = id == 0;
  const size_t index = isNew ? show_.switchCount : show_.findSwitch(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (index >= show_.switches.size()) return EditResult::Full;
  if (!isNew && show_.switches[index].revision != revision) return EditResult::Conflict;

  for (size_t i = 0; i < draft.channelCount; ++i) {
    const SwitchChannel& channel = draft.channels[i];
    const size_t fixture = show_.findFixture(channel.fixtureId);
    if (fixture == Show::kNotFound || !show_.patch.isFixture(fixture) ||
        channel.offset >= show_.patch.profile(fixture).footprint) {
      return EditResult::Invalid;
    }
  }

  ShowSwitch entry = draft;
  entry.id = isNew ? nextId_ : id;
  entry.revision = isNew ? 1 : revision + 1;
  if (!storeSwitch(entry)) return EditResult::StorageFailed;

  if (isNew) ++nextId_;
  id = entry.id;
  const std::lock_guard<std::mutex> lock(mutex_);
  if (!isNew && show_.switches[index].mode != entry.mode) live_.switchesOn.set(id, false);
  show_.switches[index] = entry;
  if (isNew) {
    ++show_.switchCount;
    holds_[index] = {};
  }
  showChanged_ = true;
  ++live_.revisions.switches;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::deleteSwitch(uint32_t id) {
  const size_t index = show_.findSwitch(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (storage_ && !storage_->remove({StorageKind::Switch, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  showChanged_ = true;
  live_.switchesOn.set(id, false);
  eraseAt(show_.switches, show_.switchCount, index);
  eraseAt(holds_, show_.switchCount, index);
  --show_.switchCount;
  ++live_.revisions.switches;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::saveSettings(uint32_t revision, const EngineConfig& config) {
  if (revision != live().revisions.settings) return EditResult::Conflict;
  if (!storeSettings(config, revision + 1)) return EditResult::StorageFailed;

  const std::lock_guard<std::mutex> lock(mutex_);
  show_.config = config;
  configChanged_ = true;
  ++live_.revisions.settings;
  ++live_.revisions.any;
  return EditResult::Ok;
}

// --- Storage ---

bool Controller::store(StorageKey key, const JsonWriter& json) {
  return !storage_ || (json.ok() && storage_->write(key, json.text()));
}

bool Controller::storeFormat() {
  JsonWriter json = writer();
  json.beginObject().member("format", kStorageFormat).endObject();
  return store({StorageKind::Format}, json);
}

bool Controller::storeScene(const SceneInfo& info, const Scene& scene) {
  JsonWriter json = writer();
  writeScene(json, info, scene);
  return store({StorageKind::Scene, info.id}, json);
}

bool Controller::storeGroup(const GroupInfo& info, const FixtureGroup& group) {
  JsonWriter json = writer();
  writeGroup(json, show_, info, group);
  return store({StorageKind::Group, info.id}, json);
}

bool Controller::storeSwitchesWithout(uint32_t fixtureId) {
  for (size_t i = 0; i < show_.switchCount; ++i) {
    if (!show_.switches[i].uses(fixtureId)) continue;
    ShowSwitch entry = show_.switches[i];
    entry.removeFixture(fixtureId);
    ++entry.revision;
    if (!storeSwitch(entry)) return false;
  }
  return true;
}

bool Controller::storeSwitch(const ShowSwitch& entry) {
  JsonWriter json = writer();
  writeSwitch(json, entry);
  return store({StorageKind::Switch, entry.id}, json);
}

bool Controller::storeSettings(const EngineConfig& config, uint32_t revision) {
  JsonWriter json = writer();
  writeSettings(json, config, revision);
  return store({StorageKind::Settings}, json);
}

bool Controller::storeScenesWithout(bool isGroup, const IdList& removed) {
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    bool isCopied = false;
    for (size_t k = 0; k < removed.count; ++k) {
      if (!show_.scenes[i].hasTarget(isGroup, removed.ids[k])) continue;
      if (!isCopied) draft_ = show_.scenes[i];
      isCopied = true;
      draft_.removeTarget(isGroup, removed.ids[k]);
    }
    const SceneInfo& info = show_.sceneInfo[i];
    if (isCopied && !storeScene({info.id, info.revision + 1}, draft_)) return false;
  }
  return true;
}

void Controller::removeTargets(bool isGroup, const IdList& removed) {
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    bool isChanged = false;
    for (size_t k = 0; k < removed.count; ++k) {
      if (!show_.scenes[i].hasTarget(isGroup, removed.ids[k])) continue;
      show_.scenes[i].removeTarget(isGroup, removed.ids[k]);
      isChanged = true;
    }
    if (!isChanged) continue;
    ++show_.sceneInfo[i].revision;
    ++live_.revisions.scenes;
  }
}

bool Controller::storeGroupsWithout(const IdList& removed) {
  for (size_t i = 0; i < show_.groupCount; ++i) {
    FixtureGroup group = show_.groups[i];
    for (size_t k = 0; k < removed.count; ++k) group.remove(show_.findFixture(removed.ids[k]));
    if (group.fixtureCount == show_.groups[i].fixtureCount) continue;
    if (!storeGroup({show_.groupInfo[i].id, show_.groupInfo[i].revision + 1}, group)) return false;
  }
  return true;
}

void Controller::removeMembers(const IdList& removed) {
  for (size_t i = 0; i < show_.groupCount; ++i) {
    FixtureGroup& group = show_.groups[i];
    const size_t before = group.fixtureCount;
    for (size_t k = 0; k < removed.count; ++k) group.remove(show_.findFixture(removed.ids[k]));
    if (group.fixtureCount == before) continue;
    ++show_.groupInfo[i].revision;
    ++live_.revisions.groups;
  }
}

// Layers as [fixture, color, brightness, movement] with the ids of scenes, 0
// for "off" and null for nothing.
bool Controller::storeLiveState(const LiveState& live) {
  JsonWriter json = writer();
  json.beginObject().key("layers").beginArray();
  for (size_t i = 0; i < show_.patch.size(); ++i) {
    const LayerTable::Row& row = live.layers.fixtures[i];
    if (!show_.patch.has(i) || row == LayerTable::Row{}) continue;
    json.beginArray().value(show_.fixtures[i].id);
    writeLayers(json, row);
    json.endArray();
  }
  json.endArray()
      .member("master", live.master)
      .member("speed", live.speed)
      .member("blackout", live.blackout)
      .member("automatic", live.automatic)
      .key("held");
  writeParts(json, live.held);
  json.member("nextId", nextId_).key("audioSource");
  writeAudioSource(json, live.audioSource);
  json.endObject();
  return store({StorageKind::Live}, json);
}

// Scenes and fixtures that no longer exist are ignored. Until version 14, there
// was no beam, and the gobo belonged to the color.
bool Controller::readLayers(const JsonValue& value, LayerTable& layers) const {
  if (!value.is(JsonType::Array)) return false;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    uint32_t id = 0;
    const bool hasBeam = v.size() == 1 + kScenePartCount;
    if (!v.is(JsonType::Array) || (!hasBeam && v.size() != kScenePartCount) ||
        !v.first().get(id)) {
      return false;
    }
    const size_t fixture = show_.findFixture(id);
    JsonValue entry = v.first().next();
    for (size_t part = 0; entry.exists(); ++part, entry = entry.next()) {
      uint32_t scene = LayerTable::kNone;
      if (!entry.is(JsonType::Null)) {
        if (!entry.get(scene)) return false;
        if (scene == 0) scene = LayerTable::kOff;
      }
      if (fixture != Show::kNotFound) layers.fixtures[fixture][part] = scene;
    }
    if (!hasBeam && fixture != Show::kNotFound) {
      layers.set(fixture, ScenePart::Beam, layers.get(fixture, ScenePart::Color));
    }
  }
  cleanLayers(layers, show_);
  return true;
}

bool Controller::saveLiveState(uint32_t nowMs, bool force) {
  if (!storage_) return true;
  const LiveState state = live();
  if (policy_.quietMs > 0) {
    if (operations_ != seenOperations_) {
      seenOperations_ = operations_;
      operatedAtMs_ = nowMs;
    }
    if (operations_ == savedOperations_) return true;
    if (!force && nowMs - operatedAtMs_ < policy_.quietMs) return true;
    operatedAtMs_ = nowMs;  // after a failure, wait as long again
    if (!storeLiveState(state)) return false;
    savedOperations_ = operations_;
    return true;
  }
  if (state.revisions.any == savedRevision_) return true;
  if (!force && nowMs - savedAtMs_ < policy_.intervalMs) return true;
  savedAtMs_ = nowMs;
  if (!storeLiveState(state)) return false;
  savedRevision_ = state.revisions.any;
  return true;
}

bool Controller::open(Storage& storage, const LiveSavePolicy& policy) {
  storage_ = &storage;
  policy_ = policy;
  storageState_ = checkFormat();
  if (storageState_ == StorageState::Ok && !loadStorage()) {
    storageState_ = StorageState::Unreadable;
  }
  if (storageState_ != StorageState::Ok) {
    storage_ = nullptr;
    useSampleShow();
    return false;
  }
  savedOperations_ = seenOperations_ = operations_;
  return true;
}

StorageState Controller::checkFormat() {
  size_t size = 0;
  switch (storage_->read({StorageKind::Format}, text_.data(), kMaxJsonBytes, size)) {
    case ReadResult::Missing:
      return isEmpty() ? StorageState::Ok : StorageState::Older;
    case ReadResult::Failed:
      return StorageState::Unreadable;
    case ReadResult::TooLarge:
      return StorageState::Newer;
    case ReadResult::Ok:
      break;
  }
  const auto document = std::make_unique<JsonDocument>();
  uint32_t format = 0;
  // What this version cannot understand must come from a newer one.
  const bool known = document->parse({text_.data(), size}) == JsonError::None &&
                     document->root()["format"].get(format) && format > 0 &&
                     format <= kStorageFormat;
  if (!known) return StorageState::Newer;
  if (format < kOldestStorageFormat) return StorageState::Older;
  // From now on, older versions of Uniglow must leave the show alone.
  if (format < kStorageFormat && !storeFormat()) return StorageState::Unreadable;
  return StorageState::Ok;
}

// True if there are no fixtures, groups, scenes, switches and settings.
bool Controller::isEmpty() {
  std::array<uint32_t, 1> ids{};
  size_t count = 0;
  size_t size = 0;
  for (const StorageKind kind : {StorageKind::Fixture, StorageKind::Scene, StorageKind::Group,
                                 StorageKind::Switch}) {
    // More than one document is "too many" here, but also means "not empty".
    if (!storage_->list(kind, ids.data(), ids.size(), count) || count > 0) return false;
  }
  return storage_->read({StorageKind::Settings}, text_.data(), kMaxJsonBytes, size) ==
         ReadResult::Missing;
}

bool Controller::loadStorage() {
  return isEmpty() || isUnfinishedSampleShow() ? saveSampleShow() : loadShow();
}

// The format comes first, settings and live state last, see checkFormat() and
// isUnfinishedSampleShow().
bool Controller::saveSampleShow() {
  bool ok = storeFormat();
  for (size_t i = 0; i < show_.patch.size(); ++i) {
    if (!show_.patch.isFixture(i)) continue;
    JsonWriter json = writer();
    writeFixture(json, show_, i);
    ok = ok && store({StorageKind::Fixture, show_.fixtures[i].id}, json);
  }
  for (size_t i = 0; i < show_.groupCount; ++i) {
    ok = ok && storeGroup(show_.groupInfo[i], show_.groups[i]);
  }
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    ok = ok && storeScene(show_.sceneInfo[i], show_.scenes[i]);
  }
  return ok && storeSettings(show_.config, live_.revisions.settings) && storeLiveState(live_);
}

// True if the power failed while the sample show was saved for the first time.
// Then there are no settings yet, and all documents are still the original ones.
bool Controller::isUnfinishedSampleShow() {
  size_t size = 0;
  for (const StorageKind kind : {StorageKind::Settings, StorageKind::Live}) {
    if (storage_->read({kind}, text_.data(), kMaxJsonBytes, size) != ReadResult::Missing) {
      return false;
    }
  }
  std::array<uint32_t, kMaxFixtures> ids{};
  size_t count = 0;
  if (!storage_->list(StorageKind::Fixture, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = show_.findFixture(ids[i]);
    if (index == Show::kNotFound || !show_.patch.isFixture(index)) return false;
    JsonWriter json = writer();
    writeFixture(json, show_, index);
    if (!isStored({StorageKind::Fixture, ids[i]}, json)) return false;
  }
  if (!storage_->list(StorageKind::Group, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = show_.findGroup(ids[i]);
    if (index == Show::kNotFound) return false;
    JsonWriter json = writer();
    writeGroup(json, show_, show_.groupInfo[index], show_.groups[index]);
    if (!isStored({StorageKind::Group, ids[i]}, json)) return false;
  }
  if (!storage_->list(StorageKind::Scene, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = show_.findScene(ids[i]);
    if (index == Show::kNotFound) return false;
    JsonWriter json = writer();
    writeScene(json, show_.sceneInfo[index], show_.scenes[index]);
    if (!isStored({StorageKind::Scene, ids[i]}, json)) return false;
  }
  return true;
}

// The expected text is at the start of the buffer. The rest has room for the
// stored one, because the documents of the sample show are small.
bool Controller::isStored(StorageKey key, const JsonWriter& expected) {
  const std::string_view text = expected.text();
  char* const buffer = text_.data() + text.size();
  size_t size = 0;
  return expected.ok() &&
         storage_->read(key, buffer, text_.size() - text.size(), size) == ReadResult::Ok &&
         std::string_view(buffer, size) == text;
}

// Calls read() with the content of a document. A damaged document, also one
// that read() rejects, is set aside. Returns false only if the storage fails.
template <typename Read>
bool Controller::loadDocument(StorageKey key, JsonDocument& document, Read read) {
  size_t size = 0;
  switch (storage_->read(key, text_.data(), kMaxJsonBytes, size)) {
    case ReadResult::Missing:
      return true;
    case ReadResult::Failed:
      return false;
    case ReadResult::TooLarge:
      return storage_->quarantine(key);
    case ReadResult::Ok:
      break;
  }
  const bool valid = document.parse({text_.data(), size}) == JsonError::None &&
                     document.root().is(JsonType::Object) && read(document.root());
  return valid || storage_->quarantine(key);
}

bool Controller::loadShow() {
  constexpr size_t kMaxDocuments = 256;
  std::array<uint32_t, kMaxDocuments> ids{};
  size_t count = 0;
  const auto document = std::make_unique<JsonDocument>();
  const auto fixture = std::make_unique<FixtureDraft>();
  JsonProblem problem;
  show_.clear();
  live_.switchesOn = {};
  nextId_ = 1;

  if (!storage_->list(StorageKind::Fixture, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const auto read = [&](const JsonValue& value) {
      const size_t index = show_.patch.freeIndex();
      if (index == Patch::kNone || !readFixture(value, *fixture, problem)) return false;
      const size_t sectionCount = fixture->profile.sectionCount;
      SectionInfos& sections = fixture->sections;
      if (sectionCount == 1) sections[0].id = ids[i];
      if (sections[0].id != ids[i]) return false;
      for (size_t k = 0; k < sectionCount; ++k) {
        const uint32_t id = sections[k].id;
        if (id == 0 || id > kMaxStoredId || show_.findFixture(id) != Show::kNotFound) return false;
        for (size_t other = 0; other < k; ++other) {
          if (sections[other].id == id) return false;
        }
      }
      if (show_.patch.set(index, fixture->profile, fixture->address) != PatchResult::Ok) {
        return false;
      }
      const uint32_t revision = readRevision(value);
      for (size_t k = 0; k < sectionCount; ++k) {
        show_.fixtures[show_.patch.section(index, k)] = {sections[k].id, revision, fixture->name,
                                                         sections[k].name};
        nextId_ = std::max(nextId_, sections[k].id + 1);
      }
      return true;
    };
    if (!loadDocument({StorageKind::Fixture, ids[i]}, *document, read)) return false;
    nextId_ = std::max(nextId_, ids[i] + 1);
  }

  if (!storage_->list(StorageKind::Group, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const auto read = [&](const JsonValue& value) {
      if (show_.groupCount >= show_.groups.size()) return false;
      if (!readGroup(value, show_, true, show_.groups[show_.groupCount], problem)) return false;
      show_.groupInfo[show_.groupCount++] = {ids[i], readRevision(value)};
      return true;
    };
    if (!loadDocument({StorageKind::Group, ids[i]}, *document, read)) return false;
    nextId_ = std::max(nextId_, ids[i] + 1);
  }

  if (!storage_->list(StorageKind::Switch, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const auto read = [&](const JsonValue& value) {
      if (show_.switchCount >= show_.switches.size()) return false;
      ShowSwitch& entry = show_.switches[show_.switchCount];
      if (!readSwitch(value, show_, true, entry, problem)) return false;
      entry.id = ids[i];
      entry.revision = readRevision(value);
      ++show_.switchCount;
      return true;
    };
    if (!loadDocument({StorageKind::Switch, ids[i]}, *document, read)) return false;
    nextId_ = std::max(nextId_, ids[i] + 1);
  }

  // Scenes refer to fixtures and groups.
  if (!storage_->list(StorageKind::Scene, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const auto read = [&](const JsonValue& value) {
      if (show_.sceneCount >= show_.scenes.size()) return false;
      if (!readScene(value, show_, true, show_.scenes[show_.sceneCount], problem)) return false;
      show_.sceneInfo[show_.sceneCount++] = {ids[i], readRevision(value)};
      return true;
    };
    if (!loadDocument({StorageKind::Scene, ids[i]}, *document, read)) return false;
    nextId_ = std::max(nextId_, ids[i] + 1);
  }

  const auto readConfig = [&](const JsonValue& value) {
    EngineConfig config;
    if (!readSettings(value, config, problem)) return false;
    show_.config = config;
    live_.revisions.settings = readRevision(value);
    return true;
  };
  if (!loadDocument({StorageKind::Settings}, *document, readConfig)) return false;
  if (!loadLiveState(*document)) return false;

  layersChanged_ = showChanged_ = configChanged_ = true;
  ++live_.revisions.any;
  return true;
}

bool Controller::loadLiveState(JsonDocument& document) {
  live_.layers = LayerTable();
  startFirstScenes(live_.layers, show_);
  return loadDocument({StorageKind::Live}, document, [&](const JsonValue& value) {
    double master = 0.0;
    double speed = 0.0;
    bool blackout = false;
    uint32_t nextId = 0;
    if (!value["master"].get(master) || !value["speed"].get(speed) ||
        !value["blackout"].get(blackout) || !value["nextId"].get(nextId) ||
        nextId > kMaxStoredId) {
      return false;
    }
    LiveChange saved;
    saved.master = static_cast<float>(master);
    saved.speed = static_cast<float>(speed);
    saved.blackout = blackout;
    // Version 6 did not have an automation.
    bool automatic = false;
    PartSet held{};
    if (value["automatic"].exists() && !value["automatic"].get(automatic)) return false;
    if (value["held"].exists() && !readParts(value["held"], held)) return false;
    saved.automatic = automatic;
    saved.held = held;
    AudioSource source;
    const JsonValue audio = value["audioSource"];
    if (audio.exists() && !readAudioSource(audio, source)) return false;
    LayerTable layers;
    if (!readLayers(value["layers"], layers) || !change(saved)) return false;
    live_.layers = layers;
    if (audioSources_) useAudioSource(source);
    nextId_ = std::max(nextId_, nextId);
    return true;
  });
}

}  // namespace uniglow
