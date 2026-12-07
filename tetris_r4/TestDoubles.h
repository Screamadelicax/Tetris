#pragma once
// Test doubles for unit testing the main state machine. Only used when TESTING
// is defined. The test sets what each module reports; the doubles record how
// the state machine called them.

#include "TetrisGame.h"
#include "VersusGame.h"

// Stands in for tetris::Game.
struct MockGame {
  static const uint8_t SCREEN_MARK = 0xFF;   // every row full: "the game board was drawn"

  // Set by the test.
  tetris::State stateToReport = tetris::PLAYING;
  uint16_t linesToReport = 0;

  // Recorded.
  uint8_t beginCalls = 0;
  uint8_t updateCalls = 0;
  uint8_t lastActions = 0;

  void begin(uint32_t, tetris::Game::RandFn) { beginCalls++; }
  void update(uint32_t, uint8_t actions) { updateCalls++; lastActions = actions; }
  void render(uint32_t, uint8_t rows[tetris::H]) const {
    for (int8_t r = 0; r < tetris::H; r++) rows[r] = SCREEN_MARK;
  }
  tetris::State state() const { return stateToReport; }
  uint32_t score() const { return 0; }
  uint16_t lines() const { return linesToReport; }
};

// Stands in for tetris::VersusGame.
struct MockVersusGame {
  // Set by the test.
  tetris::VersusGame::State stateToReport = tetris::VersusGame::CONNECTING;
  bool opponentWonToReport = false;

  // Recorded.
  uint8_t beginCalls = 0;
  uint8_t updateCalls = 0;
  uint8_t garbageCalls = 0;
  uint16_t garbageSent = 0;
  uint8_t lossCalls = 0;

  void begin(uint32_t, tetris::Game::RandFn) { beginCalls++; }
  void updateSM(uint32_t, MockGame &) { updateCalls++; }
  tetris::VersusGame::State state() const { return stateToReport; }
  bool opponentWon() const { return opponentWonToReport; }
  void sendGarbage(uint16_t count) { garbageCalls++; garbageSent += count; }
  void sendLoss() { lossCalls++; }
};

// Inputs and outputs of the hardware-facing functions in tetris_r4.ino.
struct MockHardware {
  // Set by the test: true while the button on that pin is held down.
  bool buttonDown[14] = {false};

  // Recorded.
  uint8_t framesDrawn = 0;
  uint8_t lastRows[tetris::H] = {0};
  uint8_t musicStarts = 0;
  uint8_t resultSounds = 0;
  bool lastResultWon = false;
};

MockHardware mockHw;
