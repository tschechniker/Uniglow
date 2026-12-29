// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/tempo.h"

#include <cmath>

namespace uniglow {

const Tempo& TempoMemory::update(const AudioFeatures& features, float minConfidence) {
  if (features.silence) {
    forget();
    return tempo_;
  }
  // Written so that NaN also counts as uncertain.
  tempo_.isCertain = features.bpmConfidence >= minConfidence && features.bpm > 0.0F &&
                     std::isfinite(features.bpm) && std::isfinite(features.beatPhase);
  if (tempo_.isCertain) {
    tempo_.bpm = features.bpm;
    tempo_.phase = features.beatPhase;
  }
  return tempo_;
}

}  // namespace uniglow
