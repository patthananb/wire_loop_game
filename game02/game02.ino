#include <Arduino.h>
#include <Wire.h>

// Stepper motor drive
#define S 20  // (S)tep pin: Pulse HIGH-LOW to move one step
#define D 19  // (D)irection pin: (D=1 LEFT) (D=0 RIGHT)
#define E 18  // (E)nable pin: (active LOW) LOW to enable motor, HIGH to disable

// Limit switches
#define limSWL 14 // Left Limit Switch (End position)
#define limSWR 15 // Right Limit Switch (Home position)

// Game control pins
#define startButton 0 // Button to start/stop the game
#define touchPin 2    // Sensor for the wire loop (triggers on LOW)
#define speakerPin 6  // Pin for buzzer/speaker output

// --- SPEED CONTROL ---
const int MIN_STEP_DELAY = 200; // Fastest (microseconds)
const int MAX_STEP_DELAY = 500; // Slowest (microseconds)
const unsigned long SPEED_CHANGE_INTERVAL = 5000; // Change speed every 5s

// --- GAME SETTINGS ---
const unsigned long DEBOUNCE_TIME = 500;  // ms debounce for button/touch
const unsigned long SPEAKER_TIME = 200;   // ms speaker beep duration
const uint8_t TIME_LIMIT = 30;            // Game duration in seconds
const uint16_t MAX_TOUCHES = 10;          // Touches before losing

// =======================================================
//   SHARED STATE (protected by mutex)
// =======================================================
typedef struct {
  volatile bool gameRunning;
  volatile bool motorEnabled;
  volatile bool movingLeft;
  volatile unsigned int stepDelay;
  volatile uint16_t touchCount;
  volatile unsigned long startTime;
  volatile uint8_t remainingTime;
} GameState;

GameState game = {
  .gameRunning = false,
  .motorEnabled = false,
  .movingLeft = false,
  .stepDelay = MAX_STEP_DELAY,
  .touchCount = 0,
  .startTime = 0,
  .remainingTime = TIME_LIMIT
};

SemaphoreHandle_t gameMutex;

// --- FreeRTOS Task Handles ---
TaskHandle_t motorTaskHandle = NULL;
TaskHandle_t gameTaskHandle = NULL;
TaskHandle_t inputTaskHandle = NULL;

// =======================================================
//   MOTOR TASK - Highest priority, handles precise stepping
// =======================================================
void motorTask(void *pvParameters) {
  Serial.println("[Motor Task] Started, waiting for game...");

  for (;;) {
    // Wait here until notified to start stepping
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    Serial.println("[Motor Task] Stepping active");

    while (true) {
      // Read shared state
      bool running;
      unsigned int stepDelay;
      xSemaphoreTake(gameMutex, portMAX_DELAY);
      running = game.gameRunning;
      stepDelay = game.stepDelay;
      xSemaphoreRelease(gameMutex);

      if (!running) break;

      // Perform one full step (HIGH pulse then LOW)
      digitalWrite(S, HIGH);
      delayMicroseconds(stepDelay);
      digitalWrite(S, LOW);
      delayMicroseconds(stepDelay);

      // Yield briefly so other tasks can run on this single-core MCU
      taskYIELD();
    }

    // Motor stopped - ensure clean state
    digitalWrite(S, LOW);
    Serial.println("[Motor Task] Stepping stopped, waiting...");
  }
}

