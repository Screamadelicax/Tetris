# Main control module state machine

This is the detailed FSM for the main control module in
[`tetris_r4.ino`](./tetris_r4/tetris_r4.ino). The module reads buttons and
Serial input, coordinates [`Game`](./tetris_r4/TetrisGame.h) and
[`VersusGame`](./tetris_r4/VersusGame.h), and updates the LED matrix.

The FSM deliberately has one state variable, `controlState`, instead of
combining the menu, connection, gameplay, and end-of-game behavior into
several independent state machines. `Game::State` and
`VersusGame::State` are treated as inputs from the two lower-level modules.
The sketch's global `updateSM(now, actions)` advances this controller state
and coordinates game, network, display, and result effects; the separate
`VersusGame::updateSM(now, game)` advances only its networking sub-state.

Single-player and versus games share the gameplay states `S2 PLAY` and
`S3 CLEAR`. The state variable `selectedMode` records which mode was chosen in
the menu and decides the mode-specific behavior inside those states: whether
the network is serviced, whether cleared lines are sent to the opponent, and
which end state follows a game over.

## Interface and state variables

### Inputs

| Input | Meaning |
|---|---|
| `reset` | Board reset/power-up event. Re-enters the mode menu. |
| `actions` | Debounced button/Serial bit mask: `A_LEFT`, `A_RIGHT`, `A_ROTATE`, `A_DOWN`, `A_DROP`. |
| `now` | Current millisecond timestamp from `millis()`. |
| `gameState` | State reported by `Game`: `PLAYING`, `CLEARING`, or `GAME_OVER`. |
| `gameLines` | Total lines cleared by the local `Game`. |
| `versusState` | State reported by `VersusGame`: `CONNECTING`, `PLAYING`, or `FINISHED`. |
| `opponentWon` | Indicates that a received `L` packet means this board won. |
| `wifiStatus` / UDP packets | Connection and opponent-discovery/network events consumed by `VersusGame`. |

### Outputs

| Output | Meaning |
|---|---|
| `drawMenu()` | Display the current 1P/2P menu choice. |
| `showVersusConnection()` | Display the waiting-for-opponent screen. |
| `game.begin(now, random)` | Initialize or restart the local game. |
| `game.update(now, actions)` | Apply the current input to the local game. |
| `game.render(now, rows)` / `drawRows(rows)` | Render gameplay, line-clear animation, or game-over score. |
| `versus.begin(now, random)` / `versus.updateSM(now, game)` | Initialize and update the Versus state machine. |
| `versus.sendGarbage(count)` | Send one garbage row per newly cleared line. |
| `versus.sendLoss()` | Notify the opponent that this board lost. |
| D6 motor pulse | Briefly set HIGH when the local game enters `CLEARING`. |
| Serial messages | Report mode, connection, line-clear, and win/loss events. |

### State variables and initialization

| Variable | Initialization | Purpose |
|---|---|---|
| `controlState` | `S0_MENU` during `setup()` | Current main FSM state; `S0_MENU` is the start state and `updateSM()` advances it. |
| `modeChoice` | `MODE_SINGLE` / `menuChoiceVersus = false` | Current menu selection. Left/right toggles it. |
| `selectedMode` | `MODE_SINGLE` | Mode chosen at menu confirmation (`1P` or `2P`). Guards the versus-only behavior in `S2 PLAY` and `S3 CLEAR` and selects the end state after a game over. |
| `reportedLines` | `0` | Last local line count reported to the opponent. |
| `game` | Constructed, then initialized by `game.begin()` | Local board, piece, score, and game state. |
| `versus` | Constructed, then initialized by `versus.begin()` only in 2P mode | Wi-Fi, UDP, opponent, and connection state machine. |

Resetting or powering on the board reruns `setup()`, which initializes the
game and enters `S0_MENU`. There is no in-game reset action; versus results
remain displayed until the board is reset.

## Main control FSM

States are numbered and named concisely:

- **S0 MENU** — choose 1P or 2P.
- **S1 CONNECT** — wait for a Versus opponent.
- **S2 PLAY** — run the local game; in 2P mode also service the network.
- **S3 CLEAR** — show the line-clear animation; in 2P mode networking remains active.
- **S4 SINGLE OVER** — show game-over output and wait for restart.
- **S5 VERSUS WIN** — opponent reported loss; hold until reset.
- **S6 VERSUS LOSS** — local game reached game-over; hold until reset.

