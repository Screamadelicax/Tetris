#include <string.h>
#include <Arduino.h>
#include <FspTimer.h>
#include "audio.h"
#include "music.h"
#include "rtttl_parser.h"
#include "percussion.h"

#define GPT_OFF(r_gpt) ((r_gpt)->GTCR_b.CST = 0)
#define GPT_START(r_gpt) ((r_gpt)->GTCR_b.CST = 1)

namespace {
constexpr unsigned int CLOCKFREQ = 3000000; // 48 MHz / 16.
constexpr unsigned int NOTE_INT = 27;
constexpr unsigned int SCHEDULER_TICKS = 750; // 48 MHz / 64 / 1000 Hz.

struct Track {
  int frequencies[MUSIC_NOTE_CAPACITY];
  int durations[MUSIC_NOTE_CAPACITY];
  unsigned int length;
};

struct Section {
  Track voices[MUSIC_VOICES];
  unsigned int index;
};

struct Output {
  R_GPT0_Type* timer;
  unsigned int irq;
  unsigned int event;
  unsigned int port;
  unsigned int pin;
  unsigned int channel;
};

const unsigned int SCHEDULER_CHANNEL = 3;

const Output outputs[MUSIC_VOICES] = {
  {R_GPT2, 31, 0x06d, 3, 3, 2},  // D9: melody.
  {R_GPT7, 30, 0x095, 1, 3, 7},  // D10: bass.
  {R_GPT5, 29, 0x085, 4, 11, 5}, // D11: arpeggio.
  {R_GPT6, 28, 0x08d, 4, 10, 6}, // D12: percussion.
};

struct CueNote {
  int frequency;
  unsigned int duration;
};

const CueNote WIN_CUE[] = {
  {784, 130}, {988, 130}, {1175, 130}, {1568, 320},
};
const CueNote LOSE_CUE[] = {
  {659, 180}, {523, 180}, {392, 360},
};

Section sections[2];
volatile unsigned int activeSlot = 0;
volatile bool running = false;
volatile bool resultPlaying = false;
volatile bool resultWon = false;
volatile bool nextReady = false;
volatile bool needsPreparation = false;
bool waitingForSection = false;
unsigned int sectionRemaining = 0;
unsigned int positions[MUSIC_VOICES];
unsigned int remaining[MUSIC_VOICES];
unsigned int gateRemaining[3];
unsigned int resultNoteIndex = 0;
int drumTrigger = 0;
unsigned int drumAge = 0;
unsigned int drumHit = 0;

// Copied from lab4.h.
inline void clearIRQ(unsigned int cpu_int_id) {
  R_ICU->IELSR_b[cpu_int_id].IR = 0;
  NVIC_ClearPendingIRQ((IRQn_Type) cpu_int_id);
}

// Copied from gpt.ino.
void configureMCUInterrupt(unsigned int cpu_int_id, unsigned int IELS_bits, void(* isr)()) {
  R_ICU->IELSR[cpu_int_id] = IELS_bits << R_ICU_IELSR_IELS_Pos;
  NVIC_SetVector((IRQn_Type) cpu_int_id, (uint32_t) isr);
  NVIC_SetPriority((IRQn_Type) cpu_int_id, 14);
  NVIC_EnableIRQ((IRQn_Type) cpu_int_id);
}

// Copied from gpt.ino; use bit 24 for RA4M1 TPCS.
void configureGPT(R_GPT0_Type* r_gpt, unsigned int TPCS_bits) {
  GPT_OFF(r_gpt);
  r_gpt->GTSSR = (1 << R_GPT0_GTSSR_CSTRT_Pos);
  r_gpt->GTPSR = (1 << R_GPT0_GTPSR_CSTOP_Pos);
  r_gpt->GTCR = TPCS_bits << 24;
}

void startGPTcount(R_GPT0_Type* r_gpt, unsigned int ticks) {
  GPT_OFF(r_gpt);
  r_gpt->GTCNT = 0;
  r_gpt->GTPR = ticks - 1;
  GPT_START(r_gpt);
}

// The original playNote/stopPlay operations, applied to one selected output.
void stopPlay(unsigned int voice) {
  const Output& out = outputs[voice];
  GPT_OFF(out.timer);
  clearIRQ(out.irq);
  R_PFS->PORT[out.port].PIN[out.pin].PmnPFS_b.PODR = 0;
}

void playNote(unsigned int voice, int frequency) {
  stopPlay(voice);
  if (frequency > 0) {
    startGPTcount(outputs[voice].timer, CLOCKFREQ / (2U * frequency));
  }
}

// Original pinISR: toggle a pin, keep the GPT running, clear its IRQ.
void pinISR(unsigned int voice) {
  const Output& out = outputs[voice];
  R_PFS->PORT[out.port].PIN[out.pin].PmnPFS_b.PODR ^= 1;
  GPT_START(out.timer);
  clearIRQ(out.irq);
}

void melodyISR() { pinISR(0); }
void bassISR() { pinISR(1); }
void arpeggioISR() { pinISR(2); }
void drumISR() { pinISR(3); }
void noteISR();

void configureAudioHardware() {
  void (*handlers[MUSIC_VOICES])() = {melodyISR, bassISR, arpeggioISR, drumISR};
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    const Output& out = outputs[voice];
    R_PFS->PORT[out.port].PIN[out.pin].PmnPFS = (1 << R_PFS_PORT_PIN_PmnPFS_PDR_Pos);
    configureGPT(out.timer, 2);
    configureMCUInterrupt(out.irq, out.event, handlers[voice]);
  }
  configureGPT(R_GPT3, 3);
  configureMCUInterrupt(NOTE_INT, 0x075, &noteISR);
}

