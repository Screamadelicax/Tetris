// Hold the board upright: rotate it 90 degrees counter-clockwise from the
// usual "USB on the left" position, so the USB-C port points DOWN. The
// matrix is then 8 columns wide and 12 rows tall. If the game looks
// upside-down, set FLIP_180 to 1.
//
// Controls: push-buttons from each pin to GND (internal pull-ups, no
// resistors needed). Alternatively type into the Serial Monitor at
// 115200 baud: a = left, d = right, w = rotate, s = down,
// x = hard drop
//
// The game logic lives in TetrisGame.h; versus networking lives in VersusGame.h.
// This file only handles the hardware: buttons, Serial and the LED matrix.

// #define TESTING // uncomment to test

#include "Arduino_LED_Matrix.h"
#include "TetrisGame.h"
#include "VersusGame.h"
#include "audio.h"
#include <WDT.h>
#ifdef TESTING
#include "TestDoubles.h"
#endif

#define FLIP_180 0

// ---------- pins ----------
const uint8_t PIN_LEFT   = 3;
const uint8_t PIN_RIGHT  = 2;
const uint8_t PIN_ROTATE = 4;
const uint8_t PIN_DOWN   = 5;
const uint8_t PIN_MOTOR  = 6;
const uint8_t PIN_DROP   = 7;
const uint32_t MOTOR_PULSE_MS = 100;
// ---------- button handling ----------
const uint32_t DEBOUNCE_MS   = 15;
const uint32_t REPEAT_DELAY  = 170;  // hold this long before auto-repeat...
const uint32_t REPEAT_EVERY  = 60;   // ...then repeat this often
const uint32_t VERSUS_LOADING_MS = 1200;
const uint32_t WATCHDOG_TIMEOUT_MS = 4000;

struct Button {
  uint8_t pin;
  uint8_t action;
  bool repeats;        // left/right/down auto-repeat when held
  bool stable;         // debounced state (true = pressed)
  bool lastRaw;
  uint32_t lastChange;
  uint32_t pressedAt;
  uint32_t lastRepeat;
};

Button buttons[] = {
  {PIN_LEFT,   tetris::A_LEFT,   true },
  {PIN_RIGHT,  tetris::A_RIGHT,  true },
  {PIN_ROTATE, tetris::A_ROTATE, false},
  {PIN_DOWN,   tetris::A_DOWN,   true },
  {PIN_DROP,   tetris::A_DROP,   false},
};
const uint8_t NUM_BUTTONS = sizeof(buttons) / sizeof(buttons[0]);

#ifndef TESTING // unit testing turned off: normal behavior
bool buttonPressed(uint8_t pin) {
  return digitalRead(pin) == LOW;                 // pressed pulls to GND
}
#else // unit testing turned on: return the level set by the test
bool buttonPressed(uint8_t pin) {
  return mockHw.buttonDown[pin];
}
#endif

uint8_t pollButtons(uint32_t now) {
  uint8_t actions = 0;
  for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
    Button &b = buttons[i];
    bool raw = buttonPressed(b.pin);
    if (raw != b.lastRaw) { b.lastRaw = raw; b.lastChange = now; }
    if (now - b.lastChange >= DEBOUNCE_MS && raw != b.stable) {
      b.stable = raw;
      if (b.stable) {                               // new press
        actions |= b.action;
        b.pressedAt = b.lastRepeat = now;
      }
    } else if (b.stable && b.repeats &&
               now - b.pressedAt >= REPEAT_DELAY &&
               now - b.lastRepeat >= REPEAT_EVERY) {
      actions |= b.action;                          // held: auto-repeat
      b.lastRepeat = now;
    }
  }
  return actions;
}

uint8_t pollSerial() {
  uint8_t actions = 0;
  while (Serial.available()) {
    switch (Serial.read()) {
      case 'a': case 'A': actions |= tetris::A_LEFT;   break;
      case 'd': case 'D': actions |= tetris::A_RIGHT;  break;
      case 'w': case 'W': actions |= tetris::A_ROTATE; break;
      case 's': case 'S': actions |= tetris::A_DOWN;   break;
      case 'x': case 'X': case ' ': actions |= tetris::A_DROP; break;
    }
  }
  return actions;
}

