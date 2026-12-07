/*
 * Unit tests. Uncomment #define TESTING in tetris_r4.ino to run them.
 * Results are printed to the Serial Monitor at 115200 baud.
 */

#ifdef TESTING

/*
 * A struct to keep all state machine inputs in one place
 */
typedef struct {
  uint32_t now;
  uint8_t actions;
  tetris::State gameState;                // reported by the game module
  uint16_t gameLines;
  tetris::VersusGame::State versusState;  // reported by the versus module
  bool opponentWon;
} state_inputs;

/*
 * The state and state variables of the main state machine
 */
typedef struct {
  ControlState state;
  Mode selectedMode;
  bool menuChoiceVersus;
  uint16_t reportedLines;
  bool versusMusicStarted;
  uint32_t versusLoadingUntil;
  tetris::State lastState;
  bool versusResultShown;
  bool resultSoundPlayed;
} full_state;

/*
 * What the state machine did to the other modules during one update
 */
typedef struct {
  uint8_t gameBegins;
  uint8_t gameUpdates;
  uint8_t versusBegins;
  uint8_t versusUpdates;
  uint16_t garbageSent;
  uint8_t lossesSent;
  uint8_t musicStarts;
  char resultSound;  // '-' none, 'W' win cue, 'L' lose cue
  bool motorPulse;
  char screen;       // '-' nothing drawn, 'M' menu, 'C' connecting, 'G' game board, 'W' win, 'L' loss
} state_outputs;

bool testTransition(full_state start,
                    full_state end,
                    state_inputs inputs,
                    state_outputs outputs,
                    bool verbos);
const char* s2str(ControlState s);
void loadState(full_state fs);
full_state readState();
state_outputs readOutputs();
void printState(const char* label, full_state fs);
void printOutputs(const char* label, state_outputs o);
void expectControlState(ControlState expected);

/*
 * Helper function for printing states
 */
const char* s2str(ControlState s) {
  switch(s) {
    case S0_MENU:
    return "(0) MENU";
    case S1_CONNECT:
    return "(1) CONNECT";
    case S2_PLAY:
    return "(2) PLAY";
    case S3_CLEAR:
    return "(3) CLEAR";
    case S4_SINGLE_OVER:
    return "(4) SINGLE_OVER";
    case S5_VERSUS_WIN:
    return "(5) VERSUS_WIN";
    case S6_VERSUS_LOSS:
    return "(6) VERSUS_LOSS";
    default:
    return "???";
  }
}

/*
 * Helper function for printing game states
 */
const char* g2str(tetris::State s) {
  switch(s) {
    case tetris::PLAYING:
    return "PLAYING";
    case tetris::CLEARING:
    return "CLEARING";
    case tetris::GAME_OVER:
    return "GAME_OVER";
    default:
    return "???";
  }
}

/*
 * Re-initializes the state machine variables, the button state and all doubles
 */
void reset() {
  game = MockGame();
  versus = MockVersusGame();
  mockHw = MockHardware();
  testNet = TestNetwork();
  testModem = TestModem();
  testLog = TestLog();

  controlState = S0_MENU;
  selectedMode = MODE_SINGLE;
  menuChoiceVersus = false;
  reportedLines = 0;
  versusResultShown = false;
  versusMusicStarted = false;
  resultSoundPlayed = false;
  motorPulseActive = false;
  motorPulseEndsAt = 0;
  connectionFrame = 255;
  versusLoadingUntil = 0;
  lastState = tetris::PLAYING;
  firstDraw = true;
  for (int8_t r = 0; r < tetris::H; r++) shown[r] = 0;

  for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
    buttons[i].stable = false;
    buttons[i].lastRaw = false;
    buttons[i].lastChange = 0;
    buttons[i].pressedAt = 0;
    buttons[i].lastRepeat = 0;
  }
}

void loadState(full_state fs) {
  controlState = fs.state;
  selectedMode = fs.selectedMode;
  menuChoiceVersus = fs.menuChoiceVersus;
  reportedLines = fs.reportedLines;
  versusMusicStarted = fs.versusMusicStarted;
  versusLoadingUntil = fs.versusLoadingUntil;
  lastState = fs.lastState;
  versusResultShown = fs.versusResultShown;
  resultSoundPlayed = fs.resultSoundPlayed;
}

full_state readState() {
  return {controlState, selectedMode, menuChoiceVersus, reportedLines, versusMusicStarted,
          versusLoadingUntil, lastState, versusResultShown, resultSoundPlayed};
}

/*
 * Collects what the doubles recorded during the last update
 */
state_outputs readOutputs() {
  char sound = '-';
  if (mockHw.resultSounds == 1) sound = mockHw.lastResultWon ? 'W' : 'L';
  else if (mockHw.resultSounds > 1) sound = '?';

  char screen = mockHw.framesDrawn > 0 ? mockHw.lastScreen : '-';

  return {game.beginCalls, game.updateCalls, versus.beginCalls, versus.updateCalls,
          versus.garbageSent, versus.lossCalls, mockHw.musicStarts, sound, motorPulseActive, screen};
}

void printState(const char* label, full_state fs) {
  char sToPrint[200];
  sprintf(sToPrint, "%s %12s | %12s | %16d | %13d | %18d | %18lu | %9s | %17d | %17d",
          label, s2str(fs.state), fs.selectedMode == MODE_VERSUS ? "2P" : "1P", fs.menuChoiceVersus, fs.reportedLines,
          fs.versusMusicStarted, (unsigned long) fs.versusLoadingUntil, g2str(fs.lastState),
          fs.versusResultShown, fs.resultSoundPlayed);
  Serial.println(sToPrint);
}

