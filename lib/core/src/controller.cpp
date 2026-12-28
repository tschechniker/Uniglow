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

Show& filled(Show& show) {
  fillSampleShow(show);
  return show;
}

uint32_t readRevision(const JsonValue& value) {
  uint32_t revision = 0;
  return value["revision"].get(revision) && revision > 0 ? revision : 1;
}

void removeAssignment(Scene& scene, size_t fixture) {
  const auto begin = scene.assignments.begin();
  const auto end = std::remove_if(
      begin, begin + scene.assignmentCount,
      [fixture](const FixtureAssignment& assignment) { return assignment.fixture == fixture; });
  scene.assignmentCount = static_cast<uint8_t>(end - begin);
}

bool uses(const Scene& scene, size_t fixture) {
  const auto begin = scene.assignments.begin();
  return std::any_of(
      begin, begin + scene.assignmentCount,
      [fixture](const FixtureAssignment& assignment) { return assignment.fixture == fixture; });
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

Controller::Controller()
    : patch_(filled(show_).patch),
      engine_(patch_, show_.scenes.data(), show_.sceneCount, show_.config) {
  // The sample show counts its ids from 1.
  nextId_ = static_cast<uint32_t>(std::max(show_.patch.size(), show_.sceneCount)) + 1;
  change({0, {}, {}, {}, {}, {}, {}});
}

// After a failed attempt to load another one.
void Controller::useSampleShow() {
  show_.clear();
  fillSampleShow(show_);
  show_.config = EngineConfig();
  nextId_ = static_cast<uint32_t>(std::max(show_.patch.size(), show_.sceneCount)) + 1;
  change({0, 1.0F, 1.0F, false, {}, {}, {}});
  live_.revisions.settings = 1;
  patchChanged_ = configChanged_ = scenesChanged_ = true;
}

// --- Render thread ---

const Universe& Controller::renderFrame(uint32_t nowMs) {
  const std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  const bool available = lock.owns_lock();
  if (available) takeChanges();
  features_ = music_.update(nowMs);
  engine_.update(nowMs, features_, available);
  ++frame_;
  if (available) publish();
  return engine_.universe();
}

void Controller::takeChanges() {
  if (patchChanged_) patch_ = show_.patch;
  if (configChanged_) engine_.setConfig(show_.config);
  if (scenesChanged_) engine_.setScenes(show_.scenes.data(), show_.sceneCount, playingScene_);
  if (activeSceneEdited_) engine_.refreshScene();
  if (sceneRequested_) engine_.selectScene(live_.scene);
  patchChanged_ = configChanged_ = scenesChanged_ = activeSceneEdited_ = sceneRequested_ = false;

  engine_.setMaster(live_.master);
  engine_.setBaseSpeed(live_.speed);
  engine_.setBlackout(live_.blackout);
  music_.setBpm(live_.bpm);
  music_.setLevel(live_.level);
  music_.setSilence(live_.silence);
}

void Controller::publish() {
  playingScene_ = engine_.sceneIndex();
  if (live_.scene != playingScene_) {  // changed by the music
    live_.scene = playingScene_;
    ++live_.revisions.any;
  }
  if (live_.dmx != dmxState_) {
    live_.dmx = dmxState_;
    ++live_.revisions.any;
  }
  snapshot_.frame = frame_;
  snapshot_.speed = engine_.speed();
  snapshot_.fading = engine_.isFading();
  snapshot_.audio = features_;
  snapshot_.states = engine_.states();
  snapshot_.universe = engine_.universe();
}

// --- Live state ---

bool Controller::change(const LiveChange& change) {
  if (change.scene && !(*change.scene < show_.sceneCount)) return false;
  if (!isAllowed(change.master, 0.0F, 1.0F)) return false;
  if (!isAllowed(change.speed, 0.0F, Engine::kMaxBaseSpeed)) return false;
  if (!isAllowed(change.bpm, kMinBpm, kMaxBpm)) return false;
  if (!isAllowed(change.level, 0.0F, 1.0F)) return false;

  const std::lock_guard<std::mutex> lock(mutex_);
  if (change.scene) {
    live_.scene = *change.scene;
    sceneRequested_ = true;
    chosenSceneId_ = show_.sceneInfo[*change.scene].id;
  }
  if (change.scene || change.master || change.speed || change.blackout) ++operations_;
  live_.master = change.master.value_or(live_.master);
  live_.speed = change.speed.value_or(live_.speed);
  live_.blackout = change.blackout.value_or(live_.blackout);
  live_.bpm = change.bpm.value_or(live_.bpm);
  live_.level = change.level.value_or(live_.level);
  live_.silence = change.silence.value_or(live_.silence);
  ++live_.revisions.any;
  return true;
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

  FixtureInfo info;
  info.id = isNew ? nextId_ : id;
  info.revision = isNew ? 1 : revision + 1;
  info.name = draft.name;
  JsonWriter json = writer();
  writeFixture(json, info, draft.profile, draft.address);
  if (!store({StorageKind::Fixture, info.id}, json)) return EditResult::StorageFailed;

  if (isNew) ++nextId_;
  id = info.id;
  const std::lock_guard<std::mutex> lock(mutex_);
  show_.patch.set(index, draft.profile, draft.address);
  show_.fixtures[index] = info;
  patchChanged_ = true;
  ++live_.revisions.fixtures;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::deleteFixture(uint32_t id) {
  const size_t index = show_.findFixture(id);
  if (index == Show::kNotFound) return EditResult::NotFound;

  // Scenes and groups come first. After a crash, they never refer to a missing
  // fixture.
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    if (!uses(show_.scenes[i], index)) continue;
    draft_ = show_.scenes[i];
    removeAssignment(draft_, index);
    if (!storeScene({show_.sceneInfo[i].id, show_.sceneInfo[i].revision + 1}, draft_)) {
      return EditResult::StorageFailed;
    }
  }
  for (size_t i = 0; i < show_.groupCount; ++i) {
    if (!show_.groups[i].contains(index)) continue;
    FixtureGroup group = show_.groups[i];
    group.remove(index);
    if (!storeGroup({show_.groupInfo[i].id, show_.groupInfo[i].revision + 1}, group)) {
      return EditResult::StorageFailed;
    }
  }
  if (storage_ && !storage_->remove({StorageKind::Fixture, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    if (!uses(show_.scenes[i], index)) continue;
    removeAssignment(show_.scenes[i], index);
    ++show_.sceneInfo[i].revision;
    if (i == playingScene_) activeSceneEdited_ = true;
    ++live_.revisions.scenes;
  }
  for (size_t i = 0; i < show_.groupCount; ++i) {
    if (!show_.groups[i].contains(index)) continue;
    show_.groups[i].remove(index);
    ++show_.groupInfo[i].revision;
    ++live_.revisions.groups;
  }
  show_.patch.remove(index);
  patchChanged_ = true;
  ++live_.revisions.fixtures;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::saveScene(uint32_t& id, uint32_t revision, const Scene& scene) {
  const bool isNew = id == 0;
  const size_t index = isNew ? show_.sceneCount : show_.findScene(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (index >= show_.scenes.size()) return EditResult::Full;
  if (!isNew && show_.sceneInfo[index].revision != revision) return EditResult::Conflict;
  if (!scene.isValid(show_.patch.size())) return EditResult::Invalid;

  const SceneInfo info{isNew ? nextId_ : id, isNew ? 1 : revision + 1};
  if (!storeScene(info, scene)) return EditResult::StorageFailed;

  if (isNew) ++nextId_;
  id = info.id;
  const std::lock_guard<std::mutex> lock(mutex_);
  show_.scenes[index] = scene;
  show_.sceneInfo[index] = info;
  if (isNew) {
    ++show_.sceneCount;
    scenesChanged_ = true;
  } else if (index == playingScene_) {
    activeSceneEdited_ = true;
  }
  ++live_.revisions.scenes;
  ++live_.revisions.any;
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
  const auto offset = static_cast<std::ptrdiff_t>(index);
  const auto count = static_cast<std::ptrdiff_t>(show_.sceneCount);
  std::copy(show_.scenes.begin() + offset + 1, show_.scenes.begin() + count,
            show_.scenes.begin() + offset);
  std::copy(show_.sceneInfo.begin() + offset + 1, show_.sceneInfo.begin() + count,
            show_.sceneInfo.begin() + offset);
  --show_.sceneCount;

  if (playingScene_ == index) {
    playingScene_ = Engine::kNoScene;
    activeSceneEdited_ = false;
  } else if (playingScene_ != Engine::kNoScene && playingScene_ > index) {
    --playingScene_;
  }
  if (live_.scene == index) {
    // Continue with the scene that takes its place.
    sceneRequested_ = show_.sceneCount > 0;
    live_.scene = sceneRequested_ ? std::min(index, show_.sceneCount - 1) : Engine::kNoScene;
  } else if (live_.scene != Engine::kNoScene && live_.scene > index) {
    --live_.scene;
  }
  scenesChanged_ = true;
  ++live_.revisions.scenes;
  ++live_.revisions.any;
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
  show_.groups[index] = group;
  show_.groupInfo[index] = info;
  if (isNew) ++show_.groupCount;
  ++live_.revisions.groups;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::deleteGroup(uint32_t id) {
  const size_t index = show_.findGroup(id);
  if (index == Show::kNotFound) return EditResult::NotFound;
  if (storage_ && !storage_->remove({StorageKind::Group, id})) return EditResult::StorageFailed;

  ++operations_;  // saves nextId_, so that the id is not used again
  const std::lock_guard<std::mutex> lock(mutex_);
  const auto offset = static_cast<std::ptrdiff_t>(index);
  const auto count = static_cast<std::ptrdiff_t>(show_.groupCount);
  std::copy(show_.groups.begin() + offset + 1, show_.groups.begin() + count,
            show_.groups.begin() + offset);
  std::copy(show_.groupInfo.begin() + offset + 1, show_.groupInfo.begin() + count,
            show_.groupInfo.begin() + offset);
  --show_.groupCount;
  ++live_.revisions.groups;
  ++live_.revisions.any;
  return EditResult::Ok;
}

EditResult Controller::saveSettings(uint32_t revision, const EngineConfig& config) {
  if (revision != live().revisions.settings) return EditResult::Conflict;
  JsonWriter json = writer();
  writeSettings(json, config, revision + 1);
  if (!store({StorageKind::Settings}, json)) return EditResult::StorageFailed;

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

// Older versions must not take scenes they cannot read for damaged ones.
bool Controller::storeFormat() {
  if (!storage_ || storedFormat_ >= kStorageFormat) return true;
  JsonWriter json = writer();
  json.beginObject().member("format", kStorageFormat).endObject();
  if (!store({StorageKind::Format}, json)) return false;
  storedFormat_ = kStorageFormat;
  return true;
}

bool Controller::storeScene(const SceneInfo& info, const Scene& scene) {
  if (!storeFormat()) return false;
  JsonWriter json = writer();
  writeScene(json, show_, info, scene);
  return store({StorageKind::Scene, info.id}, json);
}

// Older versions ignore groups, so the format stays the same.
bool Controller::storeGroup(const GroupInfo& info, const FixtureGroup& group) {
  JsonWriter json = writer();
  writeGroup(json, show_, info, group);
  return store({StorageKind::Group, info.id}, json);
}

uint32_t Controller::playingSceneId(const LiveState& live) const {
  return live.scene < show_.sceneCount ? show_.sceneInfo[live.scene].id : 0;
}

bool Controller::storeLiveState(const LiveState& live, uint32_t sceneId) {
  JsonWriter json = writer();
  json.beginObject().key("scene");
  if (sceneId != 0) {
    json.value(sceneId);
  } else {
    json.null();
  }
  json.member("master", live.master)
      .member("speed", live.speed)
      .member("blackout", live.blackout)
      .member("nextId", nextId_)
      .endObject();
  return store({StorageKind::Live}, json);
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
    if (!storeLiveState(state, chosenSceneId_)) return false;
    savedOperations_ = operations_;
    return true;
  }
  if (state.revisions.any == savedRevision_) return true;
  if (!force && nowMs - savedAtMs_ < policy_.intervalMs) return true;
  savedAtMs_ = nowMs;
  if (!storeLiveState(state, playingSceneId(state))) return false;
  savedRevision_ = state.revisions.any;
  return true;
}

bool Controller::open(Storage& storage, const LiveSavePolicy& policy) {
  storage_ = &storage;
  policy_ = policy;
  storedFormat_ = 1;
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
      return StorageState::Ok;  // version 1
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
  storedFormat_ = format;
  return StorageState::Ok;
}

bool Controller::loadStorage() {
  std::array<uint32_t, 1> ids{};
  size_t fixtures = 0;
  size_t scenes = 0;
  size_t groups = 0;
  size_t size = 0;
  // More than one document is "too many" here, but also means "not empty".
  const bool noFixtures =
      storage_->list(StorageKind::Fixture, ids.data(), 1, fixtures) && fixtures == 0;
  const bool noScenes = storage_->list(StorageKind::Scene, ids.data(), 1, scenes) && scenes == 0;
  const bool noGroups = storage_->list(StorageKind::Group, ids.data(), 1, groups) && groups == 0;
  const ReadResult settings =
      storage_->read({StorageKind::Settings}, text_.data(), kMaxJsonBytes, size);
  if (settings != ReadResult::Missing) return loadShow();
  // The sample show has no groups.
  if (!noGroups) return loadShow();
  const bool isEmpty = noFixtures && noScenes;
  return isEmpty || isUnfinishedSampleShow() ? saveSampleShow() : loadShow();
}

// Settings and live state come last, see isUnfinishedSampleShow().
bool Controller::saveSampleShow() {
  bool ok = true;
  for (size_t i = 0; i < show_.patch.size(); ++i) {
    JsonWriter json = writer();
    writeFixture(json, show_, i);
    ok = ok && store({StorageKind::Fixture, show_.fixtures[i].id}, json);
  }
  for (size_t i = 0; i < show_.sceneCount; ++i) {
    ok = ok && storeScene(show_.sceneInfo[i], show_.scenes[i]);
  }
  JsonWriter json = writer();
  writeSettings(json, show_.config, live_.revisions.settings);
  return ok && store({StorageKind::Settings}, json) &&
         storeLiveState(live_, playingSceneId(live_));
}

// True if the power failed while the sample show was saved for the first time.
// Then there are no settings yet, and all documents are still the original ones.
bool Controller::isUnfinishedSampleShow() {
  size_t size = 0;
  if (storage_->read({StorageKind::Live}, text_.data(), kMaxJsonBytes, size) !=
      ReadResult::Missing) {
    return false;
  }
  std::array<uint32_t, kMaxFixtures> ids{};
  size_t count = 0;
  if (!storage_->list(StorageKind::Fixture, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = show_.findFixture(ids[i]);
    if (index == Show::kNotFound) return false;
    JsonWriter json = writer();
    writeFixture(json, show_, index);
    if (!isStored({StorageKind::Fixture, ids[i]}, json)) return false;
  }
  if (!storage_->list(StorageKind::Scene, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = show_.findScene(ids[i]);
    if (index == Show::kNotFound) return false;
    JsonWriter json = writer();
    writeScene(json, show_, show_.sceneInfo[index], show_.scenes[index]);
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
  nextId_ = 1;

  if (!storage_->list(StorageKind::Fixture, ids.data(), ids.size(), count)) return false;
  for (size_t i = 0; i < count; ++i) {
    const auto read = [&](const JsonValue& value) {
      const size_t index = show_.patch.freeIndex();
      if (index == Patch::kNone || !readFixture(value, *fixture, problem)) return false;
      if (show_.patch.set(index, fixture->profile, fixture->address) != PatchResult::Ok) {
        return false;
      }
      show_.fixtures[index] = {ids[i], readRevision(value), fixture->name};
      return true;
    };
    if (!loadDocument({StorageKind::Fixture, ids[i]}, *document, read)) return false;
    nextId_ = std::max(nextId_, ids[i] + 1);
  }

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

  const auto readConfig = [&](const JsonValue& value) {
    EngineConfig config;
    if (!readSettings(value, config, problem)) return false;
    show_.config = config;
    live_.revisions.settings = readRevision(value);
    return true;
  };
  if (!loadDocument({StorageKind::Settings}, *document, readConfig)) return false;
  if (!loadLiveState(*document)) return false;

  patchChanged_ = configChanged_ = scenesChanged_ = true;
  ++live_.revisions.any;
  return true;
}

bool Controller::loadLiveState(JsonDocument& document) {
  const size_t first = show_.sceneCount > 0 ? 0 : Engine::kNoScene;
  live_.scene = first;
  sceneRequested_ = first != Engine::kNoScene;
  chosenSceneId_ = playingSceneId(live_);
  return loadDocument({StorageKind::Live}, document, [&](const JsonValue& value) {
    double master = 0.0;
    double speed = 0.0;
    bool blackout = false;
    uint32_t nextId = 0;
    uint32_t scene = 0;
    if (!value["master"].get(master) || !value["speed"].get(speed) ||
        !value["blackout"].get(blackout) || !value["nextId"].get(nextId) ||
        nextId > kMaxStoredId) {
      return false;
    }
    LiveChange saved;
    saved.master = static_cast<float>(master);
    saved.speed = static_cast<float>(speed);
    saved.blackout = blackout;
    if (value["scene"].get(scene)) {
      const size_t index = show_.findScene(scene);
      if (index != Show::kNotFound) saved.scene = index;
    }
    if (!change(saved)) return false;
    nextId_ = std::max(nextId_, nextId);
    return true;
  });
}

}  // namespace uniglow
