// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "uniglow/audio.h"

namespace uniglow {

// The tempo that the light follows.
struct Tempo {
  float bpm = 0.0F;    // 0: none, the light runs at its base speed
  float phase = 0.0F;  // within the beat, only if the music has a clear beat now
  bool isCertain = false;

  bool exists() const { return bpm > 0.0F; }
};

// Remembers the last certain tempo while the music goes on without a clear beat,
// for example in a break. Forgets it in silence.
class TempoMemory {
 public:
  const Tempo& update(const AudioFeatures& features, float minConfidence);

  // For another source, whose tempo has nothing to do with the last one.
  void forget() { tempo_ = Tempo(); }

  const Tempo& tempo() const { return tempo_; }

 private:
  Tempo tempo_;
};

}  // namespace uniglow
