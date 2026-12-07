# Test Plan

## 1. Running the automated tests

The unit and integration tests run on the board itself. They need one
Arduino UNO R4 WiFi and a USB cable. No buttons, buzzers, motor, hotspot or
second board are required.

The tests are enabled with a macro. When `TESTING` is defined, the
hardware-facing code is replaced by test doubles (section 3) and the sketch
runs the tests instead of the game.

1. Open `tetris_r4/tetris_r4.ino` in the Arduino IDE with the board set to
   *Arduino UNO R4 WiFi*. No extra libraries are needed.
2. Near the top of that file, change
   `// #define TESTING // uncomment to test` to
   `#define TESTING // uncomment to test`.
3. Upload the sketch.
4. Open the Serial Monitor at 115200 baud. The board prints
   `Send any character to run the tests` every two seconds.
5. Type any character and press Enter.
6. Wait about 25 seconds. The last test plays music in real time and accounts
   for most of that time.
7. A full pass ends with the line `ALL TESTS PASSED`. Sending another character
   runs the tests again.
8. To restore the game, comment the line out again and re-upload.

### Reading the output

Every test prints one line ending in `PASSED` or `FAILED`. The run stops at the
first failing test and ends with `TESTS FAILED`.

A failing test reports the cause:

- A state machine test prints its inputs, then the starting, expected and actual
  values of the state and of every state variable, then the expected and actual
  calls to the other modules.
- Every other test prints one `check failed` line for each failed check, with
  the expected and the actual value.
- An integration test additionally prints the expected order of events next to
  the events that were recorded.

## 2. Test levels

| Level | Based on | Tests | Execution |
|---|---|---|---|
| Unit | Module designs; main state machine | 49 | Automated, on the board |
| Integration | Sequence diagrams | 5 | Automated, on the board |
| System | Requirements | 13 | Manual, on the complete hardware |
| Acceptance | User-facing behavior | 2 | Manual, with users |

Sections 4 and 5 are run by the procedure in section 1. Sections 6 and 7 are
performed by hand and their results recorded in the tables.

## 3. Test doubles

| Replaced | Used by | Behavior under `TESTING` |
|---|---|---|
| Game module and versus module | State machine tests (4.1) | Report the state chosen by the test and record every call made to them |
| Game module and versus module | Integration tests (5) | Forward every call to the real module and record it |
| Button pins | 4.3, 5 | Return the level set by the test |
| LED matrix output | 4.1, 4.4, 5 | Record the frame instead of displaying it |
| Music start and result sounds | 4.1, 5 | Record the call instead of playing |
| Motor pin | 5 | Record the write instead of driving the pin |
| Random number source | 4.2, 4.7, 5 | Return the value set by the test |
| Wi-Fi modem, Wi-Fi connection, UDP socket | 4.7, 5 | Connect immediately; deliver the packets queued by the test; record the packets sent |
| Clock inside the versus module | 4.7, 5 | Return the time set by the test |

Time is passed to the modules as a parameter, so timing is tested without
waiting. The only test that runs in real time is IT5.

## 4. Unit tests

### 4.1 Main state machine

Function under test: `updateSM(now, actions)`. Each test sets a start state and
its state variables, supplies one set of inputs, calls the function once, and
compares the resulting state, the state variables and the calls made to the
other modules with the expected values.

States: S0 MENU, S1 CONNECT, S2 PLAY, S3 CLEAR, S4 SINGLE OVER, S5 VERSUS WIN,
S6 VERSUS LOSS. "1P" and "2P" refer to the state variable `selectedMode`.