// =======================================================
//   GAME TASK - Manages timer, speed, direction, win/lose
// =======================================================
void gameTask(void *pvParameters) {
  unsigned long lastSpeedChangeTime = 0;
  unsigned long lastSpeakerTime = 0;
  bool speakerOn = false;

  Serial.println("[Game Task] Started");

  for (;;) {
    bool running;
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    running = game.gameRunning;
    xSemaphoreRelease(gameMutex);

    if (!running) {
      // Turn off speaker if still on
      if (speakerOn) {
        digitalWrite(speakerPin, LOW);
        speakerOn = false;
      }
      vTaskDelay(pdMS_TO_TICKS(50)); // Idle polling rate
      continue;
    }

    unsigned long now = millis();

    // --- Timer & Win Condition ---
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    unsigned long elapsed = now - game.startTime;
    xSemaphoreRelease(gameMutex);

    if (elapsed >= ((unsigned long)TIME_LIMIT * 1000)) {
      Serial.println("You survived! Game Over (WIN).");
      xSemaphoreTake(gameMutex, portMAX_DELAY);
      game.gameRunning = false;
      game.motorEnabled = false;
      xSemaphoreRelease(gameMutex);
      digitalWrite(E, HIGH);
      continue;
    }

    // Print remaining time once per second
    uint8_t newRemaining = TIME_LIMIT - (elapsed / 1000);
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    if (newRemaining != game.remainingTime) {
      game.remainingTime = newRemaining;
      xSemaphoreRelease(gameMutex);
      Serial.print("Time left: ");
      Serial.println(newRemaining);
    } else {
      xSemaphoreRelease(gameMutex);
    }

    // --- Dynamic Speed Change ---
    if (now - lastSpeedChangeTime >= SPEED_CHANGE_INTERVAL) {
      unsigned int newSpeed = random(MIN_STEP_DELAY, MAX_STEP_DELAY + 1);
      xSemaphoreTake(gameMutex, portMAX_DELAY);
      game.stepDelay = newSpeed;
      xSemaphoreRelease(gameMutex);
      lastSpeedChangeTime = now;
      Serial.print("New speed (stepDelay): ");
      Serial.print(newSpeed);
      Serial.println(" us");
    }

    // --- Touch Detection ---
    if (digitalRead(touchPin) == LOW) {
      // Debounce
      static unsigned long lastTouchTime = 0;
      if (now - lastTouchTime > DEBOUNCE_TIME) {
        lastTouchTime = now;

        xSemaphoreTake(gameMutex, portMAX_DELAY);
        game.touchCount++;
        uint16_t count = game.touchCount;
        xSemaphoreRelease(gameMutex);

        Serial.print("Touch! Count: ");
        Serial.println(count);

        // Beep
        digitalWrite(speakerPin, HIGH);
        speakerOn = true;
        lastSpeakerTime = now;

        // Lose condition
        if (count >= MAX_TOUCHES) {
          Serial.println("Game Over! You hit 10 times (LOSE).");
          xSemaphoreTake(gameMutex, portMAX_DELAY);
          game.gameRunning = false;
          game.motorEnabled = false;
          xSemaphoreRelease(gameMutex);
          digitalWrite(E, HIGH);
          continue;
        }
      }
    }

    // --- Speaker Off ---
    if (speakerOn && (now - lastSpeakerTime > SPEAKER_TIME)) {
      digitalWrite(speakerPin, LOW);
      speakerOn = false;
    }

    // --- Limit Switch / Direction Reversal ---
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    bool movLeft = game.movingLeft;
    xSemaphoreRelease(gameMutex);

    if (movLeft) {
      if (digitalRead(limSWL) == LOW) {
        Serial.println("...hit left, reversing");
        digitalWrite(D, LOW); // RIGHT
        xSemaphoreTake(gameMutex, portMAX_DELAY);
        game.movingLeft = false;
        xSemaphoreRelease(gameMutex);
      }
    } else {
      if (digitalRead(limSWR) == LOW) {
        Serial.println("...hit right, reversing");
        digitalWrite(D, HIGH); // LEFT
        xSemaphoreTake(gameMutex, portMAX_DELAY);
        game.movingLeft = true;
        xSemaphoreRelease(gameMutex);
      }
    }

    vTaskDelay(pdMS_TO_TICKS(5)); // Game logic runs at ~200Hz
  }
}

// =======================================================
//   INPUT TASK - Button presses and serial commands
// =======================================================
void inputTask(void *pvParameters) {
  bool lastButtonState = HIGH;
  unsigned long lastButtonPressTime = 0;

  Serial.println("[Input Task] Started");

  for (;;) {
    unsigned long now = millis();

    // --- Physical Button ---
    bool buttonState = digitalRead(startButton);
    if (buttonState == LOW && lastButtonState == HIGH) {
      if (now - lastButtonPressTime > DEBOUNCE_TIME) {
        lastButtonPressTime = now;

        xSemaphoreTake(gameMutex, portMAX_DELAY);
        bool wasRunning = game.gameRunning;
        game.gameRunning = !wasRunning;
        bool isRunning = game.gameRunning;
        xSemaphoreRelease(gameMutex);

        if (isRunning) {
          startGame("button");
        } else {
          stopGame(now);
        }
      }
    }
    lastButtonState = buttonState;

    // --- Serial Commands ---
    if (Serial.available() > 0) {
      String command = Serial.readStringUntil('\n');
      command.trim();
      handleSerialCommand(command, now);
    }

    vTaskDelay(pdMS_TO_TICKS(20)); // Input polling at 50Hz
  }
}