void printOutputs(const char* label, state_outputs o) {
  char sToPrint[200];
  sprintf(sToPrint, "%s %10d | %11d | %12d | %13d | %11d | %10d | %11d | %11c | %10d | %6c",
          label, o.gameBegins, o.gameUpdates, o.versusBegins, o.versusUpdates, o.garbageSent,
          o.lossesSent, o.musicStarts, o.resultSound, o.motorPulse, o.screen);
  Serial.println(sToPrint);
}

/*
 * Given a start state (including state variables) and inputs, tests that
 * updateSM ends in the correct state, updates the state variables correctly
 * and calls the other modules as expected
 * returns true if this is the case (test passed) and false otherwise (test failed)
 */
bool testTransition(full_state start,
                    full_state end,
                    state_inputs inputs,
                    state_outputs outputs,
                    bool verbos) {
  loadState(start);
  game.stateToReport = inputs.gameState;
  game.linesToReport = inputs.gameLines;
  versus.stateToReport = inputs.versusState;
  versus.opponentWonToReport = inputs.opponentWon;

  updateSM(inputs.now, inputs.actions);

  full_state res = readState();
  state_outputs out = readOutputs();

  bool passedTest = (res.state == end.state &&
                     res.selectedMode == end.selectedMode &&
                     res.menuChoiceVersus == end.menuChoiceVersus &&
                     res.reportedLines == end.reportedLines &&
                     res.versusMusicStarted == end.versusMusicStarted &&
                     res.versusLoadingUntil == end.versusLoadingUntil &&
                     res.lastState == end.lastState &&
                     res.versusResultShown == end.versusResultShown &&
                     res.resultSoundPlayed == end.resultSoundPlayed &&
                     out.gameBegins == outputs.gameBegins &&
                     out.gameUpdates == outputs.gameUpdates &&
                     out.versusBegins == outputs.versusBegins &&
                     out.versusUpdates == outputs.versusUpdates &&
                     out.garbageSent == outputs.garbageSent &&
                     out.lossesSent == outputs.lossesSent &&
                     out.musicStarts == outputs.musicStarts &&
                     out.resultSound == outputs.resultSound &&
                     out.motorPulse == outputs.motorPulse &&
                     out.screen == outputs.screen &&
                     // the game module must receive the actions unchanged
                     (game.updateCalls == 0 || game.lastActions == inputs.actions));
  if (! verbos) {
    return passedTest;
  } else if (passedTest) {
    char sToPrint[200];
    sprintf(sToPrint, "Test from %s to %s PASSED", s2str(start.state), s2str(end.state));
    Serial.println(sToPrint);
    return true;
  } else {
    char sToPrint[200];
    sprintf(sToPrint, "Test from %s to %s FAILED", s2str(start.state), s2str(end.state));
    Serial.println(sToPrint);
    sprintf(sToPrint, "End state expected: %s | actual: %s", s2str(end.state), s2str(res.state));
    Serial.println(sToPrint);
    sprintf(sToPrint, "Inputs: now %lu | actions %d | gameState %s | gameLines %d | versusState %s | opponentWon %s",
            (unsigned long) inputs.now, inputs.actions, g2str(inputs.gameState), inputs.gameLines,
            v2str(inputs.versusState), inputs.opponentWon ? "true" : "false");
    Serial.println(sToPrint);
    sprintf(sToPrint, "          %12s | %12s | %16s | %13s | %18s | %18s | %9s | %17s | %17s",
            "state", "selectedMode", "menuChoiceVersus", "reportedLines", "versusMusicStarted",
            "versusLoadingUntil", "lastState", "versusResultShown", "resultSoundPlayed");
    Serial.println(sToPrint);
    printState("starting:", start);
    printState("expected:", end);
    printState("actual:  ", res);
    sprintf(sToPrint, "          %10s | %11s | %12s | %13s | %11s | %10s | %11s | %11s | %10s | %6s",
            "gameBegins", "gameUpdates", "versusBegins", "versusUpdates", "garbageSent",
            "lossesSent", "musicStarts", "resultSound", "motorPulse", "screen");
    Serial.println(sToPrint);
    printOutputs("expected:", outputs);
    printOutputs("actual:  ", out);
    Serial.println("");
    return false;
  }
}

/*
 * Short names for the values used in the test cases below
 */
const Mode m1P = MODE_SINGLE;
const Mode m2P = MODE_VERSUS;
const tetris::State gPLAY = tetris::PLAYING;
const tetris::State gCLEAR = tetris::CLEARING;
const tetris::State gOVER = tetris::GAME_OVER;
const tetris::VersusGame::State vCONN = tetris::VersusGame::CONNECTING;
const tetris::VersusGame::State vPLAY = tetris::VersusGame::PLAYING;
const tetris::VersusGame::State vDONE = tetris::VersusGame::FINISHED;
const uint8_t aLEFT = tetris::A_LEFT;
const uint8_t aROTATE = tetris::A_ROTATE;

/*
 * State machine test cases: one transition or non-transition each
 *
 * testStatesIn / testStatesOut:
 *   {state, selectedMode, menuChoiceVersus, reportedLines, versusMusicStarted,
 *    versusLoadingUntil, lastState, versusResultShown, resultSoundPlayed}
 * testInputs:
 *   {now, actions, gameState, gameLines, versusState, opponentWon}
 * testOutputs:
 *   {gameBegins, gameUpdates, versusBegins, versusUpdates, garbageSent,
 *    lossesSent, musicStarts, resultSound, motorPulse, screen}
 */
const int numTests = 24;

