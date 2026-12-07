#pragma once
// Test doubles for the main state machine. Only used when TESTING is defined.
//
// Unit tests: the test sets what each module reports and the doubles record
// how the state machine called them.
// Integration tests: the doubles are pointed at the real modules. They then
// pass every call on and still record it.

#include "TetrisGame.h"
#include "VersusGame.h"
#include "TestLog.h"

// Stands in for tetris::Game.
struct MockGame {
  static const uint8_t SCREEN_MARK = 0xFF;   // every row full: "the game board was drawn"

  tetris::Game *real = nullptr;              // set by integration tests

  // Set by the test (used while real is null).
  tetris::State stateToReport = tetris::PLAYING;
  uint16_t linesToReport = 0;

  // Recorded.
  uint8_t beginCalls = 0;
  uint8_t updateCalls = 0;
  uint8_t lastActions = 0;

  void begin(uint32_t now, tetris::Game::RandFn rnd) {
    beginCalls++;
    testLog.add(EV_GAME_BEGIN);
    if (real) real->begin(now, rnd);
  }
  void update(uint32_t now, uint8_t actions) {
    updateCalls++;
    lastActions = actions;
    testLog.addRoutine(EV_GAME_UPDATE);
    if (real) real->update(now, actions);
  }
  void render(uint32_t now, uint8_t rows[tetris::H]) const {
    testLog.addRoutine(EV_GAME_RENDER);
    if (real) {
      real->render(now, rows);
    } else {
      for (int8_t r = 0; r < tetris::H; r++) rows[r] = SCREEN_MARK;
    }
  }
  tetris::State state() const { return real ? real->state() : stateToReport; }
  uint32_t score() const { return real ? real->score() : 0; }
  uint16_t lines() const { return real ? real->lines() : linesToReport; }
};

// Stands in for tetris::VersusGame.
struct MockVersusGame {
  tetris::VersusGame *real = nullptr;        // set by integration tests

  // Set by the test (used while real is null).
  tetris::VersusGame::State stateToReport = tetris::VersusGame::CONNECTING;
  bool opponentWonToReport = false;

  // Recorded.
  uint8_t beginCalls = 0;
  uint8_t updateCalls = 0;
  uint8_t garbageCalls = 0;
  uint16_t garbageSent = 0;
  uint8_t lossCalls = 0;

  void begin(uint32_t now, tetris::Game::RandFn rnd) {
    beginCalls++;
    testLog.add(EV_VERSUS_BEGIN);
    if (real) real->begin(now, rnd);
  }
  void updateSM(uint32_t now, MockGame &game) {
    updateCalls++;
    testLog.addRoutine(EV_VERSUS_UPDATE);
    if (real) real->updateSM(now, *game.real);
  }
  tetris::VersusGame::State state() const { return real ? real->state() : stateToReport; }
  bool opponentWon() const { return real ? real->opponentWon() : opponentWonToReport; }
  void sendGarbage(uint16_t count) {
    garbageCalls++;
    garbageSent += count;
    testLog.add(EV_SEND_GARBAGE, (uint8_t)count);
    if (real) real->sendGarbage(count);
  }
  void sendLoss() {
    lossCalls++;
    testLog.add(EV_SEND_LOSS);
    if (real) real->sendLoss();
  }
};

// Names the screen a frame shows: 'M' menu, 'C' connecting animation,
// 'W' win, 'L' loss, 'B' blank, 'G' anything else (the game board).
inline char classifyScreen(const uint8_t rows[tetris::H]) {
  static const uint8_t MENU_1P[5] = {0x64, 0xA6, 0x64, 0x24, 0x2E};
  static const uint8_t MENU_2P[5] = {0x6E, 0xA8, 0x64, 0x22, 0x2E};
  static const uint8_t WIN[5] = {0x22, 0x22, 0x2A, 0x2A, 0x14};
  static const uint8_t LOSS[5] = {0x04, 0x04, 0x04, 0x04, 0x1C};

  bool blank = true;
  bool middleOnly = true;   // every fixed screen uses rows 4 to 8 only
  for (int8_t r = 0; r < tetris::H; r++) {
    if (rows[r] != 0) {
      blank = false;
      if (r < 4 || r > 8) middleOnly = false;
    }
  }
  if (blank) return 'B';
  if (!middleOnly) return 'G';

  bool menu1 = true, menu2 = true, win = true, loss = true;
  for (uint8_t i = 0; i < 5; i++) {
    menu1 = menu1 && rows[4 + i] == MENU_1P[i];
    menu2 = menu2 && rows[4 + i] == MENU_2P[i];
    win = win && rows[4 + i] == WIN[i];
    loss = loss && rows[4 + i] == LOSS[i];
  }
  if (menu1 || menu2) return 'M';
  if (win) return 'W';
  if (loss) return 'L';

  bool dots = rows[4] == 0 && rows[5] == 0 && rows[7] == 0 && rows[8] == 0 &&
              (rows[6] == 0x02 || rows[6] == 0x0A || rows[6] == 0x2A);
  return dots ? 'C' : 'G';
}

// Inputs and outputs of the hardware-facing functions in tetris_r4.ino.
struct MockHardware {
  // Set by the test.
  bool buttonDown[14] = {false};   // true while the button on that pin is held down
  long randomValue = 0;            // gameRandom(n) returns randomValue % n

  // Recorded.
  uint16_t framesDrawn = 0;
  uint8_t lastRows[tetris::H] = {0};
  char lastScreen = '-';
  char loggedScreen = '-';
  uint8_t musicStarts = 0;
  uint8_t resultSounds = 0;
  bool lastResultWon = false;
  bool motorOn = false;

  void frameDrawn(const uint8_t rows[tetris::H]) {
    framesDrawn++;
    for (int8_t r = 0; r < tetris::H; r++) lastRows[r] = rows[r];
    lastScreen = classifyScreen(rows);
    testLog.addRoutine(EV_FRAME);
    // Blank frames belong to an animation, not to a new screen.
    if (lastScreen != 'B' && lastScreen != loggedScreen) {
      loggedScreen = lastScreen;
      testLog.add(EV_SCREEN, (uint8_t)lastScreen);
    }
  }
  void musicStarted() {
    musicStarts++;
    testLog.add(EV_MUSIC_START);
  }
  void resultSoundPlayed(bool won) {
    resultSounds++;
    lastResultWon = won;
    testLog.add(EV_RESULT_SOUND, won ? 'W' : 'L');
  }
  void motorWritten(bool on) {
    motorOn = on;
    testLog.add(EV_MOTOR, on ? 1 : 0);
  }
};

MockHardware mockHw;