// =======================================================
//   GAME START / STOP HELPERS
// =======================================================
void startGame(const char* source) {
  unsigned long now = millis();

  Serial.printf("Game ON (via %s)\n", source);
  Serial.printf("Survive %d seconds! Don't get %d hits.\n", TIME_LIMIT, MAX_TOUCHES);

  unsigned int initialSpeed = random(MIN_STEP_DELAY, MAX_STEP_DELAY + 1);
  Serial.print("Initial speed (stepDelay): ");
  Serial.print(initialSpeed);
  Serial.println(" us");

  xSemaphoreTake(gameMutex, portMAX_DELAY);
  game.touchCount = 0;
  game.startTime = now;
  game.remainingTime = TIME_LIMIT;
  game.stepDelay = initialSpeed;
  game.movingLeft = true;
  game.motorEnabled = true;
  game.gameRunning = true;
  xSemaphoreRelease(gameMutex);

  // Configure motor hardware
  digitalWrite(D, HIGH); // Direction LEFT
  digitalWrite(E, LOW);  // Enable motor

  // Wake up the motor task
  xTaskNotifyGive(motorTaskHandle);
}

void stopGame(unsigned long now) {
  unsigned long startT;
  xSemaphoreTake(gameMutex, portMAX_DELAY);
  startT = game.startTime;
  game.gameRunning = false;
  game.motorEnabled = false;
  xSemaphoreRelease(gameMutex);

  digitalWrite(E, HIGH); // Disable motor
  digitalWrite(S, LOW);

  float survived = (now - startT) / 1000.0;
  Serial.print("Game stopped. You survived for: ");
  Serial.print(survived, 2);
  Serial.println(" seconds.");
}

// =======================================================
//   SERIAL COMMAND HANDLER
// =======================================================
void handleSerialCommand(String &command, unsigned long now) {
  if (command.equalsIgnoreCase("stop")) {
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    bool wasRunning = game.gameRunning;
    xSemaphoreRelease(gameMutex);
    if (wasRunning) {
      Serial.println("Stopping game via Serial...");
      stopGame(now);
    } else {
      Serial.println("Game is not running.");
    }
    return;
  }

  if (command.equalsIgnoreCase("touch")) {
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    bool running = game.gameRunning;
    xSemaphoreRelease(gameMutex);
    if (running) {
      Serial.println("Simulating touch via Serial...");
      // Directly increment touch count
      xSemaphoreTake(gameMutex, portMAX_DELAY);
      game.touchCount++;
      uint16_t count = game.touchCount;
      xSemaphoreRelease(gameMutex);
      Serial.print("Touch! Count: ");
      Serial.println(count);
      if (count >= MAX_TOUCHES) {
        Serial.println("Game Over! You hit 10 times (LOSE).");
        stopGame(now);
      }
    } else {
      Serial.println("Game is not running.");
    }
    return;
  }

  // Block debug commands during game
  xSemaphoreTake(gameMutex, portMAX_DELAY);
  bool running = game.gameRunning;
  xSemaphoreRelease(gameMutex);

  if (running) {
    Serial.println("Game is running. Send 'stop' or press button to halt.");
    return;
  }

  // --- Debug commands (game not running) ---
  if (command.equalsIgnoreCase("start")) {
    xSemaphoreTake(gameMutex, portMAX_DELAY);
    game.gameRunning = true;
    xSemaphoreRelease(gameMutex);
    startGame("serial");
  }
  else if (command.equalsIgnoreCase("right"))  { right(); }
  else if (command.equalsIgnoreCase("left"))   { left(); }
  else if (command.equalsIgnoreCase("count"))  { countSteps(); }
  else if (command.equalsIgnoreCase("center")) { center(); }
  else if (command.equalsIgnoreCase("lrcon"))  { lr_continuous(); }
}