const char* const testNames[24] = {
  "A01 0-0 no input",
  "A02 0-0 toggle choice",
  "A03 0-2 confirm 1P",
  "A04 0-1 confirm 2P",
  "A05 1-1 still connecting",
  "A06 1-1 connected, loading screen not over",
  "A07 1-2 opponent found",
  "A08 2-2 1P keeps playing",
  "A09 2-3 1P line clear",
  "A10 2-3 2P line clear",
  "A11 2-4 1P game over",
  "A12 2-6 2P game over",
  "A13 2-5 2P opponent lost",
  "A14 3-3 2P still clearing",
  "A15 3-2 clear finished",
  "A16 3-4 1P game over after clear",
  "A17 3-6 2P game over during clear",
  "A18 3-5 2P opponent lost during clear",
  "A19 4-4 still game over",
  "A20 4-2 restart",
  "A21 5-5 win screen stays",
  "A22 6-6 loss screen stays",
  "A23 1-5 opponent lost while connecting",
  "A24 1-6 match finished while connecting",
};

const full_state testStatesIn[24] = {
  {S0_MENU,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A01
  {S0_MENU,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A02
  {S0_MENU,        m2P, false, 0, false, 0,    gOVER,  false, true },  // A03
  {S0_MENU,        m1P, true,  5, true,  0,    gPLAY,  true,  true },  // A04
  {S1_CONNECT,     m2P, true,  0, false, 0,    gPLAY,  false, false},  // A05
  {S1_CONNECT,     m2P, true,  0, false, 9000, gPLAY,  false, false},  // A06
  {S1_CONNECT,     m2P, true,  0, true,  1000, gPLAY,  false, false},  // A07
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A08
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A09
  {S2_PLAY,        m2P, true,  1, true,  0,    gPLAY,  false, false},  // A10
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A11
  {S2_PLAY,        m2P, true,  0, true,  0,    gPLAY,  false, false},  // A12
  {S2_PLAY,        m2P, true,  0, true,  0,    gPLAY,  false, false},  // A13
  {S3_CLEAR,       m2P, true,  2, true,  0,    gCLEAR, false, false},  // A14
  {S3_CLEAR,       m1P, false, 0, false, 0,    gCLEAR, false, false},  // A15
  {S3_CLEAR,       m1P, false, 0, false, 0,    gCLEAR, false, false},  // A16
  {S3_CLEAR,       m2P, true,  2, true,  0,    gCLEAR, false, false},  // A17
  {S3_CLEAR,       m2P, true,  2, true,  0,    gCLEAR, false, false},  // A18
  {S4_SINGLE_OVER, m1P, false, 0, false, 0,    gOVER,  false, true },  // A19
  {S4_SINGLE_OVER, m1P, false, 0, false, 0,    gOVER,  false, true },  // A20
  {S5_VERSUS_WIN,  m2P, true,  0, true,  0,    gPLAY,  true,  true },  // A21
  {S6_VERSUS_LOSS, m2P, true,  0, true,  0,    gOVER,  true,  true },  // A22
  {S1_CONNECT,     m2P, true,  0, true,  9000, gPLAY,  false, false},  // A23
  {S1_CONNECT,     m2P, true,  0, true,  9000, gPLAY,  false, false},  // A24
};

const full_state testStatesOut[24] = {
  {S0_MENU,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A01
  {S0_MENU,        m1P, true,  0, false, 0,    gPLAY,  false, false},  // A02
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A03
  {S1_CONNECT,     m2P, true,  0, false, 2200, gPLAY,  false, false},  // A04
  {S1_CONNECT,     m2P, true,  0, false, 0,    gPLAY,  false, false},  // A05
  {S1_CONNECT,     m2P, true,  0, true,  9000, gPLAY,  false, false},  // A06
  {S2_PLAY,        m2P, true,  0, true,  1000, gPLAY,  false, false},  // A07
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A08
  {S3_CLEAR,       m1P, false, 0, false, 0,    gCLEAR, false, false},  // A09
  {S3_CLEAR,       m2P, true,  3, true,  0,    gCLEAR, false, false},  // A10
  {S4_SINGLE_OVER, m1P, false, 0, false, 0,    gOVER,  false, true },  // A11
  {S6_VERSUS_LOSS, m2P, true,  0, true,  0,    gOVER,  true,  true },  // A12
  {S5_VERSUS_WIN,  m2P, true,  0, true,  0,    gPLAY,  true,  true },  // A13
  {S3_CLEAR,       m2P, true,  2, true,  0,    gCLEAR, false, false},  // A14
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A15
  {S4_SINGLE_OVER, m1P, false, 0, false, 0,    gOVER,  false, true },  // A16
  {S6_VERSUS_LOSS, m2P, true,  2, true,  0,    gOVER,  true,  true },  // A17
  {S5_VERSUS_WIN,  m2P, true,  2, true,  0,    gCLEAR, true,  true },  // A18
  {S4_SINGLE_OVER, m1P, false, 0, false, 0,    gOVER,  false, true },  // A19
  {S2_PLAY,        m1P, false, 0, false, 0,    gPLAY,  false, false},  // A20
  {S5_VERSUS_WIN,  m2P, true,  0, true,  0,    gPLAY,  true,  true },  // A21
  {S6_VERSUS_LOSS, m2P, true,  0, true,  0,    gOVER,  true,  true },  // A22
  {S5_VERSUS_WIN,  m2P, true,  0, true,  9000, gPLAY,  true,  true },  // A23
  {S6_VERSUS_LOSS, m2P, true,  0, true,  9000, gPLAY,  true,  true },  // A24
};

const state_inputs testInputs[24] = {
  {1000, 0,       gPLAY,  0, vCONN, false},  // A01
  {1000, aLEFT,   gPLAY,  0, vCONN, false},  // A02
  {1000, aROTATE, gPLAY,  0, vCONN, false},  // A03
  {1000, aROTATE, gPLAY,  0, vCONN, false},  // A04
  {5300, 0,       gPLAY,  0, vCONN, false},  // A05
  {5300, 0,       gPLAY,  0, vPLAY, false},  // A06
  {5000, 0,       gPLAY,  0, vPLAY, false},  // A07
  {5000, aLEFT,   gPLAY,  0, vCONN, false},  // A08
  {5000, 0,       gCLEAR, 1, vCONN, false},  // A09
  {5000, 0,       gCLEAR, 3, vPLAY, false},  // A10
  {5000, 0,       gOVER,  0, vCONN, false},  // A11
  {5000, 0,       gOVER,  0, vPLAY, false},  // A12
  {5000, 0,       gPLAY,  0, vDONE, true },  // A13
  {5000, 0,       gCLEAR, 2, vPLAY, false},  // A14
  {5000, 0,       gPLAY,  1, vCONN, false},  // A15
  {5000, 0,       gOVER,  1, vCONN, false},  // A16
  {5000, 0,       gOVER,  2, vPLAY, false},  // A17
  {5000, 0,       gCLEAR, 2, vDONE, true },  // A18
  {5000, 0,       gOVER,  0, vCONN, false},  // A19
  {5000, aROTATE, gPLAY,  0, vCONN, false},  // A20
  {5000, aROTATE, gPLAY,  0, vDONE, true },  // A21
  {5000, aROTATE, gOVER,  0, vDONE, false},  // A22
  {5000, 0,       gPLAY,  0, vDONE, true },  // A23
  {5000, 0,       gPLAY,  0, vDONE, false},  // A24
};

const state_outputs testOutputs[24] = {
  {0, 0, 0, 0, 0, 0, 0, '-', false, '-'},  // A01
  {0, 0, 0, 0, 0, 0, 0, '-', false, 'M'},  // A02
  {1, 0, 0, 0, 0, 0, 1, '-', false, '-'},  // A03
  {0, 0, 1, 0, 0, 0, 0, '-', false, 'C'},  // A04
  {0, 0, 0, 1, 0, 0, 0, '-', false, 'C'},  // A05
  {0, 0, 0, 1, 0, 0, 1, '-', false, 'C'},  // A06
  {0, 1, 0, 1, 0, 0, 0, '-', false, 'G'},  // A07
  {0, 1, 0, 0, 0, 0, 0, '-', false, 'G'},  // A08
  {0, 1, 0, 0, 0, 0, 0, '-', true,  'G'},  // A09
  {0, 1, 0, 1, 2, 0, 0, '-', true,  'G'},  // A10
  {0, 1, 0, 0, 0, 0, 0, 'L', false, 'G'},  // A11
  {0, 1, 0, 1, 0, 1, 0, 'L', false, 'L'},  // A12
  {0, 0, 0, 1, 0, 0, 0, 'W', false, 'W'},  // A13
  {0, 1, 0, 1, 0, 0, 0, '-', false, 'G'},  // A14
  {0, 1, 0, 0, 0, 0, 0, '-', false, 'G'},  // A15
  {0, 1, 0, 0, 0, 0, 0, 'L', false, 'G'},  // A16
  {0, 1, 0, 1, 0, 1, 0, 'L', false, 'L'},  // A17
  {0, 0, 0, 1, 0, 0, 0, 'W', false, 'W'},  // A18
  {0, 1, 0, 0, 0, 0, 0, '-', false, 'G'},  // A19
  {0, 1, 0, 0, 0, 0, 1, '-', false, 'G'},  // A20
  {0, 0, 0, 1, 0, 0, 0, '-', false, '-'},  // A21
  {0, 0, 0, 1, 0, 0, 0, '-', false, '-'},  // A22
  {0, 0, 0, 1, 0, 0, 0, 'W', false, 'W'},  // A23
  {0, 0, 0, 1, 0, 0, 0, 'L', false, 'L'},  // A24
};

/*
 * Helper function for printing versus states
 */
const char* v2str(tetris::VersusGame::State s) {
  switch(s) {
    case tetris::VersusGame::CONNECTING:
    return "CONNECTING";
    case tetris::VersusGame::PLAYING:
    return "PLAYING";
    case tetris::VersusGame::FINISHED:
    return "FINISHED";
    default:
    return "???";
  }
}

/*
 * Checks used by the module and integration tests. A failed check prints the
 * name of the test, what was checked, and the expected and actual values.
 * finishTest prints the verdict and returns whether every check passed.
 */
const char* currentTest = "";
bool currentTestOk = true;

void startTest(const char* name) {
  currentTest = name;
  currentTestOk = true;
}

void expectTrue(bool condition, const char* what) {
  if (condition) return;
  currentTestOk = false;
  Serial.print(currentTest);
  Serial.print(" check failed: ");
  Serial.println(what);
}

void expectEqual(long actual, long expected, const char* what) {
  if (actual == expected) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: %s | expected: %ld | actual: %ld", currentTest, what, expected, actual);
  Serial.println(sToPrint);
}

/*
 * Like expectEqual, for one row of the board (bit c is column c)
 */
void expectRow(uint8_t actual, uint8_t expected, const char* what) {
  if (actual == expected) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: %s | expected: 0x%02X | actual: 0x%02X", currentTest, what, expected, actual);
  Serial.println(sToPrint);
}

void expectGameState(tetris::State actual, tetris::State expected) {
  if (actual == expected) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: game state | expected: %s | actual: %s", currentTest, g2str(expected), g2str(actual));
  Serial.println(sToPrint);
}

void expectVersusState(tetris::VersusGame::State actual, tetris::VersusGame::State expected) {
  if (actual == expected) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: versus state | expected: %s | actual: %s", currentTest, v2str(expected), v2str(actual));
  Serial.println(sToPrint);
}

void expectControlState(ControlState expected) {
  if (controlState == expected) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: state machine | expected: %s | actual: %s", currentTest, s2str(expected), s2str(controlState));
  Serial.println(sToPrint);
}

bool finishTest() {
  Serial.print(currentTest);
  Serial.println(currentTestOk ? " PASSED" : " FAILED");
  return currentTestOk;
}

/*
 * Starts a game with a known first piece.
 * With gameRandom returning 0 the first piece is the I piece, standing
 * upright in column 4, and the second one is the right Z.
 */
void newGame(tetris::Game &g) {
  mockHw.randomValue = 0;
  g.begin(0, gameRandom);
}

bool sameCells(const tetris::Cell a[4], const tetris::Cell b[4]) {
  for (uint8_t i = 0; i < 4; i++) {
    if (a[i].x != b[i].x || a[i].y != b[i].y) return false;
  }
  return true;
}

/*
 * Game module: state transitions (B) and game rules (C)
 */
bool testGame() {
  const uint8_t COL4 = 0x10;           // only column 4 filled
  const uint8_t ALL_BUT_COL4 = 0xEF;   // full row except column 4
  const int8_t BOTTOM = tetris::H - 1;

  { // B01
    startTest("B01 PLAYING: valid move");
    tetris::Game g;
    newGame(g);
    g.update(1, tetris::A_LEFT);
    expectGameState(g.state(), tetris::PLAYING);
    expectEqual(g.piece()[0].x, 3, "piece column after moving left from column 4");
    if (!finishTest()) return false;
  }
  { // B02
    startTest("B02 PLAYING: move into the wall");
    tetris::Game g;
    newGame(g);
    for (uint8_t i = 0; i < 4; i++) g.update(1, tetris::A_LEFT);
    expectEqual(g.piece()[0].x, 0, "piece column after four moves left");
    g.update(1, tetris::A_LEFT);
    expectGameState(g.state(), tetris::PLAYING);
    expectEqual(g.piece()[0].x, 0, "piece column after moving into the wall");
    if (!finishTest()) return false;
  }
  { // B03
    startTest("B03 PLAYING: lock without a full row");
    tetris::Game g;
    newGame(g);
    g.update(1, tetris::A_DROP);
    expectRow(g.board()[BOTTOM], COL4, "bottom row holds the locked piece");
    expectRow(g.board()[BOTTOM - 3], COL4, "fourth row from the bottom holds the locked piece");
    expectRow(g.board()[BOTTOM - 4], 0, "row above the locked piece");
    expectEqual(g.pieceType(), 6, "type of the next piece");
    expectTrue(g.piece()[0].y <= 1, "the next piece is at the spawn position");
    expectGameState(g.state(), tetris::PLAYING);
    if (!finishTest()) return false;
  }
  { // B04
    startTest("B04 PLAYING -> CLEARING: lock completes a row");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    g.update(1, tetris::A_DROP);
    expectGameState(g.state(), tetris::CLEARING);
    expectEqual(g.lines(), 1, "lines cleared");
    if (!finishTest()) return false;
  }
  { // B05
    startTest("B05 PLAYING -> GAME_OVER: new piece does not fit");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[4] = COL4;  // the piece cannot fall, so it locks where the next one spawns
    g.update(1, tetris::A_DROP);
    expectGameState(g.state(), tetris::GAME_OVER);
    if (!finishTest()) return false;
  }
  { // B06 and B07
    startTest("B06 CLEARING: animation not finished");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    g.update(1, tetris::A_DROP);
    g.update(1 + tetris::CLEAR_ANIM_MS - 1, 0);
    expectGameState(g.state(), tetris::CLEARING);
    expectRow(g.board()[BOTTOM], tetris::FULL_ROW, "full row still on the board after 449 ms");
    if (!finishTest()) return false;

    startTest("B07 CLEARING -> PLAYING: row removed, rows above moved down");
    g.update(1 + tetris::CLEAR_ANIM_MS, 0);
    expectGameState(g.state(), tetris::PLAYING);
    expectRow(g.board()[BOTTOM], COL4, "bottom row after the clear");
    expectRow(g.board()[BOTTOM - 2], COL4, "third row from the bottom after the clear");
    expectRow(g.board()[BOTTOM - 3], 0, "fourth row from the bottom after the clear");
    if (!finishTest()) return false;
  }
  { // B08
    startTest("B08 CLEARING -> GAME_OVER: new piece does not fit");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    g.update(1, tetris::A_DROP);
    g.boardMutable()[0] = COL4;  // moves down one row with the clear and blocks the spawn cell
    g.update(1 + tetris::CLEAR_ANIM_MS, 0);
    expectGameState(g.state(), tetris::GAME_OVER);
    if (!finishTest()) return false;
  }
  { // B09 and B10
    startTest("B09 GAME_OVER: no input, or input during lockout");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[4] = COL4;
    g.update(1, tetris::A_DROP);
    g.update(500, 0);
    expectGameState(g.state(), tetris::GAME_OVER);
    g.update(1 + tetris::RESTART_LOCKOUT_MS - 1, tetris::A_LEFT);
    expectGameState(g.state(), tetris::GAME_OVER);
    if (!finishTest()) return false;

    startTest("B10 GAME_OVER -> PLAYING: restart after lockout");
    g.update(1 + tetris::RESTART_LOCKOUT_MS, tetris::A_LEFT);
    expectGameState(g.state(), tetris::PLAYING);
    uint8_t usedRows = 0;
    for (int8_t r = 0; r < tetris::H; r++) usedRows += g.board()[r] != 0;
    expectEqual(usedRows, 0, "rows still holding blocks after the restart");
    expectEqual(g.score(), 0, "score after the restart");
    if (!finishTest()) return false;
  }
  { // B11
    startTest("B11 CLEARING: defer incoming garbage until after the clear");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    g.update(1, tetris::A_DROP);
    g.addGarbage(1, 2);
    expectGameState(g.state(), tetris::CLEARING);
    expectRow(g.board()[BOTTOM], tetris::FULL_ROW, "clearing row remains unchanged during the animation");
    expectRow(g.board()[BOTTOM - 1], COL4, "board rows are unchanged while garbage is pending");

    g.update(1 + tetris::CLEAR_ANIM_MS, 0);
    expectGameState(g.state(), tetris::PLAYING);
    expectRow(g.board()[BOTTOM], (uint8_t)(tetris::FULL_ROW & ~1), "garbage row is applied after the clear");
    expectRow(g.board()[BOTTOM - 1], COL4, "remaining board shifts before the garbage row is added");
    if (!finishTest()) return false;
  }

  { // C01
    startTest("C01 two rotations make a half turn, four return every piece to its start");
    tetris::Game g;
    newGame(g);
    uint8_t typesSeen = 0;
    for (uint8_t n = 0; n < 7; n++) {
      for (int8_t r = 0; r < tetris::H; r++) g.boardMutable()[r] = 0;
      uint8_t type = g.pieceType();
      typesSeen |= 1 << type;
      for (uint8_t i = 0; i < 3; i++) g.move(0, 1);  // leave room above the piece
      tetris::Cell before[4];
      for (uint8_t i = 0; i < 4; i++) before[i] = g.piece()[i];
      char what[80];

      if (type == tetris::O_PIECE) {
        sprintf(what, "piece type %d (O): rotate() must refuse and leave it in place", type);
        expectTrue(!g.rotate() && sameCells(before, g.piece()), what);
      } else {
        // two quarter turns must mirror every square through the pivot (square 0);
        // a flip instead of a turn would bring the piece straight back
        bool turned = g.rotate();
        turned = g.rotate() && turned;
        bool halfTurn = true;
        for (uint8_t i = 0; i < 4; i++) {
          halfTurn = halfTurn && g.piece()[i].x == 2 * before[0].x - before[i].x
                              && g.piece()[i].y == 2 * before[0].y - before[i].y;
        }
        turned = g.rotate() && turned;
        turned = g.rotate() && turned;
        sprintf(what, "piece type %d: all four rotations succeed", type);
        expectTrue(turned, what);
        sprintf(what, "piece type %d: two rotations mirror every square through the pivot", type);
        expectTrue(halfTurn, what);
        sprintf(what, "piece type %d: four rotations return it to the start", type);
        expectTrue(sameCells(before, g.piece()), what);
      }
      g.update(1, tetris::A_DROP);  // lock it to get the next piece
    }
    expectEqual(typesSeen, 0x7F, "piece types seen in seven spawns (one bit per type)");
    if (!finishTest()) return false;
  }
  { // C02
    startTest("C02 a garbage row shifts the board up and has exactly one hole");
    tetris::Game g;
    newGame(g);
    for (uint8_t hole = 0; hole < tetris::W; hole++) {
      uint8_t before[tetris::H];
      for (int8_t r = 0; r < tetris::H; r++) before[r] = g.board()[r];
      mockHw.randomValue = hole;
      g.addGarbage(1, 1);
      char what[80];
      bool shifted = true;
      for (int8_t r = 0; r < BOTTOM; r++) shifted = shifted && g.board()[r] == before[r + 1];
      sprintf(what, "hole in column %d: the rows above moved up by one", hole);
      expectTrue(shifted, what);
      sprintf(what, "hole in column %d: new bottom row", hole);
      expectRow(g.board()[BOTTOM], (uint8_t) (tetris::FULL_ROW & ~(1 << hole)), what);
      expectGameState(g.state(), tetris::PLAYING);
    }
    if (!finishTest()) return false;
  }
  { // C03
    startTest("C03 clearing two rows that are not adjacent");
    tetris::Game g;
    newGame(g);
    g.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    g.boardMutable()[BOTTOM - 1] = 0x01;
    g.boardMutable()[BOTTOM - 2] = ALL_BUT_COL4;
    g.boardMutable()[BOTTOM - 3] = 0x02;
    g.update(1, tetris::A_DROP);
    expectGameState(g.state(), tetris::CLEARING);
    expectEqual(g.lines(), 2, "lines cleared");
    g.update(1 + tetris::CLEAR_ANIM_MS, 0);
    expectRow(g.board()[BOTTOM], 0x01 | COL4, "bottom row: the row that was between the two cleared ones");
    expectRow(g.board()[BOTTOM - 1], 0x02 | COL4, "second row from the bottom: the row that was above them");
    expectRow(g.board()[BOTTOM - 2], 0, "third row from the bottom");
    expectRow(g.board()[BOTTOM - 3], 0, "fourth row from the bottom");
    if (!finishTest()) return false;
  }

  Serial.println("All game tests passed!");
  return true;
}

/*
 * Buttons: debouncing and auto-repeat (D)
 */
bool testButtons() {
  { // D01
    startTest("D01 a glitch is ignored, a steady press gives one action");
    reset();
    expectEqual(pollButtons(0), 0, "actions with nothing pressed");
    mockHw.buttonDown[PIN_LEFT] = true;    // a 10 ms glitch
    expectEqual(pollButtons(100), 0, "actions when the level first changes");
    mockHw.buttonDown[PIN_LEFT] = false;
    expectEqual(pollButtons(110), 0, "actions when a 10 ms glitch ends");
    expectEqual(pollButtons(130), 0, "actions after the glitch");
    mockHw.buttonDown[PIN_LEFT] = true;    // a real press
    expectEqual(pollButtons(200), 0, "actions when the press starts");
    expectEqual(pollButtons(200 + DEBOUNCE_MS - 1), 0, "actions 1 ms before the debounce time");
    expectEqual(pollButtons(200 + DEBOUNCE_MS), tetris::A_LEFT, "actions at the debounce time (1 = left)");
    expectEqual(pollButtons(200 + DEBOUNCE_MS + 1), 0, "actions 1 ms after the press was reported");
    if (!finishTest()) return false;
  }
  { // D02
    startTest("D02 left repeats while held, rotate does not");
    reset();
    mockHw.buttonDown[PIN_LEFT] = true;
    mockHw.buttonDown[PIN_ROTATE] = true;
    pollButtons(0);
    const uint32_t pressed = DEBOUNCE_MS;
    expectEqual(pollButtons(pressed), tetris::A_LEFT | tetris::A_ROTATE, "actions when both presses are reported (5 = left + rotate)");
    expectEqual(pollButtons(pressed + REPEAT_DELAY - 1), 0, "actions 1 ms before the repeat delay");
    expectEqual(pollButtons(pressed + REPEAT_DELAY), tetris::A_LEFT, "actions at the repeat delay (1 = left only)");
    expectEqual(pollButtons(pressed + REPEAT_DELAY + REPEAT_EVERY - 1), 0, "actions 1 ms before the next repeat");
    expectEqual(pollButtons(pressed + REPEAT_DELAY + REPEAT_EVERY), tetris::A_LEFT, "actions at the next repeat (1 = left only)");
    if (!finishTest()) return false;
  }

  Serial.println("All button tests passed!");
  return true;
}

/*
 * Returns true if drawing a board with only cell (row, col) lit turns on
 * exactly the matching LED of the matrix frame
 */
bool cellMapsToLed(int8_t row, int8_t col) {
  uint8_t rows[tetris::H] = {0};
  rows[row] = 1 << col;
  drawRows(rows);

#if FLIP_180
  const int8_t x = tetris::W - 1 - col, y = row;
#else
  const int8_t x = col, y = tetris::H - 1 - row;
#endif
  uint8_t lit = 0;
  for (int8_t i = 0; i < 8; i++) {
    for (int8_t j = 0; j < 12; j++) lit += frame[i][j];
  }
  return lit == 1 && frame[x][y] == 1;
}

/*
 * Checks rows 4 to 8 of the last frame, where the menu and result screens are drawn
 */
void expectScreenRows(uint8_t r4, uint8_t r5, uint8_t r6, uint8_t r7, uint8_t r8, const char* what) {
  const uint8_t expected[tetris::H] = {0, 0, 0, 0, r4, r5, r6, r7, r8, 0, 0, 0};
  bool same = true;
  for (int8_t r = 0; r < tetris::H; r++) same = same && mockHw.lastRows[r] == expected[r];
  if (same) return;
  currentTestOk = false;
  char sToPrint[200];
  sprintf(sToPrint, "%s check failed: %s | expected rows 4-8: %02X %02X %02X %02X %02X | actual: %02X %02X %02X %02X %02X",
          currentTest, what, r4, r5, r6, r7, r8, mockHw.lastRows[4], mockHw.lastRows[5],
          mockHw.lastRows[6], mockHw.lastRows[7], mockHw.lastRows[8]);
  Serial.println(sToPrint);
}

/*
 * Display: board-to-matrix mapping and the fixed screens (E)
 */
bool testDisplay() {
  { // E01
    startTest("E01 board corners light the right LEDs");
    reset();
    expectTrue(cellMapsToLed(0, 0), "top-left cell lights exactly its own LED");
    expectTrue(cellMapsToLed(0, tetris::W - 1), "top-right cell lights exactly its own LED");
    expectTrue(cellMapsToLed(tetris::H - 1, 0), "bottom-left cell lights exactly its own LED");
    if (!finishTest()) return false;
  }
  { // E02
    startTest("E02 menu and result screens");
    reset();
    menuChoiceVersus = false;
    drawMenu();
    expectScreenRows(0x64, 0xA6, 0x64, 0x24, 0x2E, "1P menu");
    menuChoiceVersus = true;
    drawMenu();
    expectScreenRows(0x6E, 0xA8, 0x64, 0x22, 0x2E, "2P menu");
    showVersusResult(true);
    expectScreenRows(0x22, 0x22, 0x2A, 0x2A, 0x14, "W screen");
    versusResultShown = false;
    showVersusResult(false);
    expectScreenRows(0x04, 0x04, 0x04, 0x04, 0x1C, "L screen");
    if (!finishTest()) return false;
  }

  Serial.println("All display tests passed!");
  return true;
}

/*
 * Audio: the score data and the drum synthesis (F)
 */
bool testAudio() {
  { // F01
    startTest("F01 every section of the score parses and lasts 6400 ms");
    for (unsigned int i = 0; i < MUSIC_SECTIONS; i++) {
      char what[80];
      sprintf(what, "section %u of 16 (counting from 0) loads", i);
      expectTrue(loadSection(0, i), what);
    }
    if (!finishTest()) return false;
  }
  { // F02
    startTest("F02 kick drum sweep and silence");
    expectEqual(percussionFrequency(65, 0, 1), 330, "kick frequency at 0 ms");
    expectEqual(percussionFrequency(65, 41, 1), 125, "kick frequency at 41 ms");
    expectEqual(percussionFrequency(65, 42, 1), 0, "kick frequency at 42 ms");
    expectEqual(percussionFrequency(0, 0, 1), 0, "frequency for an unknown trigger");
    if (!finishTest()) return false;
  }

  Serial.println("All audio tests passed!");
  return true;
}

/*
 * Motor: pulse length (G)
 */
bool testMotor() {
  { // G01
    startTest("G01 motor pulse stops after 100 ms");
    reset();
    startMotorPulse(1000);
    updateMotor(1000 + MOTOR_PULSE_MS - 1);
    expectTrue(motorPulseActive, "pulse still active after 99 ms");
    updateMotor(1000 + MOTOR_PULSE_MS);
    expectTrue(!motorPulseActive, "pulse ended after 100 ms");
    if (!finishTest()) return false;
  }

  Serial.println("All motor tests passed!");
  return true;
}

/*
 * Advances the test clock and updates the versus module once
 */
void stepVersus(tetris::VersusGame &v, tetris::Game &g, uint32_t ms) {
  testNet.clock += ms;
  v.updateSM(testNet.clock, g);
}

bool sentTo(const char* data, IPAddress address) {
  for (uint8_t i = 0; i < testNet.sentCount; i++) {
    if (strcmp(testNet.sent[i].data, data) == 0 && testNet.sent[i].address == address) return true;
  }
  return false;
}

/*
 * Checks that a packet was sent. On failure prints the packets that were.
 */
void expectSent(const char* data, IPAddress address, const char* what) {
  if (sentTo(data, address)) return;
  currentTestOk = false;
  Serial.print(currentTest);
  Serial.print(" check failed: ");
  Serial.print(what);
  Serial.print(" | expected packet: ");
  Serial.print(data);
  Serial.print(" | packets sent:");
  for (uint8_t i = 0; i < testNet.sentCount; i++) {
    Serial.print(" ");
    Serial.print(testNet.sent[i].data);
  }
  if (testNet.sentCount == 0) Serial.print(" none");
  Serial.println();
}

/*
 * Runs the versus module from begin() until it has paired with the test peer
 */
void connectVersus(tetris::VersusGame &v, tetris::Game &g, IPAddress peer) {
  reset();
  v.begin(testNet.clock, gameRandom);
  for (int i = 0; i < 300 && v.state() == tetris::VersusGame::CONNECTING; i++) {
    if (i == 90) testNet.receive("H02:00:00:00:00:02", peer);
    stepVersus(v, g, 20);
  }
  expectVersusState(v.state(), tetris::VersusGame::PLAYING);
}

/*
 * Versus module: message handling (H)
 */
bool testVersus() {
  const IPAddress peer(10, 0, 0, 2);
  const int8_t BOTTOM = tetris::H - 1;

  { // H01
    startTest("H01 a G3 packet adds three garbage rows");
    tetris::VersusGame v;
    tetris::Game g;
    connectVersus(v, g, peer);
    testNet.receive("G3", peer);
    stepVersus(v, g, 100);
    expectTrue(g.board()[BOTTOM] != 0, "bottom row is a garbage row");
    expectTrue(g.board()[BOTTOM - 2] != 0, "third row from the bottom is a garbage row");
    expectRow(g.board()[BOTTOM - 3], 0, "fourth row from the bottom");
    expectVersusState(v.state(), tetris::VersusGame::PLAYING);
    if (!finishTest()) return false;
  }
  { // H02
    startTest("H02 an L packet ends the match as a win");
    tetris::VersusGame v;
    tetris::Game g;
    connectVersus(v, g, peer);
    testNet.receive("L", peer);
    stepVersus(v, g, 100);
    expectVersusState(v.state(), tetris::VersusGame::FINISHED);
    expectTrue(v.opponentWon(), "this board is marked as the winner");
    if (!finishTest()) return false;
  }
  { // H03
    startTest("H03 garbage and loss packets, and losing is not a win");
    tetris::VersusGame v;
    tetris::Game g;
    connectVersus(v, g, peer);
    testNet.sentCount = 0;
    v.sendGarbage(2);
    v.sendLoss();
    expectEqual(testNet.sentCount, 2, "number of packets sent");
    expectSent("G2", peer, "garbage packet to the opponent");
    expectSent("L", peer, "loss packet to the opponent");
    stepVersus(v, g, 100);
    expectVersusState(v.state(), tetris::VersusGame::FINISHED);
    expectTrue(!v.opponentWon(), "this board is not marked as the winner");
    if (!finishTest()) return false;
  }
  { // H04
    startTest("H04 own broadcast is ignored, another board's is answered");
    tetris::VersusGame v;
    tetris::Game g;
    reset();
    v.begin(testNet.clock, gameRandom);
    for (int i = 0; i < 90; i++) stepVersus(v, g, 20);
    testNet.sentCount = 0;
    testNet.receive("H02:00:00:00:00:01", testNet.localAddress);  // this board's own broadcast
    for (int i = 0; i < 30; i++) stepVersus(v, g, 20);
    expectVersusState(v.state(), tetris::VersusGame::CONNECTING);
    expectTrue(!sentTo("A", testNet.localAddress), "no answer to its own broadcast");

    testNet.sentCount = 0;
    testNet.receive("H02:00:00:00:00:02", peer);
    for (int i = 0; i < 30 && v.state() == tetris::VersusGame::CONNECTING; i++) stepVersus(v, g, 20);
    expectVersusState(v.state(), tetris::VersusGame::PLAYING);
    expectSent("A", peer, "answer to the other board");
    if (!finishTest()) return false;
  }

  Serial.println("All versus tests passed!");
  return true;
}

#endif // TESTING

/*
 * Runs through all the state machine test cases defined above
 */
bool testAll() {
  #ifndef TESTING
  Serial.println("Testing not compiled. Need to #define TESTING!");
  return false;
  #else // TESTING defined!
  for (int i = 0; i < numTests; i++) {
    Serial.print("Running test ");
    Serial.print(i + 1);
    Serial.print(" of ");
    Serial.print(numTests);
    Serial.print(": ");
    Serial.println(testNames[i]);
    reset();
    if (!testTransition(testStatesIn[i], testStatesOut[i], testInputs[i], testOutputs[i], true)) {
      return false;
    }
    Serial.println();
  }
  Serial.println("All tests passed!");
  return true;
  #endif // #ifndef TESTING
}
