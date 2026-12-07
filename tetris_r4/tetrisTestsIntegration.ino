/*
 * Integration tests. Uncomment #define TESTING in tetris_r4.ino to run them
 * together with the unit tests.
 *
 * Here the main state machine drives the real game and versus modules. Only
 * the edges of the system are doubles: button levels, the LED matrix, the
 * sound, the motor pin and the network. The other board is played by the test.
 * Every test follows one sequence diagram and compares the order of the
 * recorded events with the arrows of that diagram.
 */

#ifdef TESTING

tetris::Game itGame;
tetris::VersusGame itVersus;
uint32_t itNow;

/*
 * Starts an integration test: resets everything and connects the state
 * machine to the real modules
 */
void startIntegration() {
  reset();
  itVersus = tetris::VersusGame();
  game.real = &itGame;
  versus.real = &itVersus;
  itGame.begin(0, gameRandom);
  itNow = 1000;
  testNet.clock = itNow;
}

/*
 * One pass of the main loop at the current test time
 */
void itStep() {
  testNet.clock = itNow;
  controlStep(itNow);
}

/*
 * Runs the main loop for the given time, one pass every 10 ms
 */
void itRun(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    itNow += 10;
    itStep();
  }
}

/*
 * Presses and releases a button, long enough to get through the debouncing
 */
void itPress(uint8_t pin) {
  mockHw.buttonDown[pin] = true;
  itRun(DEBOUNCE_MS + 10);
  mockHw.buttonDown[pin] = false;
  itRun(DEBOUNCE_MS + 10);
}

/*
 * Helper function for printing recorded events
 */
const char* e2str(uint8_t event) {
  switch(event) {
    case EV_GAME_BEGIN:
    return "game.begin";
    case EV_GAME_UPDATE:
    return "game.update";
    case EV_GAME_RENDER:
    return "game.render";
    case EV_VERSUS_BEGIN:
    return "versus.begin";
    case EV_VERSUS_UPDATE:
    return "versus.updateSM";
    case EV_SEND_GARBAGE:
    return "versus.sendGarbage";
    case EV_SEND_LOSS:
    return "versus.sendLoss";
    case EV_PACKET_SENT:
    return "packet sent";
    case EV_FRAME:
    return "frame drawn";
    case EV_SCREEN:
    return "screen shown";
    case EV_MUSIC_START:
    return "music started";
    case EV_RESULT_SOUND:
    return "result sound";
    case EV_MOTOR:
    return "motor";
    default:
    return "???";
  }
}

void printEntry(TestLog::Entry entry) {
  Serial.print("    ");
  Serial.print(e2str(entry.event));
  if (entry.detail >= 'A' && entry.detail <= 'Z') {
    Serial.print(" ");
    Serial.print((char) entry.detail);
  } else if (entry.event == EV_SEND_GARBAGE || entry.event == EV_MOTOR) {
    Serial.print(" ");
    Serial.print(entry.detail);
  }
  Serial.println();
}

/*
 * Returns true if the recorded events contain the expected ones in this order
 * (other events may lie in between), starting at log position from
 */
bool logHasInOrder(const TestLog::Entry *expected, uint8_t n, uint8_t from) {
  uint8_t next = 0;
  for (uint8_t i = from; i < testLog.count && next < n; i++) {
    if (testLog.entries[i].event == expected[next].event &&
        testLog.entries[i].detail == expected[next].detail) {
      next++;
    }
  }
  return next == n && !testLog.overflowed;
}

/*
 * Checks the order of the recorded events against a sequence diagram.
 * On failure prints the expected order and everything that was recorded.
 */
void expectOrder(const TestLog::Entry *expected, uint8_t n, uint8_t from, const char* what) {
  if (logHasInOrder(expected, n, from)) return;
  currentTestOk = false;
  Serial.print(currentTest);
  Serial.print(" check failed: order of events, ");
  Serial.println(what);
  Serial.println("  expected, in this order:");
  for (uint8_t i = 0; i < n; i++) printEntry(expected[i]);
  Serial.println("  recorded:");
  for (uint8_t i = from; i < testLog.count; i++) printEntry(testLog.entries[i]);
  if (testLog.overflowed) Serial.println("    (more events than the log can hold)");
}

uint8_t logCount(uint8_t event, uint8_t detail) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < testLog.count; i++) {
    if (testLog.entries[i].event == event && testLog.entries[i].detail == detail) n++;
  }
  return n;
}

/*
 * Fills the board up to the spawn area, leaving column 7 open so that no row
 * is complete. The piece in play then locks where it is and the next one
 * cannot spawn.
 */