// =======================================================
//   SETUP & LOOP
// =======================================================
void setup() {
  Serial.begin(9600);
  delay(1000);
  randomSeed(analogRead(A0));
  Serial.println("Board Start (ESP32C6 + FreeRTOS). Homing motor...");

  // Setup motor pins
  pinMode(S, OUTPUT);
  pinMode(D, OUTPUT);
  pinMode(E, OUTPUT);
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);

  // Setup limit switches
  pinMode(limSWL, INPUT_PULLUP);
  pinMode(limSWR, INPUT_PULLUP);

  // Setup game control pins
  pinMode(touchPin, INPUT_PULLUP);
  pinMode(startButton, INPUT_PULLUP);
  pinMode(speakerPin, OUTPUT);
  digitalWrite(speakerPin, LOW);

  // Create mutex
  gameMutex = xSemaphoreCreateMutex();

  // Home the motor before starting tasks
  right();
  Serial.println("Motor homed.");

  // Create FreeRTOS tasks
  // Motor task: highest priority for precise timing
  xTaskCreate(motorTask, "MotorTask", 2048, NULL, configMAX_PRIORITIES - 1, &motorTaskHandle);

  // Game task: medium priority for game logic
  xTaskCreate(gameTask, "GameTask", 4096, NULL, 2, &gameTaskHandle);

  // Input task: lower priority for button/serial
  xTaskCreate(inputTask, "InputTask", 4096, NULL, 1, &inputTaskHandle);

  Serial.println("FreeRTOS tasks created. Ready for game or serial commands.");
}

void loop() {
  // Main loop is idle - all work is done in FreeRTOS tasks
  vTaskDelay(pdMS_TO_TICKS(1000));
}


// =======================================================
//   BLOCKING UTILITY FUNCTIONS (Debugging/Setup Only)
//   Called from input task before game tasks are active
// =======================================================

void stepManual(unsigned long delayUs) {
  digitalWrite(S, HIGH);
  delayMicroseconds(delayUs);
  digitalWrite(S, LOW);
  delayMicroseconds(delayUs);
}

void right() {
  Serial.println("going RIGHT (Home)...");
  digitalWrite(E, LOW);
  digitalWrite(D, LOW);

  while (digitalRead(limSWR) == HIGH) {
    stepManual(2000);
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
  Serial.println("...arrived RIGHT!");
}

void left() {
  Serial.println("going LEFT (End)...");
  digitalWrite(E, LOW);
  digitalWrite(D, HIGH);

  while (digitalRead(limSWL) == HIGH) {
    stepManual(2000);
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
  Serial.println("...arrived LEFT!");
}

void lr_continuous() {
  Serial.println("Moving back and forth (continuous)...");
  Serial.println("WARNING: Loops forever. Send 's' to stop.");

  left();
  digitalWrite(E, LOW);
  bool goingLeft = false;

  while (true) {
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }

    if (goingLeft) {
      digitalWrite(D, HIGH);
      while (digitalRead(limSWL) == HIGH) {
        stepManual(500);
        if (Serial.available() > 0 && Serial.read() == 's') break;
      }
      goingLeft = false;
      Serial.println("...hit left");
    } else {
      digitalWrite(D, LOW);
      while (digitalRead(limSWR) == HIGH) {
        stepManual(500);
        if (Serial.available() > 0 && Serial.read() == 's') break;
      }
      goingLeft = true;
      Serial.println("...hit right");
    }
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
}

void center() {
  right();
  Serial.println("centering...");
  digitalWrite(E, LOW);
  digitalWrite(D, HIGH);

  for (int i = 0; i < 10000; i++) {
    stepManual(2000);
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
  Serial.println("...centered!");
}

void countSteps() {
  right();
  Serial.println("counting steps to left limit...");
  digitalWrite(E, LOW);
  digitalWrite(D, HIGH);
  int counter = 0;

  while (digitalRead(limSWL) == HIGH) {
    stepManual(2000);
    counter++;
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
  Serial.println("...finished counting.");
  Serial.print("Total steps: ");
  Serial.println(counter);
  Serial.print("Center is approx: ");
  Serial.println(counter / 2);
}