| ID | Corresponds to | Verifies |
|---|---|---|
| A01 | Non-transition 0-0 | In the menu with no input, nothing changes and nothing is drawn |
| A02 | Transition 0-0 | Left toggles the menu choice from 1P to 2P and redraws the menu |
| A03 | Transition 0-2 | Rotate with 1P selected sets `selectedMode` to 1P, starts the game and the music, and does not start the versus module |
| A04 | Transition 0-1 | Rotate with 2P selected sets `selectedMode` to 2P, starts the versus module, shows the connecting screen, resets `reportedLines` and sets the loading deadline |
| A05 | Non-transition 1-1 | While the versus module is connecting, the controller stays in S1, updates the versus module and does not update the game |
| A06 | Non-transition 1-1 | Once connected but before the loading time has elapsed, the controller stays in S1 and starts the music once |
| A07 | Transition 1-2 | Once connected and after the loading time, the controller enters S2, updates the game, updates the versus module exactly once, and draws the board |
| A08 | Non-transition 2-2 | In a 1P game the button actions are passed unchanged to the game module and the versus module is not called |
| A09 | Transition 2-3 | In a 1P game a line clear starts the motor pulse and sends no garbage |
| A10 | Transition 2-3 | In a 2P game a line clear starts the motor pulse and sends only the newly cleared lines as garbage |
| A11 | Transition 2-4 | In a 1P game, game over plays the lose cue and sends no loss message |
| A12 | Transition 2-6 | In a 2P game, game over sends the loss message once, plays the lose cue once and shows the L screen |
| A13 | Transition 2-5 | In a 2P game, when the opponent has lost, the controller shows the W screen, plays the win cue and stops updating the game |
| A14 | Non-transition 3-3 | During the clear animation the motor is not retriggered and no further garbage is sent |
| A15 | Transition 3-2 | When the clear animation ends the controller returns to S2 |
| A16 | Transition 3-4 | In a 1P game, game over after a clear enters S4 and plays the lose cue |
| A17 | Transition 3-6 | In a 2P game, game over during a clear sends the loss message and shows the L screen |
| A18 | Transition 3-5 | In a 2P game, the opponent losing during a clear shows the W screen and plays the win cue |
| A19 | Non-transition 4-4 | While the game stays over, the lose cue is not repeated and the music is not restarted |
| A20 | Transition 4-2 | When the game restarts, the controller returns to S2 and restarts the music |
| A21 | Non-transition 5-5 | The win screen is held: buttons have no effect, nothing is redrawn or replayed |
| A22 | Non-transition 6-6 | The loss screen is held: buttons have no effect, nothing is redrawn or replayed |
| A23 | Transition 1-5 | If the opponent loses before the local game has started, the controller shows the W screen and plays the win cue |
| A24 | Transition 1-6 | If the match finishes without an opponent loss before the local game has started, the controller shows the L screen and plays the lose cue |

### 4.2 Game module

Class under test: `tetris::Game`. The random number source is fixed, so the
sequence of pieces is known.

| ID | Corresponds to | Verifies |
|---|---|---|
| B01 | Game state PLAYING; REQ-04 | A valid move shifts the piece one column and the game stays PLAYING |
| B02 | Game state PLAYING; REQ-06 | A move into the wall leaves the piece in place |
| B03 | Game state PLAYING; REQ-07 | A piece that lands without completing a row is written to the board and the next piece appears at the spawn position |
| B04 | PLAYING to CLEARING; REQ-08 | A piece that completes a row puts the game into CLEARING and counts one line |
| B05 | PLAYING to GAME_OVER; REQ-09 | The game ends when the next piece does not fit at the spawn position |
| B06 | Game state CLEARING; REQ-08 | 449 ms into the animation the game is still CLEARING and the full row is still present |
| B07 | CLEARING to PLAYING; REQ-08 | At 450 ms the full row is removed, the rows above move down, and the game returns to PLAYING |
| B08 | CLEARING to GAME_OVER; REQ-09 | The game ends if, after the clear, the next piece does not fit |
| B09 | Game state GAME_OVER; REQ-10 | With no input, or with input 999 ms after the end, the game stays over |
| B10 | GAME_OVER to PLAYING; REQ-10 | Input at 1000 ms restarts the game with an empty board and a score of zero |
| B11 | Game state CLEARING; REQ-12 | Garbage received during the clear animation is deferred until the rows are removed, then applied without a false game over |
| C01 | Rotation; REQ-03, REQ-04 | For each of the seven pieces: two rotations give a half turn about the pivot and four return the piece to its start; the square piece does not rotate |
| C02 | Garbage rows; REQ-12 | For every hole position, a garbage row shifts the board up by one and has exactly one empty cell |
| C03 | Row removal; REQ-08 | Clearing two rows that are not adjacent keeps the rows between and above them and moves them to the correct positions |

### 4.3 Button module

Function under test: `pollButtons(now)`.