void fillBoardToTop() {
  for (int8_t r = 2; r < tetris::H; r++) itGame.boardMutable()[r] = 0x7F;
}

/*
 * Sequence diagram 2: selects 2P with the buttons and pairs with the test peer.
 * peerSendsHello true:  the peer's H packet arrives, this board must answer A
 * peerSendsHello false: the peer's A packet arrives, this board must not answer
 */
void itPair(bool peerSendsHello, IPAddress peer) {
  startIntegration();
  itPress(PIN_LEFT);    // 1P -> 2P
  itPress(PIN_ROTATE);  // confirm
  expectControlState(S1_CONNECT);
  expectVersusState(itVersus.state(), tetris::VersusGame::CONNECTING);

  itRun(2500);          // join the hotspot, open the socket, first broadcast
  expectSent("H02:00:00:00:00:01", IPAddress(255, 255, 255, 255), "hello broadcast with this board's ID");

  itGame.boardMutable()[tetris::H - 1] = 0x01;  // must be gone once the versus module starts the game
  testNet.sentCount = 0;
  testNet.receive(peerSendsHello ? "H02:00:00:00:00:02" : "A", peer);
  itRun(500);
  expectControlState(S2_PLAY);
  expectVersusState(itVersus.state(), tetris::VersusGame::PLAYING);
  expectGameState(itGame.state(), tetris::PLAYING);
  expectRow(itGame.board()[tetris::H - 1], 0, "bottom row: the versus module starts a fresh game");

  if (peerSendsHello) {
    expectSent("A", peer, "answer to the peer's hello");
    const TestLog::Entry order[] = {
      {EV_SCREEN, 'M'}, {EV_VERSUS_BEGIN, 0}, {EV_SCREEN, 'C'}, {EV_PACKET_SENT, 'H'},
      {EV_PACKET_SENT, 'A'}, {EV_MUSIC_START, 0}, {EV_SCREEN, 'G'},
    };
    expectOrder(order, 7, 0, "pairing after the peer's hello");
  } else {
    expectTrue(!sentTo("A", peer), "no answer is sent to an acknowledgment");
    const TestLog::Entry order[] = {
      {EV_SCREEN, 'M'}, {EV_VERSUS_BEGIN, 0}, {EV_SCREEN, 'C'}, {EV_PACKET_SENT, 'H'},
      {EV_MUSIC_START, 0}, {EV_SCREEN, 'G'},
    };
    expectOrder(order, 6, 0, "pairing after the peer's acknowledgment");
  }
}

/*
 * Runs a versus module on its own until it has sent count packets
 */
void runUntilSent(tetris::VersusGame &v, tetris::Game &g, uint8_t count) {
  for (int i = 0; i < 300 && testNet.sentCount < count; i++) stepVersus(v, g, 20);
}

