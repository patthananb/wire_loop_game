# Wire Loop Game

A classic arcade-style wire loop game built with an ESP32-C6 microcontroller.

The player must guide a metal loop along a moving wire without making contact. A stepper motor moves the wire back and forth between two limit switches, changing speed randomly to increase difficulty. Touch the wire too many times and you lose!

## Versions

| Folder | Approach | Description |
|---|---|---|
| [`game01/`](game01/) | Hardware Timer Interrupt | Motor driven by ISR on Timer 0. Main loop handles all game logic. |
| [`game02/`](game02/) | FreeRTOS Multitasking | Separate tasks for motor, game logic, and input. Mutex-protected shared state. |

Both versions share the same hardware, game rules, and serial commands.

## Hardware

| Component | Pin | Description |
|---|---|---|
| Step | GPIO 20 | Stepper motor step pulse |
| Direction | GPIO 19 | Motor direction (HIGH = left, LOW = right) |
| Enable | GPIO 18 | Motor enable (active LOW) |
| Left Limit Switch | GPIO 14 | End position |
| Right Limit Switch | GPIO 15 | Home position |
| Start Button | GPIO 0 | Start/stop the game |
| Touch Sensor | GPIO 2 | Detects wire contact (active LOW) |
| Speaker/Buzzer | GPIO 6 | Audio feedback on touch |

## Game Rules

- **Win:** Survive for 30 seconds without losing
- **Lose:** Touch the wire 10 times
- The motor speed changes randomly every 5 seconds (200-500 us step delay)
- The wire bounces automatically between the two limit switches

## Serial Commands

Connect via Serial Monitor at 9600 baud.

| Command | When | Description |
|---|---|---|
| `start` | Game stopped | Start the game |
| `stop` | Game running | Stop the game |
| `touch` | Game running | Simulate a wire touch |
| `right` | Game stopped | Move motor to home (right limit) |
| `left` | Game stopped | Move motor to end (left limit) |
| `center` | Game stopped | Move motor to approximate center |
| `count` | Game stopped | Count total steps between limits |
| `lrcon` | Game stopped | Move back and forth continuously (send `s` to stop) |

## Building

Developed for the **ESP32-C6** using the Arduino framework. Open the `.ino` file from either `game01/` or `game02/` in Arduino IDE or PlatformIO and upload to your board.