| ID | Corresponds to | Verifies |
|---|---|---|
| D01 | Debouncing; REQ-04 | A 10 ms glitch produces no action; a steady press produces exactly one action, at the 15 ms debounce time |
| D02 | Auto-repeat; REQ-04 | A held left button repeats after 170 ms and then every 60 ms; a held rotate button does not repeat |

### 4.4 Display module

| ID | Corresponds to | Verifies |
|---|---|---|
| E01 | Board-to-matrix mapping; REQ-02 | The top-left, top-right and bottom-left cells of the board each light exactly the matching LED |
| E02 | Fixed screens; REQ-01, REQ-13 | The 1P menu, 2P menu, W and L screens match their designed bitmaps |

### 4.5 Audio module

| ID | Corresponds to | Verifies |
|---|---|---|
| F01 | Score data; REQ-17 | All 16 sections of the score parse for all four voices, stay within the note capacity, and each last exactly 6400 ms |
| F02 | Percussion synthesis; REQ-17 | The kick drum sweeps from 330 Hz at 0 ms to 125 Hz at 41 ms and is silent from 42 ms; an unknown trigger is silent |

### 4.6 Motor module

| ID | Corresponds to | Verifies |
|---|---|---|
| G01 | Motor pulse; REQ-18 | A pulse is still active after 99 ms and has ended at 100 ms |

### 4.7 Versus module

Class under test: `tetris::VersusGame`, with the network doubles.

| ID | Corresponds to | Verifies |
|---|---|---|
| H01 | Receiving `G<n>`; REQ-12 | A `G3` packet adds three garbage rows to the local game and the match continues |
| H02 | Receiving `L`; REQ-13 | An `L` packet finishes the match and marks this board as the winner |
| H03 | Sending `G<n>` and `L`; REQ-12, REQ-13 | Sending two lines produces the packet `G2` and reporting a loss produces `L`, both addressed to the opponent; the board that reports a loss is not marked as the winner |
| H04 | Discovery; REQ-11 | The board ignores its own `H` broadcast, and answers another board's `H` with `A` and starts the match |

## 5. Integration tests

The main state machine, the game module and the versus module are the real
ones and run together. Doubles remain only at the edges of the system: button
levels, LED matrix, sound, motor pin and network. The second board is played by
the test. Each test records the events between modules in order and compares
that order with the arrows of the sequence diagram.

| ID | Corresponds to | Verifies |
|---|---|---|
| IT1 | Sequence diagram 1: single-player game | A button press confirms 1P and starts the game and the music. One pass of the main loop updates the game, renders it and draws the frame, in that order. A hard drop that completes a row starts the motor pulse, the row flashes, and the board collapses after the animation. Filling the board ends the game and plays the lose cue. A button press during the lockout is ignored; a later press restarts the game and the music |
| IT2 | Sequence diagram 2: finding an opponent | Selecting 2P with the buttons starts the versus module and shows the connecting screen; the board broadcasts `H` with its ID. In one run the peer's `H` arrives and the board answers `A`; in the other the peer's `A` arrives and the board sends no answer. In both, the versus module starts a fresh game, the music starts and the board is drawn, in the order of the diagram |
| IT3 | Sequence diagram 3: garbage rows and end of match | Board that clears a line: sends `G1`, then on receiving `L` shows the W screen, plays the win cue and stops its game. Board that receives garbage: gains three rows with one hole each and displays them; on topping out it sends `L`, shows the L screen and plays the lose cue once |
| IT4 | Message formats between two boards; REQ-11, REQ-12, REQ-13 | The `H`, `A`, `G` and `L` packets actually produced by one board are accepted by the other and have the intended effect |
| IT5 | Loading of the score during playback; REQ-17 | With the real timers, sections 0, 1 and 2 play in order without the music stopping. If the main loop stops loading, the player waits silently at the end of the section; when loading resumes it continues with section 3 |

## 6. System tests

Performed by hand on the complete hardware. ST08 to ST11 need two boards and a
phone hotspot.