bool testIntegration() {
  const IPAddress peer(10, 0, 0, 2);
  const int8_t BOTTOM = tetris::H - 1;
  const uint8_t COL4 = 0x10;
  const uint8_t ALL_BUT_COL4 = 0xEF;

  { // IT1: sequence diagram 1
    startTest("IT1 sequence diagram 1: single-player game");
    startIntegration();
    itPress(PIN_ROTATE);  // confirm 1P
    expectControlState(S2_PLAY);
    expectGameState(itGame.state(), tetris::PLAYING);

    // one pass of the loop in which the piece falls: update, render, draw
    testLog.routine = true;
    uint8_t mark = testLog.count;
    itNow += 800;
    itStep();
    testLog.routine = false;
    const TestLog::Entry loopOrder[] = {{EV_GAME_UPDATE, 0}, {EV_GAME_RENDER, 0}, {EV_FRAME, 0}};
    expectOrder(loopOrder, 3, mark, "one pass of the main loop");
    expectEqual(versus.updateCalls, 0, "versus module updates in a single-player game");

    // the falling I piece completes the bottom row
    itGame.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    itPress(PIN_DROP);
    expectControlState(S3_CLEAR);
    expectEqual(itGame.lines(), 1, "lines cleared after the hard drop");
    bool sawFull = false, sawBlank = false;
    for (uint8_t i = 0; i < 50; i++) {
      itRun(10);
      if (controlState == S3_CLEAR) {
        if (mockHw.lastRows[BOTTOM] == tetris::FULL_ROW) sawFull = true;
        if (mockHw.lastRows[BOTTOM] == 0) sawBlank = true;
      }
    }
    expectTrue(sawFull && sawBlank, "the completed row flashes on and off while clearing");
    expectControlState(S2_PLAY);
    expectRow(itGame.board()[BOTTOM], COL4, "bottom row after the clear");
    expectEqual(logCount(EV_MOTOR, 0), 1, "times the motor was switched off");

    // game over, then the restart lockout
    fillBoardToTop();
    itPress(PIN_DROP);
    expectControlState(S4_SINGLE_OVER);
    expectGameState(itGame.state(), tetris::GAME_OVER);
    itPress(PIN_LEFT);
    expectTrue(controlState == S4_SINGLE_OVER, "a button press during the lockout does not restart");
    itRun(tetris::GAME_OVER_FLASH_MS);
    uint16_t frames = mockHw.framesDrawn;
    itRun(600);
    expectTrue(mockHw.framesDrawn != frames, "the score keeps scrolling on the game-over screen");
    itPress(PIN_ROTATE);
    expectControlState(S2_PLAY);
    expectGameState(itGame.state(), tetris::PLAYING);
    expectRow(itGame.board()[BOTTOM], 0, "bottom row after the restart");

    const TestLog::Entry order[] = {
      {EV_GAME_BEGIN, 0}, {EV_MUSIC_START, 0}, {EV_MOTOR, 1}, {EV_MOTOR, 0},
      {EV_RESULT_SOUND, 'L'}, {EV_MUSIC_START, 0},
    };
    expectOrder(order, 6, 0, "the whole game");
    if (!finishTest()) return false;
  }

  { // IT2: sequence diagram 2, both branches of the handshake
    startTest("IT2 sequence diagram 2: find an opponent");
    itPair(true, peer);
    itPair(false, peer);
    if (!finishTest()) return false;
  }

  { // IT3: sequence diagram 3
    startTest("IT3 sequence diagram 3: garbage rows and the end of a match");

    // seen from the board that clears a line and wins
    itPair(true, peer);
    testLog.clear();
    testNet.sentCount = 0;
    itGame.boardMutable()[BOTTOM] = ALL_BUT_COL4;
    itPress(PIN_DROP);
    expectEqual(itGame.lines(), 1, "lines cleared by this board");
    expectSent("G1", peer, "garbage packet for one cleared line");

    testNet.receive("L", peer);
    itRun(200);
    expectControlState(S5_VERSUS_WIN);
    uint8_t updates = game.updateCalls;
    itRun(500);
    expectTrue(game.updateCalls == updates, "the local game stops after winning");

    const TestLog::Entry winnerOrder[] = {
      {EV_SEND_GARBAGE, 1}, {EV_PACKET_SENT, 'G'}, {EV_MOTOR, 1},
      {EV_SCREEN, 'W'}, {EV_RESULT_SOUND, 'W'},
    };
    expectOrder(winnerOrder, 5, 0, "the board that clears a line and wins");

    // seen from the board that receives the garbage and loses
    itPair(false, peer);
    testLog.clear();
    testNet.sentCount = 0;
    testNet.receive("G3", peer);
    itRun(200);
    expectRow(itGame.board()[BOTTOM - 3], 0, "fourth row from the bottom after three garbage rows");
    for (int8_t r = BOTTOM - 2; r <= BOTTOM; r++) {
      uint8_t filled = 0;
      for (int8_t c = 0; c < tetris::W; c++) filled += (itGame.board()[r] >> c) & 1;
      expectEqual(filled, tetris::W - 1, "filled cells in a garbage row");
    }
    expectRow(mockHw.lastRows[BOTTOM], itGame.board()[BOTTOM], "bottom row shown on the display");

    fillBoardToTop();
    itPress(PIN_DROP);
    expectControlState(S6_VERSUS_LOSS);
    expectSent("L", peer, "loss packet");

    const TestLog::Entry loserOrder[] = {
      {EV_SEND_LOSS, 0}, {EV_PACKET_SENT, 'L'}, {EV_SCREEN, 'L'},
    };
    expectOrder(loserOrder, 3, 0, "the board that tops out");
    expectEqual(logCount(EV_RESULT_SOUND, 'L'), 1, "times the lose cue was played");
    if (!finishTest()) return false;
  }

  { // IT4: every packet one board really sends is understood by the other
    startTest("IT4 packets sent by one board are understood by the other");
    const IPAddress board1(10, 0, 0, 1);
    const IPAddress board2(10, 0, 0, 2);
    char hello[TestNetwork::PACKET_SIZE];
    char ack[TestNetwork::PACKET_SIZE];
    char garbage[TestNetwork::PACKET_SIZE];
    char loss[TestNetwork::PACKET_SIZE];

    // board 1 broadcasts its hello
    tetris::VersusGame sender;
    tetris::Game senderGame;
    reset();
    sender.begin(testNet.clock, gameRandom);
    runUntilSent(sender, senderGame, 1);
    expectEqual(testNet.sentCount, 1, "packets broadcast by board 1");
    strcpy(hello, testNet.sent[0].data);

    // board 2 receives it, answers, and later sends garbage and its loss
    tetris::VersusGame other;
    tetris::Game otherGame;
    reset();
    testNet.mac[5] = 0x02;
    testNet.localAddress = board2;
    other.begin(testNet.clock, gameRandom);
    for (int i = 0; i < 90; i++) stepVersus(other, otherGame, 20);
    testNet.sentCount = 0;
    testNet.receive(hello, board1);
    for (int i = 0; i < 30 && other.state() == tetris::VersusGame::CONNECTING; i++) stepVersus(other, otherGame, 20);
    expectVersusState(other.state(), tetris::VersusGame::PLAYING);
    expectTrue(testNet.sentCount >= 1, "board 2 answers board 1's hello");
    strcpy(ack, testNet.sentCount >= 1 ? testNet.sent[testNet.sentCount - 1].data : "");
    testNet.sentCount = 0;
    other.sendGarbage(3);
    other.sendLoss();
    expectEqual(testNet.sentCount, 2, "packets sent by board 2 for garbage and loss");
    strcpy(garbage, testNet.sent[0].data);
    strcpy(loss, testNet.sent[1].data);

    // board 1 receives the answer, the garbage and the loss
    tetris::VersusGame receiver;
    tetris::Game receiverGame;
    reset();
    receiver.begin(testNet.clock, gameRandom);
    for (int i = 0; i < 90; i++) stepVersus(receiver, receiverGame, 20);
    testNet.receive(ack, board2);
    for (int i = 0; i < 30 && receiver.state() == tetris::VersusGame::CONNECTING; i++) stepVersus(receiver, receiverGame, 20);
    expectVersusState(receiver.state(), tetris::VersusGame::PLAYING);
    testNet.receive(garbage, board2);
    stepVersus(receiver, receiverGame, 100);
    expectTrue(receiverGame.board()[BOTTOM - 2] != 0, "board 1 got three garbage rows from board 2's packet");
    expectRow(receiverGame.board()[BOTTOM - 3], 0, "fourth row from the bottom on board 1");
    testNet.receive(loss, board2);
    stepVersus(receiver, receiverGame, 100);
    expectVersusState(receiver.state(), tetris::VersusGame::FINISHED);
    expectTrue(receiver.opponentWon(), "board 1 wins when board 2's loss packet arrives");
    if (!finishTest()) return false;
  }

  Serial.println("All integration tests passed!");
  return true;
}

