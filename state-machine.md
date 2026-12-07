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
| `selectedMode` | `MODE_SINGLE` | Mode used after menu confirmation. |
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
- **S2 SINGLE PLAY** — run the local game in single-player mode.
- **S3 SINGLE CLEAR** — show the local line-clear animation.
- **S4 VERSUS PLAY** — run the local game and network service.
- **S5 VERSUS CLEAR** — show the line-clear animation while networking remains active.
- **S6 SINGLE OVER** — show game-over output and wait for restart.
- **S7 VERSUS WIN** — opponent reported loss; hold until reset.
- **S8 VERSUS LOSS** — local game reached game-over; hold until reset.

```mermaid
stateDiagram-v2
    [*] --> S0_MENU

    state "S0 MENU" as S0_MENU
    state "S1 CONNECT" as S1_CONNECT
    state "S2 SINGLE PLAY" as S2_SINGLE_PLAY
    state "S3 SINGLE CLEAR" as S3_SINGLE_CLEAR
    state "S4 VERSUS PLAY" as S4_VERSUS_PLAY
    state "S5 VERSUS CLEAR" as S5_VERSUS_CLEAR
    state "S6 SINGLE OVER" as S6_SINGLE_OVER
    state "S7 VERSUS WIN" as S7_VERSUS_WIN
    state "S8 VERSUS LOSS" as S8_VERSUS_LOSS

    S0_MENU --> S0_MENU: actions LEFT/RIGHT / toggle modeChoice, drawMenu
    S0_MENU --> S2_SINGLE_PLAY: actions ROTATE and modeChoice=1P / selectedMode=1P, game.begin
    S0_MENU --> S1_CONNECT: actions ROTATE and modeChoice=2P / selectedMode=2P, versus.begin, show connection

    S1_CONNECT --> S1_CONNECT: Wi-Fi setup, join, retry, or peer discovery is pending / service one bounded network step
    S1_CONNECT --> S4_VERSUS_PLAY: opponent discovered / versus PLAYING, game.begin
    S1_CONNECT --> S0_MENU: reset / reinitialize controller

    S2_SINGLE_PLAY --> S2_SINGLE_PLAY: actions or gravity, gameState=PLAYING / game.update, render
    S2_SINGLE_PLAY --> S3_SINGLE_CLEAR: gameState=CLEARING / pulse D6, render flashing rows
    S2_SINGLE_PLAY --> S6_SINGLE_OVER: gameState=GAME_OVER / render game-over, print result
    S3_SINGLE_CLEAR --> S2_SINGLE_PLAY: clear timer expires and gameState=PLAYING / collapse and spawn handled by Game
    S3_SINGLE_CLEAR --> S6_SINGLE_OVER: next piece does not fit / render game-over
    S6_SINGLE_OVER --> S6_SINGLE_OVER: action before 1 s / ignore restart
    S6_SINGLE_OVER --> S2_SINGLE_PLAY: action after 1 s / game.begin
    S6_SINGLE_OVER --> S0_MENU: reset / reinitialize controller

    S4_VERSUS_PLAY --> S4_VERSUS_PLAY: actions, gravity, or receive G<n> / versus.update, game.update, render
    S4_VERSUS_PLAY --> S5_VERSUS_CLEAR: gameState=CLEARING / pulse D6, send garbage for new lines, render flashing rows
    S4_VERSUS_PLAY --> S8_VERSUS_LOSS: gameState=GAME_OVER / send L, hold loss screen
    S4_VERSUS_PLAY --> S7_VERSUS_WIN: versusState=FINISHED and opponentWon / hold win screen
    S5_VERSUS_CLEAR --> S4_VERSUS_PLAY: clear timer expires and gameState=PLAYING / collapse and spawn handled by Game
    S5_VERSUS_CLEAR --> S8_VERSUS_LOSS: garbage or next piece causes GAME_OVER / send L
    S5_VERSUS_CLEAR --> S7_VERSUS_WIN: receive L / hold win screen
    S7_VERSUS_WIN --> S0_MENU: reset / reinitialize controller
    S8_VERSUS_LOSS --> S0_MENU: reset / reinitialize controller
```

## Design notes

1. `S0_MENU` is the start state after reset. The initial display is the 1P
   choice because `menuChoiceVersus` is initialized to `false`.
2. `S1_CONNECT` does not call `game.update()` until an opponent is found.
   This matches the implementation: the board shows the connection screen
   while `VersusGame` handles Wi-Fi retry and UDP discovery.
3. In `S4_VERSUS_PLAY` and `S5_VERSUS_CLEAR`, each increase in
   `gameLines` above `reportedLines` produces `versus.sendGarbage(delta)`,
   then `reportedLines` is updated.
4. The lower-level `Game` state transitions are internal details of the
   `S2`–`S6` and `S4`–`S8` controller states: piece movement and gravity stay
   in `PLAYING`, line flashing stays in `CLEARING`, and a full board enters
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
