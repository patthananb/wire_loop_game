# game02 - FreeRTOS Multitasking

Wire loop game using FreeRTOS tasks for concurrent motor control and game logic on ESP32-C6.

## Architecture

```
┌──────────────────────────────────────────────────────┐
│                    FreeRTOS Scheduler                 │
│                                                      │
│  ┌──────────────┐  ┌─────────────┐  ┌─────────────┐ │
│  │  Motor Task  │  │  Game Task  │  │ Input Task  │ │
│  │  Priority: 4 │  │  Priority: 2│  │  Priority: 1│ │
│  │  (Highest)   │  │  (Medium)   │  │  (Low)      │ │
│  │              │  │             │  │             │ │
│  │ Step pulse   │  │ Timer       │  │ Button      │ │
│  │ generation   │  │ Speed       │  │ Serial      │ │
│  │ 200-500 us   │  │ Direction   │  │ commands    │ │
│  │              │  │ Touch       │  │             │ │
│  │              │  │ Win/Lose    │  │             │ │
│  └──────┬───────┘  └──────┬──────┘  └──────┬──────┘ │
│         │                 │                │        │
│         └────────────┬────┘────────────────┘        │
│                      ▼                              │
│              ┌──────────────┐                       │
│              │  GameState   │                       │
│              │  (Mutex)     │                       │
│              └──────────────┘                       │
└──────────────────────────────────────────────────────┘
```

## Tasks

| Task | Priority | Stack | Rate | Responsibility |
|---|---|---|---|---|
| `motorTask` | `configMAX_PRIORITIES - 1` | 2048 B | Continuous (200-500 us steps) | Step pulse generation |
| `gameTask` | 2 | 4096 B | ~200 Hz (5 ms) | Timer, speed, direction, touch, win/lose |
| `inputTask` | 1 | 4096 B | ~50 Hz (20 ms) | Physical button, serial commands |
| `loop()` | 0 (idle) | — | 1 Hz | Idle (all work in tasks) |

## FreeRTOS Features Used

| Feature | Usage |
|---|---|
| `xSemaphoreCreateMutex` | Protects shared `GameState` struct across all tasks |
| `xTaskNotifyGive` / `ulTaskNotifyTake` | Wakes motor task when game starts (zero-cost sleep when idle) |
| `taskYIELD()` | Lets lower-priority tasks run between motor steps on single-core ESP32-C6 |
| `vTaskDelay()` | Non-blocking periodic scheduling for game and input tasks |

## Shared State

All tasks access game state through a mutex-protected struct:

```c
typedef struct {
  volatile bool     gameRunning;
  volatile bool     motorEnabled;
  volatile bool     movingLeft;
  volatile unsigned int stepDelay;
  volatile uint16_t touchCount;
  volatile unsigned long startTime;
  volatile uint8_t  remainingTime;
} GameState;
```

Every read or write to `game.*` is wrapped in `xSemaphoreTake` / `xSemaphoreRelease`.

## Motor Task Lifecycle

```
         ┌──────────────────────────┐
         │  ulTaskNotifyTake()      │◄──── Sleeps here (0 CPU)
         │  (waiting for game start)│
         └────────────┬─────────────┘
                      │ xTaskNotifyGive() from startGame()
                      ▼
         ┌──────────────────────────┐
         │  Stepping loop           │
         │  HIGH → delay → LOW →   │
         │  delay → taskYIELD()    │
         └────────────┬─────────────┘
                      │ game.gameRunning == false
                      ▼
         ┌──────────────────────────┐
         │  Cleanup (pin LOW)       │
         │  Back to waiting...      │
         └──────────────────────────┘
```

## Building

Open `game02.ino` in Arduino IDE or PlatformIO. Select **ESP32-C6** as the target board and upload. FreeRTOS is included by default in the ESP32 Arduino core.