/*
 * IT5: the score is loaded one section at a time while the music plays.
 * This test uses the real timers and takes about 20 seconds.
 */
bool testMusicLoading() {
  startTest("IT5 the score is loaded section by section");
  Serial.println("IT5 runs in real time, about 20 seconds...");
  if (!musicBegin()) {
    expectTrue(false, "musicBegin() loads the first two sections");
    return finishTest();
  }

  // Load section 2 while section 1 is playing, then stop servicing the player.
  expectEqual(sections[activeSlot].index, 0, "section playing right after the start");
  unsigned int last = 0;
  bool inOrder = true, kept = true;
  uint32_t start = millis();
  while (millis() - start < 15000 && sections[activeSlot].index < 1) {
    kept = kept && musicIsPlaying();
  }
  unsigned int index = sections[activeSlot].index;
  if (index != last) {
    inOrder = inOrder && index == last + 1;
    last = index;
  }
  kept = kept && musicIsPlaying();
  if (index == 1) musicUpdate();

  while (millis() - start < 15000 && sections[activeSlot].index < 2) {
    index = sections[activeSlot].index;
    if (index != last) {
      inOrder = inOrder && index == last + 1;
      last = index;
    }
    kept = kept && musicIsPlaying();
  }
  expectTrue(inOrder, "sections are played in order, none skipped");
  expectTrue(kept, "the music never stops while the main loop keeps loading");
  expectEqual(sections[activeSlot].index, 2, "section playing after two section changes (about 13 s)");

  // stop loading: at the end of the section the player must wait, not play garbage
  start = millis();
  while (millis() - start < 8000 && !waitingForSection) {}
  expectTrue(waitingForSection, "the player waits when the next section was not loaded");
  expectEqual(sections[activeSlot].index, 2, "section while waiting");

  // load again: it must carry on with the next section
  musicUpdate();
  start = millis();
  while (millis() - start < 100 && sections[activeSlot].index != 3) {}
  expectEqual(sections[activeSlot].index, 3, "section after loading resumes");
  expectTrue(!waitingForSection, "the player is no longer waiting");

  musicStop();
  if (!finishTest()) return false;
  Serial.println("All music loading tests passed!");
  return true;
}

#endif // TESTING