const CueNote* activeCue(unsigned int& length) {
  if (resultWon) {
    length = sizeof(WIN_CUE) / sizeof(WIN_CUE[0]);
    return WIN_CUE;
  }
  length = sizeof(LOSE_CUE) / sizeof(LOSE_CUE[0]);
  return LOSE_CUE;
}

void startResultNote() {
  unsigned int length;
  const CueNote* cue = activeCue(length);
  const CueNote& note = cue[resultNoteIndex];
  remaining[0] = note.duration;
  playNote(0, note.frequency);
}

void startDrum(int trigger) {
  drumTrigger = trigger;
  drumAge = 0;
  if (trigger > 0) ++drumHit;
  playNote(3, percussionFrequency(trigger, 0, drumHit));
}

void updateDrum() {
  unsigned int frequency = percussionFrequency(drumTrigger, ++drumAge, drumHit);
  if (!frequency) {
    stopPlay(3);
    return;
  }
  R_GPT0_Type* timer = outputs[3].timer;
  unsigned int ticks = CLOCKFREQ / (2U * frequency);
  // Preserve the running half-wave during a pitch sweep. Resetting its counter
  // every millisecond would prevent the low kick from ever toggling its pin.
  GPT_OFF(timer);
  timer->GTPR = ticks - 1;
  if (timer->GTCNT >= ticks) timer->GTCNT = 0;
  GPT_START(timer);
}

bool loadSection(unsigned int slot, unsigned int index) {
  Section& section = sections[slot];
  section.index = index;
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    const char* text = MUSIC[index][voice];
    unsigned int colons = 0;
    unsigned int count = 1;
    // Keep the original parser unchanged, but check capacity before calling it.
    for (const char* p = text; *p; ++p) {
      if (*p == ':') ++colons;
      else if (colons == 2 && *p == ',') ++count;
    }
    if (colons != 2 || count > MUSIC_NOTE_CAPACITY) return false;

    Track& track = section.voices[voice];
    int length = rtttlToBuffers(text, track.frequencies, track.durations);
    if (length <= 0 || (unsigned int) length > MUSIC_NOTE_CAPACITY) return false;
    track.length = (unsigned int) length;
    unsigned int total = 0;
    for (unsigned int n = 0; n < track.length; ++n) {
      int frequency = track.frequencies[n];
      if (track.durations[n] <= 0 || frequency < 0) return false;
      if (frequency > 0) {
        unsigned int ticks = CLOCKFREQ / (2U * frequency);
        if (ticks == 0 || ticks > 65536U) return false;
      }
      total += (unsigned int) track.durations[n];
    }
    if (total != MUSIC_SECTION_MS) return false;
  }
  return true;
}