// ---------- display ----------
ArduinoLEDMatrix matrix;
uint8_t frame[8][12];                 // the matrix's native layout: 8 rows x 12 cols
uint8_t shown[tetris::H];             // last thing we drew, to skip redundant redraws
bool firstDraw = true;

enum Mode : uint8_t { MODE_SINGLE, MODE_VERSUS };
Mode selectedMode = MODE_SINGLE;
bool menuChoiceVersus = false;
enum ControlState : uint8_t {
  S0_MENU,
  S1_CONNECT,
  S2_PLAY,
  S3_CLEAR,
  S4_SINGLE_OVER,
  S5_VERSUS_WIN,
  S6_VERSUS_LOSS
};
ControlState controlState = S0_MENU;
uint16_t reportedLines = 0;
bool versusResultShown = false;
bool versusMusicStarted = false;
bool resultSoundPlayed = false;
bool motorPulseActive = false;
uint32_t motorPulseEndsAt = 0;
uint8_t connectionFrame = 255;
uint32_t versusLoadingUntil = 0;
#ifndef TESTING // unit testing turned off: normal behavior
tetris::Game game;
tetris::VersusGame versus;
#else // unit testing turned on: the state machine talks to doubles
MockGame game;
MockVersusGame versus;
#endif
long gameRandom(long n);
void drawRows(const uint8_t rows[tetris::H]);

void drawGame(uint32_t now) {
  uint8_t rows[tetris::H];
  game.render(now, rows);
  bool changed = firstDraw;
  for (int8_t r = 0; r < tetris::H; r++) {
    if (rows[r] != shown[r]) {
      changed = true;
      shown[r] = rows[r];
    }
  }
  if (changed) {
    drawRows(rows);
    firstDraw = false;
  }
}

void startGameMusic() {
  resultSoundPlayed = false;
#ifndef TESTING // unit testing turned off: normal behavior
  if (!musicBegin()) Serial.println(F("ERROR STARTING MUSIC!"));
#else // unit testing turned on: record the call
  mockHw.musicStarted();
#endif
}

void playResultSound(bool won) {
  if (resultSoundPlayed) return;
#ifndef TESTING // unit testing turned off: normal behavior
  musicPlayResult(won);
#else // unit testing turned on: record the call
  mockHw.resultSoundPlayed(won);
#endif
  resultSoundPlayed = true;
}

#ifndef TESTING // unit testing turned off: normal behavior
void setMotor(bool on) {
  digitalWrite(PIN_MOTOR, on ? HIGH : LOW);
}
#else // unit testing turned on: record the call
void setMotor(bool on) {
  mockHw.motorWritten(on);
}
#endif

void startMotorPulse(uint32_t now) {
  setMotor(true);
  motorPulseEndsAt = now + MOTOR_PULSE_MS;
  motorPulseActive = true;
}

void updateMotor(uint32_t now) {
  if (motorPulseActive && (int32_t)(now - motorPulseEndsAt) >= 0) {
    setMotor(false);
    motorPulseActive = false;
  }
}

void drawMenu() {
  uint8_t rows[tetris::H] = {0};

  const uint8_t digit[5] = {
    menuChoiceVersus ? 7 : 2,
    menuChoiceVersus ? 4 : 3,
    menuChoiceVersus ? 2 : 2,
    menuChoiceVersus ? 1 : 2,
    7
  };
  const uint8_t p[5] = {3, 5, 3, 1, 1};

  // Show only one centered choice: 1P initially, then 2P after left/right.
  for (uint8_t r = 0; r < 5; r++) {
    rows[4 + r] |= (uint8_t)(digit[r] << 1);
    rows[4 + r] |= (uint8_t)(p[r] << 5);
  }
  drawRows(rows);
}