| ID | Corresponds to | Procedure | Expected result | Result |
|---|---|---|---|---|
| ST01 | REQ-01, REQ-02 | Power on. Press left, then right | The menu shows 1P; each press switches between 1P and 2P | |
| ST02 | REQ-05 | Select 1P and press rotate | A piece appears and falls on its own; the music starts | |
| ST03 | REQ-04, REQ-06 | Press each of the five buttons. Hold left. Push a piece against a wall and against placed blocks | Left and right move the piece in the matching direction on the display; rotate, soft drop and hard drop each act correctly; holding left moves repeatedly; walls and blocks stop the piece | |
| ST04 | REQ-03, REQ-07 | Play until at least 14 pieces have appeared | Each piece locks when it lands and a new one appears; all seven shapes are seen | |
| ST05 | REQ-08, REQ-18 | Complete a row | The row flashes and disappears, the rows above move down, and the motor vibrates once | |
| ST06 | REQ-09, REQ-10 | Stack to the top. Press a button at once, then again after one second | The game-over animation plays, the score scrolls, the lose cue plays and the music stops; the first press is ignored; the second restarts the game | |
| ST07 | Serial control | Open the Serial Monitor at 115200 baud and send `a`, `d`, `w`, `s`, `x` | Each character has the same effect as the corresponding button | |
| ST08 | REQ-11 | Connect two boards to the same hotspot and select 2P on both | Both show the searching animation; after pairing both start a game | |
| ST09 | REQ-12 | On board A clear one row, then two rows at once. Repeat from board B | The other board gains the same number of rows at the bottom, each with one empty cell | |
| ST10 | REQ-13 | Let board B stack to the top | B shows L and plays the lose cue; A shows W and plays the win cue; buttons then have no effect on either board | |
| ST11 | REQ-11, REQ-15 | Turn the hotspot off, select 2P and wait 30 seconds. Turn the hotspot on | The searching animation keeps running and the board does not reset; once the hotspot is on, the boards connect and pair | |
| ST12 | REQ-17, REQ-02 | In a 1P game, listen to one full pass of the music (about 1 min 42 s) while watching the display | The music does not stop or break up; the display brightness stays steady | |
| ST13 | Reset transitions of the main state machine | Press the reset button during a game, while searching, and on a result screen | The board returns to the menu each time | |

## 7. Acceptance tests

Performed with people who did not take part in development. They are given
no instructions beyond the first sentence; the observer does not help.

| ID | Corresponds to | Procedure | Observations to record | Result |
|---|---|---|---|---|
| AT1 | Single-player use by a new user | Hand over one board and say only that it is a falling-block game | Whether the user gets from the menu into a game unaided; how many tries it takes to learn the five buttons; whether the user finds out that the game can be restarted | |
| AT2 | Versus use by two new users | Give two users one board each and ask them to play a match | Whether they understand that the boards are searching for each other; whether they understand the rows that appear when the opponent clears lines; whether they read W and L correctly | |

## 8. Coverage criteria

**Main state machine.** Every transition and every non-transition of the state
machine has at least one test.

| Transition | Tests | Transition | Tests | Transition | Tests |
|---|---|---|---|---|---|
| 0-0 | A01, A02 | 2-3 | A09, A10 | 3-5 | A18 |
| 0-1 | A04 | 2-4 | A11 | 3-6 | A17 |
| 0-2 | A03 | 2-5 | A13 | 4-2 | A20 |
| 1-1 | A05, A06 | 2-6 | A12 | 4-4 | A19 |
| 1-2 | A07 | 3-2 | A15 | 5-5 | A21 |
| 1-5 | A23 | 3-3 | A14 | 6-6 | A22 |
| 1-6 | A24 | 3-4 | A16 | 2-2 | A08 |

The transitions from every state back to S0 are caused by a hardware reset,
which restarts the sketch rather than passing through `updateSM`. They are
covered by ST13.

**Modules.** Every module of the architecture has its own unit tests:
main state machine (4.1), game (4.2), buttons (4.3), display (4.4),
audio (4.5), motor (4.6), versus (4.7).

**Module interaction.** Every sequence diagram has an integration test
(IT1 to IT3) that checks each message of the diagram and the order of the
messages. IT4 checks that the packet formats agree between sender and
receiver. IT5 checks the hand-over between the main loop and the timer
interrupt.

**Requirements on real hardware.** The system tests exercise the requirements
through the external interfaces only: buttons, serial port, display, sound,
motor and the second board. They cover what the automated tests cannot reach:
wiring, real Wi-Fi timing, and audio and display running at the same time.
