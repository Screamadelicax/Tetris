#include <FspTimer.h>
#include "audio.h"
#include "music.h"
#include "rtttl_parser.h"
#include "percussion.h"

#define GPT_OFF(r_gpt) ((r_gpt)->GTCR_b.CST = 0)
#define GPT_START(r_gpt) ((r_gpt)->GTCR_b.CST = 1)

namespace {
const int CLOCKFREQ = 3000000; // 48 MHz / 16.
const unsigned int PIN_INT = 31;
const unsigned int NOTE_INT = 29;
constexpr unsigned int SCHEDULER_TICKS = 750; // 48 MHz / 64 / 1000 Hz.

struct Track {
  int noteFrequencies[MUSIC_NOTE_CAPACITY];
  int noteDurations[MUSIC_NOTE_CAPACITY];
  int songLen;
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
  {R_GPT2, PIN_INT, 0x06d, 3, 3, 2},  // D9: melody.
  {R_GPT7, 30, 0x095, 1, 3, 7},  // D10: bass.
  {R_GPT5, 28, 0x085, 4, 11, 5}, // D11: arpeggio.
  {R_GPT6, 27, 0x08d, 4, 10, 6}, // D12: percussion.
};

const int WIN_FREQUENCIES[] = {784, 988, 1175, 1568};
const int WIN_DURATIONS[] = {130, 130, 130, 320};
const int LOSE_FREQUENCIES[] = {659, 523, 392};
const int LOSE_DURATIONS[] = {180, 180, 360};

Section sections[2];
volatile unsigned int activeSlot = 0;
volatile bool running = false;
volatile bool resultPlaying = false;
volatile bool nextReady = false;
volatile bool needsPreparation = false;
bool waitingForSection = false;
unsigned int sectionRemaining = 0;
unsigned int positions[MUSIC_VOICES];
unsigned int remaining[MUSIC_VOICES];
unsigned int gateRemaining[3];
const int* noteFrequencies = LOSE_FREQUENCIES;
const int* noteDurations = LOSE_DURATIONS;
int songLen = 0;
int songPos = 0;
int drumTrigger = 0;
unsigned int drumAge = 0;
unsigned int drumHit = 0;

inline void clearIRQ(unsigned int cpu_int_id) {
    R_ICU->IELSR_b[cpu_int_id].IR = 0;
    NVIC_ClearPendingIRQ((IRQn_Type) cpu_int_id);
}

void configureMCUInterrupt(unsigned int cpu_int_id, unsigned int IELS_bits, void(* isr)()) {
  R_ICU->IELSR[cpu_int_id] = IELS_bits << R_ICU_IELSR_IELS_Pos;
  NVIC_SetVector((IRQn_Type) cpu_int_id, (uint32_t) isr); // set vector entry to our handler
  NVIC_SetPriority((IRQn_Type) cpu_int_id, 14); // Priority lower than Serial (12)
  NVIC_EnableIRQ((IRQn_Type) cpu_int_id);
}

void configureGPT(R_GPT0_Type* r_gpt, unsigned int TPCS_bits) {
  GPT_OFF(r_gpt);
  // Make sure nobody else can start the count (see 22.2.5 and 22.2.6)
  r_gpt->GTSSR = (1 << R_GPT0_GTSSR_CSTRT_Pos); // only started w/ software
  r_gpt->GTPSR = (1 << R_GPT0_GTPSR_CSTOP_Pos); // only stopped w/ software

  r_gpt->GTCR = TPCS_bits << 24;
}

void startGPTcount(R_GPT0_Type* r_gpt, unsigned int ticks) {
  GPT_OFF(r_gpt);
  r_gpt->GTPR = ticks;
  GPT_START(r_gpt);
}

void stopPlay(unsigned int voice) {
  const Output& out = outputs[voice];
  GPT_OFF(out.timer);
  out.timer->GTCNT = 0;
  clearIRQ(out.irq);
  R_PFS->PORT[out.port].PIN[out.pin].PmnPFS_b.PODR = 0;
}

void playNote(unsigned int voice, int freq) {
  stopPlay(voice);
  if (freq > 0) {
    startGPTcount(outputs[voice].timer, CLOCKFREQ / (2 * freq));
  }
}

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

void resultNoteISR() {
  const int GPT3_Hz = 46875;

  stopPlay(0);
  if (songPos >= songLen){
    GPT_OFF(R_GPT3);
    resultPlaying = false;
    running = false;
    return;
  }
  if (noteFrequencies[songPos] > 0) {
    playNote(0, noteFrequencies[songPos]);
  }
  startGPTcount(R_GPT3, GPT3_Hz * noteDurations[songPos] / 1000);
  songPos++;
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
    for (const char* p = text; *p; ++p) {
      if (*p == ':') ++colons;
      else if (colons == 2 && *p == ',') ++count;
    }
    if (colons != 2 || count > MUSIC_NOTE_CAPACITY) return false;

    Track& track = section.voices[voice];
    track.songLen = rtttlToBuffers(text, track.noteFrequencies, track.noteDurations);
    if (track.songLen <= 0 || (unsigned int) track.songLen > MUSIC_NOTE_CAPACITY) return false;
    unsigned int total = 0;
    for (int n = 0; n < track.songLen; ++n) {
      int frequency = track.noteFrequencies[n];
      if (track.noteDurations[n] <= 0 || frequency < 0) return false;
      if (frequency > 0) {
        unsigned int ticks = CLOCKFREQ / (2U * frequency);
        if (ticks == 0 || ticks > 65535U) return false;
      }
      total += (unsigned int) track.noteDurations[n];
    }
    if (total != MUSIC_SECTION_MS) return false;
  }
  return true;
}

void startCurrentNote(unsigned int voice) {
  const Track& track = sections[activeSlot].voices[voice];
  unsigned int pos = positions[voice];
  if (pos < (unsigned int) track.songLen) {
    remaining[voice] = (unsigned int) track.noteDurations[pos];
    if (voice == 3) startDrum(track.noteFrequencies[pos]);
    else {
      gateRemaining[voice] = remaining[voice] * MUSIC_GATE_PERCENT[voice] / 100;
      playNote(voice, track.noteFrequencies[pos]);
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
    resultNoteISR();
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
  startGPTcount(R_GPT3, SCHEDULER_TICKS - 1);
  interrupts();
  return true;
}

void musicPlayResult(bool won) {
  musicStop();
  R_MSTP->MSTPCRD_b.MSTPD6 = 0;
  configureAudioHardware();
  configureGPT(R_GPT3, 5);

  noInterrupts();
  noteFrequencies = won ? WIN_FREQUENCIES : LOSE_FREQUENCIES;
  noteDurations = won ? WIN_DURATIONS : LOSE_DURATIONS;
  songLen = won ? sizeof(WIN_FREQUENCIES) / sizeof(WIN_FREQUENCIES[0])
                : sizeof(LOSE_FREQUENCIES) / sizeof(LOSE_FREQUENCIES[0]);
  songPos = 0;
  resultPlaying = true;
  running = true;
  resultNoteISR();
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
    Serial.println("ERROR PARSING SONG!");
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
  R_GPT3->GTCNT = 0;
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
