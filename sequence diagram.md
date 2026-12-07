# Tetris Sequence Diagrams

The diagrams below show three likely use case scenarios based on the Arduino
sketch, `Game`, and `VersusGame` implementations.

## 1. Start and play a single-player game

The player confirms the default 1P menu choice and plays using the board
buttons or Serial Monitor controls. The game updates and renders continuously;
when a piece clears rows, the rows flash before the board collapses and the
next piece spawns.

```mermaid
sequenceDiagram
    actor Player
    participant Input as Buttons / Serial
    participant Controller as Main controller
    participant Game
    participant Display as LED matrix
    participant Feedback as Motor / Audio

    Player->>Input: Press Rotate to confirm 1P
    Input->>Controller: A_ROTATE
    Controller->>Game: begin(now, random)
    Controller->>Feedback: Start game music

    loop Until game over
        Player->>Input: Move, rotate, soft drop, or hard drop
        Input->>Controller: Debounced action mask
        Controller->>Game: update(now, actions)
        Controller->>Game: render(now, rows)
        Game-->>Controller: Board and active piece
        Controller->>Display: Draw changed rows

        alt Piece locks without clearing rows
            Game->>Game: Spawn next piece
        else Piece locks and completes full rows
            Game-->>Controller: State becomes CLEARING
            Controller->>Feedback: Pulse vibration motor
            Controller->>Display: Flash completed rows
            Note over Game: After 450 ms, collapse rows and spawn next piece
            Game->>Game: Collapse rows and spawn next piece
        end
    end

    Game-->>Controller: State becomes GAME_OVER
    Controller->>Display: Show game-over animation and score
    Controller->>Feedback: Play loss cue
    Note over Player,Game: After the 1-second restart lockout, any action restarts the game.
```

## 2. Find an opponent and start a versus game

After confirming 2P mode, each board joins the configured Wi-Fi network and
broadcasts its device ID over UDP while searching. When the boards exchange a
discovery (`H`) and acknowledgment (`A`), each starts its local game.

```mermaid
sequenceDiagram
    actor PlayerA as Player A
    actor PlayerB as Player B
    participant InputA as Board A buttons
    participant InputB as Board B buttons
    participant ControllerA as Board A controller
    participant ControllerB as Board B controller
    participant VersusA as Board A VersusGame
    participant VersusB as Board B VersusGame
    participant WiFi as Shared Wi-Fi / UDP
    participant GameA as Board A Game
    participant GameB as Board B Game
    participant DisplayA as Board A LED matrix
    participant DisplayB as Board B LED matrix

    PlayerA->>InputA: Select 2P and press Rotate
    InputA->>ControllerA: A_ROTATE
    ControllerA->>VersusA: begin(now, random)
    VersusA->>WiFi: Join hotspot and bind UDP port 4210
    ControllerA->>DisplayA: Show searching animation

    PlayerB->>InputB: Select 2P and press Rotate
    InputB->>ControllerB: A_ROTATE
    ControllerB->>VersusB: begin(now, random)
    VersusB->>WiFi: Join hotspot and bind UDP port 4210
    ControllerB->>DisplayB: Show searching animation

    loop While both boards are connecting
        VersusA->>WiFi: Broadcast H + device ID
        VersusB->>WiFi: Broadcast H + device ID
    end

    WiFi-->>VersusB: Deliver Board A's H packet
    VersusB->>VersusB: Record Board A's IP
    VersusB->>WiFi: Send A acknowledgment to Board A
    VersusB->>GameB: begin(now, random)
    VersusB-->>ControllerB: State becomes PLAYING
    ControllerB->>DisplayB: Show game board

    WiFi-->>VersusA: Deliver A acknowledgment from Board B
    VersusA->>VersusA: Record Board B's IP
    VersusA->>GameA: begin(now, random)
    VersusA-->>ControllerA: State becomes PLAYING
    ControllerA->>DisplayA: Show game board
```

## 3. Send garbage rows and finish a versus match

During a versus match, each board plays locally while servicing UDP packets.
When a player clears lines, their board sends one garbage row per newly
cleared line; the match ends when a board tops out and notifies its opponent.

```mermaid
sequenceDiagram
    actor PlayerA as Player A
    participant ControllerA as Board A controller
    participant GameA as Board A Game
    participant VersusA as Board A VersusGame
    participant Network as UDP link
    participant VersusB as Board B VersusGame
    participant GameB as Board B Game
    participant ControllerB as Board B controller
    participant DisplayA as Board A LED matrix
    participant DisplayB as Board B LED matrix

    PlayerA->>ControllerA: Move / rotate / drop piece
    ControllerA->>VersusA: update(now, game)
    ControllerA->>GameA: update(now, actions)
    GameA-->>ControllerA: Line total increases by N
    ControllerA->>VersusA: sendGarbage(N)
    VersusA->>Network: Send G packet with count N
    ControllerA->>GameA: render(now, rows)
    ControllerA->>DisplayA: Draw board and line-clear animation

    Network-->>VersusB: Receive G packet with count N
    VersusB->>GameB: addGarbage(N, now)
    Note over GameB: Each garbage row shifts the board up and has one empty cell.
    VersusB-->>ControllerB: Continue servicing game state

    alt Board B remains playable
        ControllerB->>GameB: update(now, actions)
        ControllerB->>GameB: render(now, rows)
        ControllerB->>DisplayB: Draw updated board
    else Board B tops out from garbage or normal play
        GameB-->>ControllerB: State becomes GAME_OVER
        ControllerB->>VersusB: sendLoss()
        VersusB->>Network: Send L
        ControllerB->>DisplayB: Show loss result
        Network-->>VersusA: Receive L
        VersusA->>VersusA: Set opponentWon and state FINISHED
        VersusA-->>ControllerA: Match finished and opponent lost
        ControllerA->>DisplayA: Show win result
    end
```

## Scenarios not diagrammed

The diagrams focus on the three most representative flows. Serial Monitor
controls duplicate the button actions, and single-player restart follows the
game-over flow in diagram 1. Wi-Fi retry while no opponent is available and
resetting a finished versus match are omitted as less common supporting flows.