void showVersusConnection(uint32_t now) {
  uint8_t frameIndex = (now / 300) % 4;
  if (frameIndex == connectionFrame) return;
  connectionFrame = frameIndex;

  uint8_t rows[tetris::H] = {0};

  // Repeat: one dot, two dots, three dots, then an empty frame.
  uint8_t dotCount = frameIndex;
  if (dotCount >= 1) rows[6] |= 0x02;
  if (dotCount >= 2) rows[6] |= 0x08;
  if (dotCount >= 3) rows[6] |= 0x20;
  drawRows(rows);
}

void showVersusResult(bool won) {
  if (versusResultShown) return;
  uint8_t rows[tetris::H] = {0};

  // These are 5x5 glyphs in board coordinates. Keeping the glyphs in the
  // board's orientation makes their direction match the falling pieces.
  if (won) {
    rows[4] = 0x22;
    rows[5] = 0x22;
    rows[6] = 0x2A;
    rows[7] = 0x2A;
    rows[8] = 0x14;
  } else {
    rows[4] = 0x04;
    rows[5] = 0x04;
    rows[6] = 0x04;
    rows[7] = 0x04;
    rows[8] = 0x1C;
  }
  drawRows(rows);
  playResultSound(won);
  versusResultShown = true;
}

void drawRows(const uint8_t rows[tetris::H]) {
  // board (row r, col c), r = 0 at the top, maps to matrix (c, 11 - r):
  // the top of the game is the matrix's right edge.
  for (int8_t r = 0; r < tetris::H; r++) {
    for (int8_t c = 0; c < tetris::W; c++) {
      bool on = (rows[r] >> c) & 1;
#if FLIP_180
      frame[tetris::W - 1 - c][r] = on;
#else
      frame[c][tetris::H - 1 - r] = on;
#endif
    }
  }
#ifndef TESTING // unit testing turned off: normal behavior
  matrix.renderBitmap(frame, 8, 12);
#else // unit testing turned on: record what would be shown
  mockHw.frameDrawn(rows);
#endif
}

// ---------- game ----------
#ifndef TESTING // unit testing turned off: normal behavior
long gameRandom(long n) { return random(n); }
#else // unit testing turned on: return the value set by the test
long gameRandom(long n) { return mockHw.randomValue % n; }
#endif

tetris::State lastState;

void setup() {
  Serial.begin(115200);
#ifdef TESTING
  while (true) {
    // This board does not wait for the Serial Monitor, so ask before starting.
    while (!Serial.available()) {
      Serial.println("Send any character to run the tests");
      delay(2000);
    }
    delay(50);
    while (Serial.available()) Serial.read();

    if (testAll() && testGame() && testButtons() && testDisplay() &&
        testAudio() && testMotor() && testVersus() &&
        testIntegration() && testMusicLoading()) {
      Serial.println("ALL TESTS PASSED");
    } else {
      Serial.println("TESTS FAILED: the lines marked FAILED and \"check failed\" above show which test and why");
    }
  }
#endif
  if (!WDT.begin(WATCHDOG_TIMEOUT_MS)) {
    Serial.println(F("ERROR INITIALIZING WATCHDOG"));
    while (true) {}
  }

  musicReserveTimers();
  matrix.begin();
  for (uint8_t i = 0; i < NUM_BUTTONS; i++) pinMode(buttons[i].pin, INPUT_PULLUP);
  pinMode(PIN_MOTOR, OUTPUT);
  digitalWrite(PIN_MOTOR, LOW);

  // Floating analog pin + timing = a different piece order each power-up.
  randomSeed(analogRead(A0) ^ micros());

  game.begin(millis(), gameRandom);
  lastState = game.state();
  controlState = S0_MENU;
  Serial.println(F("Tetris! left/right select mode, rotate confirms."));
  drawMenu();
}

