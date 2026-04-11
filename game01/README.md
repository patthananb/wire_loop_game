# game01 - Hardware Timer Interrupt

Wire loop game using ESP32-C6 hardware timer interrupts for motor control.

## Architecture

```
┌─────────────────────────────────────────┐
│               Main Loop                 │
│  ┌───────────┐ ┌──────────┐ ┌────────┐ │
│  │  Button   │ │  Game    │ │ Serial │ │
│  │  Check    │ │  Logic   │ │ Commands│ │
│  └───────────┘ └──────────┘ └────────┘ │
└─────────────────────────────────────────┘
        │              │
        ▼              ▼
┌─────────────────────────────────────────┐
│     Hardware Timer ISR (stepMotorISR)   │
│     Toggles step pin at 200-500 us     │
└─────────────────────────────────────────┘
```

- A **hardware timer** (Timer 0) fires an ISR at a configurable interval (200-500 us)
- The ISR toggles the step pin — motor runs independently of the main loop
- The main `loop()` handles game logic, input, and serial commands without blocking
- Speed changes update the timer alarm dynamically via `timerAlarm()`
- `timerPause()` / `timerResume()` control the motor during game start/stop

## Key Functions

| Function | Type | Description |
|---|---|---|
| `stepMotorISR()` | ISR (IRAM_ATTR) | Toggles step pin on timer interrupt |
| `runGameLogic()` | Non-blocking | Timer, speed changes, direction, touch detection |
| `checkStartButton()` | Non-blocking | Button press with debounce |
| `checkSerialCommands()` | Non-blocking | Serial command handler |
| `right()`, `left()`, etc. | Blocking | Debug/calibration utilities (timer paused) |

## How Speed Changes Work

1. Every 5 seconds, `runGameLogic()` picks a new random delay (200-500 us)
2. Calls `timerAlarm(motorTimer, newDelay, true, 0)` to update the timer
3. The ISR immediately begins firing at the new rate
4. No motor stutter — transition is seamless

## Building

Open `game01.ino` in Arduino IDE or PlatformIO. Select **ESP32-C6** as the target board and upload.
