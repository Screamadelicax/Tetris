#pragma once
#include <stdint.h>

// RTTTL note frequencies are only trigger codes on the fourth buzzer.
// Each hit becomes a short falling pitch or a rapidly changing noise-like tone.
// Return zero after the hit, leaving the rest of its score slot silent.
inline unsigned int percussionFrequency(int trigger, unsigned int ageMs,
                                        unsigned int hit) {
  if (trigger == 65) { // C2: kick, 42 ms downward sweep.
    return ageMs < 42 ? 330U - 5U * ageMs : 0;
  }
  uint32_t noise = hit * 747796405U + ageMs * 2891336453U + 277803737U;
  noise ^= noise >> 16;
  noise *= 2246822519U;
  noise ^= noise >> 13;
  if (trigger == 73) { // D2: snare, 32 ms of noisy mid/high frequencies.
    if (ageMs >= 32 || (ageMs > 18 && (noise & 3U) == 0)) return 0;
    return 1600U + noise % 2800U;
  }
  if (trigger == 93 || trigger == 104) { // F#2 / G#2: closed / open hat.
    unsigned int length = trigger == 93 ? 11U : 38U;
    if (ageMs >= length || (ageMs > 16 && (noise & 1U))) return 0;
    return 4200U + noise % 2200U;
  }
  return 0;
}