void startCurrentNote(unsigned int voice) {
  const Track& track = sections[activeSlot].voices[voice];
  unsigned int pos = positions[voice];
  if (pos < track.length) {
    remaining[voice] = (unsigned int) track.durations[pos];
    if (voice == 3) startDrum(track.frequencies[pos]);
    else {
      gateRemaining[voice] = remaining[voice] * MUSIC_GATE_PERCENT[voice] / 100;
      playNote(voice, track.frequencies[pos]);
    }
  } else {
    remaining[voice] = 0;
    stopPlay(voice);
  }
}

void startSection() {
  sectionRemaining = MUSIC_SECTION_MS;
  waitingForSection = false;
  if (sections[activeSlot].index == 0) drumHit = 0;
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    positions[voice] = 0;
    startCurrentNote(voice);
  }
}

void advanceSection() {
  nextReady = false;
  activeSlot = 1U - activeSlot;
  needsPreparation = true;
  startSection();
}

// GPT3 supplies a shared 1 ms clock: all four voices change on the same timeline.
void noteISR() {
  clearIRQ(NOTE_INT);
  if (!running) return;
  if (resultPlaying) {
    if (remaining[0] > 0 && --remaining[0] == 0) {
      unsigned int length;
      activeCue(length);
      if (++resultNoteIndex >= length) {
        for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) stopPlay(voice);
        GPT_OFF(R_GPT3);
        resultPlaying = false;
        running = false;
        return;
      }
      startResultNote();
    }
    return;
  }
  if (waitingForSection) {
    if (nextReady) advanceSection();
    return;
  }
  if (--sectionRemaining == 0) {
    if (nextReady) {
      advanceSection();
    } else {
      // If the game stops servicing loop() for a whole section, wait safely.
      for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) stopPlay(voice);
      waitingForSection = true;
    }
    return;
  }
  updateDrum();
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    if (voice < 3 && gateRemaining[voice] > 0 && --gateRemaining[voice] == 0) {
      stopPlay(voice);
    }
    if (remaining[voice] > 0 && --remaining[voice] == 0) {
      ++positions[voice];
      startCurrentNote(voice);
    }
  }
}
} // namespace

void musicReserveTimers() {
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    FspTimer::set_timer_is_used(GPT_TIMER, outputs[voice].channel);
  }
  FspTimer::set_timer_is_used(GPT_TIMER, SCHEDULER_CHANNEL);
}

bool musicBegin() {
  R_MSTP->MSTPCRD_b.MSTPD6 = 0;
  musicStop();
  if (!loadSection(0, 0) || !loadSection(1, 1)) return false;

  configureAudioHardware();

  noInterrupts();
  activeSlot = 0;
  resultPlaying = false;
  nextReady = true;
  needsPreparation = false;
  running = true;
  startSection();
  startGPTcount(R_GPT3, SCHEDULER_TICKS);
  interrupts();
  return true;
}

void musicPlayResult(bool won) {
  musicStop();
  R_MSTP->MSTPCRD_b.MSTPD6 = 0;
  configureAudioHardware();

  noInterrupts();
  resultWon = won;
  resultNoteIndex = 0;
  resultPlaying = true;
  running = true;
  startResultNote();
  startGPTcount(R_GPT3, SCHEDULER_TICKS);
  interrupts();
}

void musicUpdate() {
  if (!running || !needsPreparation) return;
  noInterrupts();
  unsigned int slot = 1U - activeSlot;
  unsigned int index = (sections[activeSlot].index + 1U) % MUSIC_SECTIONS;
  needsPreparation = false;
  interrupts();

  // Parsing/allocation stays in the foreground; the ISRs only play ready data.
  if (!loadSection(slot, index)) {
    musicStop();
    Serial.println("ERROR PARSING MUSIC SECTION!");
    return;
  }
  noInterrupts();
  __DMB();
  nextReady = true;
  interrupts();
}

void musicStop() {
  noInterrupts();
  running = false;
  GPT_OFF(R_GPT3);
  clearIRQ(NOTE_INT);
  NVIC_DisableIRQ((IRQn_Type) NOTE_INT);
  for (unsigned int voice = 0; voice < MUSIC_VOICES; ++voice) {
    stopPlay(voice);
    NVIC_DisableIRQ((IRQn_Type) outputs[voice].irq);
  }
  nextReady = false;
  needsPreparation = false;
  waitingForSection = false;
  resultPlaying = false;
  interrupts();
}

bool musicIsPlaying() { return running; }