```mermaid
stateDiagram-v2
    [*] --> S0_MENU

    state "S0 MENU" as S0_MENU
    state "S1 CONNECT" as S1_CONNECT
    state "S2 PLAY" as S2_PLAY
    state "S3 CLEAR" as S3_CLEAR
    state "S4 SINGLE OVER" as S4_SINGLE_OVER
    state "S5 VERSUS WIN" as S5_VERSUS_WIN
    state "S6 VERSUS LOSS" as S6_VERSUS_LOSS

    S0_MENU --> S0_MENU: actions LEFT/RIGHT / toggle modeChoice, drawMenu
    S0_MENU --> S2_PLAY: actions ROTATE and modeChoice=1P / selectedMode=1P, game.begin
    S0_MENU --> S1_CONNECT: actions ROTATE and modeChoice=2P / selectedMode=2P, versus.begin, show connection

    S1_CONNECT --> S1_CONNECT: Wi-Fi setup, join, retry, or peer discovery is pending / service one bounded network step
    S1_CONNECT --> S2_PLAY: opponent discovered / versus PLAYING, game.begin
    S1_CONNECT --> S5_VERSUS_WIN: versusState=FINISHED and opponentWon / hold win screen
    S1_CONNECT --> S6_VERSUS_LOSS: versusState=FINISHED and not opponentWon / hold loss screen
    S1_CONNECT --> S0_MENU: reset / reinitialize controller

    S2_PLAY --> S2_PLAY: actions or gravity, gameState=PLAYING / game.update, render, and if selectedMode=2P versus.updateSM
    S2_PLAY --> S3_CLEAR: gameState=CLEARING / pulse D6, render flashing rows, and if selectedMode=2P send garbage for new lines
    S2_PLAY --> S4_SINGLE_OVER: selectedMode=1P and gameState=GAME_OVER / render game-over, print result
    S2_PLAY --> S6_VERSUS_LOSS: selectedMode=2P and gameState=GAME_OVER / send L, hold loss screen
    S2_PLAY --> S5_VERSUS_WIN: selectedMode=2P and versusState=FINISHED and opponentWon / hold win screen
    S3_CLEAR --> S2_PLAY: clear timer expires and gameState=PLAYING / collapse and spawn handled by Game
    S3_CLEAR --> S4_SINGLE_OVER: selectedMode=1P and next piece does not fit / render game-over
    S3_CLEAR --> S6_VERSUS_LOSS: selectedMode=2P and garbage or next piece causes GAME_OVER / send L
    S3_CLEAR --> S5_VERSUS_WIN: selectedMode=2P and receive L / hold win screen
    S4_SINGLE_OVER --> S4_SINGLE_OVER: action before 1 s / ignore restart
    S4_SINGLE_OVER --> S2_PLAY: action after 1 s / game.begin
    S4_SINGLE_OVER --> S0_MENU: reset / reinitialize controller
    S5_VERSUS_WIN --> S0_MENU: reset / reinitialize controller
    S6_VERSUS_LOSS --> S0_MENU: reset / reinitialize controller
```

## Design notes

1. `S0_MENU` is the start state after reset. The initial display is the 1P
   choice because `menuChoiceVersus` is initialized to `false`.
2. `S1_CONNECT` does not call `game.update()` until an opponent is found.
   This matches the implementation: the board shows the connection screen
   while `VersusGame` handles Wi-Fi retry and UDP discovery.
3. In `S2_PLAY` and `S3_CLEAR` with `selectedMode = MODE_VERSUS`, each
   increase in `gameLines` above `reportedLines` produces
   `versus.sendGarbage(delta)`, then `reportedLines` is updated. With
   `selectedMode = MODE_SINGLE` no network output is produced.
4. `S1_CONNECT` can go straight to a result state. After the opponent is
   found, the controller stays in `S1_CONNECT` until the loading animation
   ends. If the opponent's `L` packet arrives during that window,
   `versusState` becomes `FINISHED` before `S2_PLAY` is entered, so the
   controller shows the result without starting the local game.
5. The lower-level `Game` state transitions are internal details of the
   `S2`–`S4` and `S6` controller states: piece movement and gravity stay in
   `PLAYING`, line flashing stays in `CLEARING`, and a full board enters
   `GAME_OVER`.

## Versus connection sub-state machine

The main controller remains in `S1 CONNECT` while this lower-level state
machine advances. Each `VersusGame::updateSM()` call performs one connection
step; the board can continue polling controls, updating music, drawing the
connection animation, and refreshing the watchdog between steps.

```mermaid
stateDiagram-v2
    [*] --> MODEM_INIT

    state "Initialize modem" as MODEM_INIT
    state "Start Wi-Fi join" as WIFI_START
    state "Poll Wi-Fi status" as WIFI_WAIT
    state "Read device ID" as DEVICE_ID_READ
    state "Start UDP" as UDP_START
    state "Discover opponent" as DISCOVER
    state "Retry backoff" as RETRY_WAIT
    state "Versus active" as ACTIVE
    state "Finished" as FINISHED

    MODEM_INIT --> WIFI_START: T1 modem responds / set 250 ms command timeout
    MODEM_INIT --> RETRY_WAIT: T11 modem init fails / log error, retry after 5 s
    WIFI_START --> WIFI_WAIT: T2 issue Wi-Fi join / set begin wait to 1 ms
    WIFI_WAIT --> DEVICE_ID_READ: T3 status is WL_CONNECTED
    WIFI_WAIT --> RETRY_WAIT: T11 15 s connection deadline expires
    DEVICE_ID_READ --> UDP_START: T4 valid MAC address read
    DEVICE_ID_READ --> RETRY_WAIT: T11 MAC address unavailable / log error
    UDP_START --> DISCOVER: T5 UDP socket opens
    UDP_START --> RETRY_WAIT: T11 UDP socket fails / log error
    DISCOVER --> DISCOVER: no peer packet or broadcast send error / keep servicing and log send errors
    DISCOVER --> RETRY_WAIT: T11 Wi-Fi disconnects / stop UDP and schedule retry
    DISCOVER --> ACTIVE: T7/T8 receive another board's H/A handshake; T12 enter play
    RETRY_WAIT --> MODEM_INIT: T6 5 s backoff expires
    ACTIVE --> FINISHED: T9 local game over / send L packet
    ACTIVE --> FINISHED: T10 receive opponent's L packet / declare win
```

Every runtime transition in this sub-state machine is annotated with its
transition ID at the corresponding assignment in
[`VersusGame.h`](./tetris_r4/VersusGame.h). `WiFi.begin()` is configured to
return after its initial status check; subsequent connection checks happen
from `WIFI_WAIT`. WiFiS3 modem command reads use a 250 ms timeout, and UDP
packet processing is limited to one packet per update.

The connection deadline (15 s) and retry backoff (5 s) are application
timers, not watchdog settings. The 4 s watchdog remains a main-loop health
check; it is refreshed only after `loopOnce()` returns.