void updateSM(uint32_t now, uint8_t actions) {
  bool versusUpdated = false;

  if (controlState == S0_MENU) {
    if (actions & (tetris::A_LEFT | tetris::A_RIGHT)) {
      menuChoiceVersus = !menuChoiceVersus;
      drawMenu();
    }
    if (actions & tetris::A_ROTATE) {
      selectedMode = menuChoiceVersus ? MODE_VERSUS : MODE_SINGLE;
      if (selectedMode == MODE_VERSUS) {
        controlState = S1_CONNECT;
        reportedLines = 0;
        versusResultShown = false;
        versusMusicStarted = false;
        resultSoundPlayed = false;
        connectionFrame = 255;
        versus.begin(now, gameRandom);
        versusLoadingUntil = now + VERSUS_LOADING_MS;
        showVersusConnection(now);
        Serial.println(F("Searching for another Tetris board..."));
      } else {
        controlState = S2_PLAY;
        game.begin(now, gameRandom);
        lastState = game.state();
        startGameMusic();
      }
    }
    return;
  }

  if (controlState == S1_CONNECT) {
    versus.updateSM(now, game);
    versusUpdated = true;
    if (versus.state() == tetris::VersusGame::PLAYING && !versusMusicStarted) {
      startGameMusic();
      versusMusicStarted = true;
    }

    if (versus.state() == tetris::VersusGame::FINISHED) {
      controlState = versus.opponentWon() ? S5_VERSUS_WIN : S6_VERSUS_LOSS;
      showVersusResult(versus.opponentWon());
      return;
    }

    if (now < versusLoadingUntil ||
        versus.state() == tetris::VersusGame::CONNECTING) {
      showVersusConnection(now);
      return;
    }
    controlState = S2_PLAY;
    lastState = game.state();
  }

  if (controlState == S5_VERSUS_WIN || controlState == S6_VERSUS_LOSS) {
    versus.updateSM(now, game);
    showVersusResult(controlState == S5_VERSUS_WIN);
    return;
  }

  bool versusGame = selectedMode == MODE_VERSUS;
  if (versusGame && !versusUpdated) {
    versus.updateSM(now, game);
    if (versus.state() == tetris::VersusGame::FINISHED) {
      controlState = versus.opponentWon() ? S5_VERSUS_WIN : S6_VERSUS_LOSS;
      showVersusResult(versus.opponentWon());
      return;
    }
  }

  tetris::State previousState = lastState;
  game.update(now, actions);
  if (previousState == tetris::GAME_OVER && game.state() == tetris::PLAYING) {
    startGameMusic();
  }
  if (versusGame && game.lines() > reportedLines) {
    versus.sendGarbage(game.lines() - reportedLines);
    reportedLines = game.lines();
  }

  if (game.state() != lastState) {
    lastState = game.state();
    if (lastState == tetris::GAME_OVER) {
      Serial.print(F("Game over! Score: ")); Serial.print(game.score());
      Serial.print(F("  Lines: "));         Serial.println(game.lines());
      if (versusGame) {
        playResultSound(false);
        versus.sendLoss();
        Serial.println(F("You lose. Reset the board to play again."));
      } else {
        playResultSound(false);
        Serial.println(F("Press any button to play again."));
      }
    } else if (lastState == tetris::CLEARING) {
      startMotorPulse(now);
      Serial.print(F("Lines: ")); Serial.print(game.lines());
      Serial.print(F("  Score: ")); Serial.println(game.score());
    }
  }

  if (game.state() == tetris::GAME_OVER) {
    controlState = versusGame ? S6_VERSUS_LOSS : S4_SINGLE_OVER;
  } else if (game.state() == tetris::CLEARING) {
    controlState = S3_CLEAR;
  } else {
    controlState = S2_PLAY;
  }

  drawGame(now);
  if (controlState == S6_VERSUS_LOSS) showVersusResult(false);
}

void controlStep(uint32_t now) {
  updateMotor(now);
  uint8_t actions = pollButtons(now) | pollSerial();
  updateSM(now, actions);
}

void loopOnce() {
  musicUpdate();
  controlStep(millis());
}

void loop() {
  loopOnce();
  WDT.refresh();
}
