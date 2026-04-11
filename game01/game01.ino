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

// --- Game State & Timing Variables ---
uint16_t touchCount = 0; // Counter for game-over logic
volatile bool gameRunning = false; // Flag to track if the game is active
bool motorEnabled = false; // Tracks if the motor is currently enabled (E pin LOW)

unsigned long currentTime = 0;    // Holds the current time (from millis())
unsigned long lastTouchTime = 0;  // For debouncing the touch pin
unsigned long lastButtonPressTime = 0; // For debouncing the start button
bool lastButtonState = HIGH;     // For detecting a button *press* (not hold)

// --- SPEED CONTROL VARIABLES ---
// Motor speed will randomly change between 200us (Fastest) and 500us (Slowest)
const int MIN_STEP_DELAY = 200; // Minimum delay (faster speed) in microseconds
const int MAX_STEP_DELAY = 500; // Maximum delay (slower speed) in microseconds
volatile unsigned int currentStepDelay = MAX_STEP_DELAY; // Variable to hold the actual randomized speed
const unsigned long SPEED_CHANGE_INTERVAL = 5000; // Change speed every 5 seconds (5000ms)
unsigned long lastSpeedChangeTime = 0; // Tracks when the speed was last changed
// ---------------------------------

const unsigned long debounceTime = 500; // ms to wait between button/touch reads
const unsigned long speakerTime = 200; // ms for speaker to beep
uint8_t timeLimit = 30;    // Game duration set to 30 seconds
unsigned long startTime = 0;      // When the game started (millis())
uint8_t remainingTime = timeLimit; // For display purposes
bool speakerOn = false;    // Tracks if the speaker is currently beeping

// --- Game Motor Control ---
bool movingLeft = false; // Tracks the motor's current direction in-game

// --- HARDWARE TIMER VARIABLES ---
hw_timer_t *motorTimer = NULL;  // Hardware timer pointer
volatile bool stepPinState = LOW; // Tracks current step pin state
volatile bool stepInProgress = false; // Flag to track if we're in a step pulse


/**
 * @brief ISR for motor step control using hardware timer
 * Toggles the step pin at precise intervals
 */
void IRAM_ATTR stepMotorISR() {
  if (!gameRunning) return; // Don't step if game is not running

  // Toggle step pin
  stepPinState = !stepPinState;
  digitalWrite(S, stepPinState);
}


void setup() {
  Serial.begin(9600);
  delay(1000); // Wait for Serial Monitor to connect
  // Initialize the random number generator using an unconnected analog pin
  randomSeed(analogRead(A0));
  Serial.println("Board Start (ESP32C6). Homing motor...");

  // Setup motor pins
  pinMode(S, OUTPUT);  // Step
  pinMode(D, OUTPUT);  // Direction
  pinMode(E, OUTPUT);  // Enable
  digitalWrite(E, HIGH); // Start with motor disabled
  digitalWrite(S, LOW);  // Start with step pin LOW

  // Setup limit switches (INPUT_PULLUP means they read LOW when pressed)
  pinMode(limSWL, INPUT_PULLUP);
  pinMode(limSWR, INPUT_PULLUP);

  // Setup game control pins
  pinMode(touchPin, INPUT_PULLUP);    // (INPUT_PULLUP means it reads LOW when touched)
  pinMode(startButton, INPUT_PULLUP); // (INPUT_PULLUP means it reads LOW when pressed)
  pinMode(speakerPin, OUTPUT);
  digitalWrite(speakerPin, LOW); // Speaker off

  // Initialize hardware timer (Timer 0, 80MHz divider = 1µs resolution)
  motorTimer = timerBegin(0);  // Timer 0
  timerAttachInterrupt(motorTimer, &stepMotorISR);

  // Set initial alarm value (in microseconds)
  // We use currentStepDelay * 2 because ISR toggles pin twice per full step
  timerAlarm(motorTimer, currentStepDelay, true, 0);

  Serial.println("Hardware timer initialized. Timer resolution: 1µs");

  // Home the motor on startup for a known position.
  right();
  Serial.println("Motor homed. Ready for game or serial commands.");
}

void loop() {
  // Get the current time once per loop to ensure all functions use the same timestamp
  currentTime = millis();

  // 1. Check for serial commands (debug & utility functions)
  checkSerialCommands();

  // 2. Check if the physical start button has been pressed
  checkStartButton();

  // 3. If the game is running, execute the core game logic
  if (gameRunning) {
    runGameLogic();
  } else {
    // If the game is NOT running, make sure the motor is disabled.
    if (motorEnabled) {
      digitalWrite(E, HIGH); // Disable motor
      motorEnabled = false;
    }
  }

  // 4. Handle time-based events, like turning off the speaker.
  if (speakerOn && (currentTime - lastTouchTime > speakerTime)) {
    digitalWrite(speakerPin, LOW); // Turn speaker off after `speakerTime`
    speakerOn = false;
  }
}

// --- CORE GAME LOGIC (NON-BLOCKING) ---
void runGameLogic() {

  // --- Timer & Win Condition ---
  unsigned long elapsedTime = currentTime - startTime;

  // Check if time limit has been reached (WIN CONDITION)
  if (elapsedTime >= (timeLimit * 1000)) {
     Serial.println("You survived! Game Over (WIN).");
     gameRunning = false;
     return;
  }

  // Print remaining time to Serial Monitor once per second
  uint8_t newRemainingTime = timeLimit - (elapsedTime / 1000);
  if (newRemainingTime != remainingTime) {
    remainingTime = newRemainingTime;
    Serial.print("Time left: ");
    Serial.println(remainingTime);
  }

  // --- Dynamic Speed Change Logic ---
  if (currentTime - lastSpeedChangeTime >= SPEED_CHANGE_INTERVAL) {
      // Generate a new random number in the range [MIN_STEP_DELAY, MAX_STEP_DELAY]
      currentStepDelay = random(MIN_STEP_DELAY, MAX_STEP_DELAY + 1);
      lastSpeedChangeTime = currentTime;

      // Update timer alarm with new speed
      // Divide by 2 because ISR toggles pin twice per complete step
      timerAlarm(motorTimer, currentStepDelay, true, 0);

      Serial.print("New speed (stepDelay): ");
      Serial.print(currentStepDelay);
      Serial.println(" us. (Smaller delay = Faster)");
  }

  // --- Input & Lose Condition ---
  if (digitalRead(touchPin) == LOW) {
    triggerTouch();
  }

  // --- Motor Direction Logic ---
  // Check if the motor has hit a limit switch and needs to reverse
  if (movingLeft) {
    if (digitalRead(limSWL) == LOW) { // Hit LEFT limit
      Serial.println("...hit left, reversing");
      movingLeft = false;   // Now we are moving right
      digitalWrite(D, LOW); // Set direction to RIGHT
    }
  } else { // moving right
    if (digitalRead(limSWR) == LOW) { // Hit RIGHT limit
      Serial.println("...hit right, reversing");
      movingLeft = true;    // Now we are moving left
      digitalWrite(D, HIGH); // Set direction to LEFT
    }
  }

  // Motor movement is now handled by the hardware timer ISR - no blocking needed
}

/**
 * @brief Handles the logic for a single touch event.
 * @note This handles debouncing, score, speaker, and game-over check.
 */
void triggerTouch() {
  // Debounce check
  if (currentTime - lastTouchTime > debounceTime) {
    lastTouchTime = currentTime; // Log the time of this new touch
    touchCount++;
    // Serial print the touch
    Serial.print("Touch! Count: ");
    Serial.println(touchCount);

    // Beep the speaker
    digitalWrite(speakerPin, HIGH);
    speakerOn = true; // The main loop will turn this off

    // Check for 10 touches (LOSE CONDITION)
    if (touchCount >= 10) {
      Serial.println("Game Over! You hit 10 times (LOSE).");
      gameRunning = false;
    }
  }
}


// --- BUTTON CHECK (NON-BLOCKING) ---
void checkStartButton() {
  bool buttonState = digitalRead(startButton);

  // Detect a button *press* (HIGH to LOW transition)
  if (buttonState == LOW && lastButtonState == HIGH) {
    // Debounce:
    if (currentTime - lastButtonPressTime > debounceTime) {
      lastButtonPressTime = currentTime; // Log the time of this press

      gameRunning = !gameRunning; // Toggle the game state

      if (gameRunning) {
        // --- STARTING THE GAME ---
        Serial.println("Game ON (via button)");
        Serial.print("Survive ");
        Serial.print(timeLimit);
        Serial.println(" seconds! Don't get 10 hits.");
        touchCount = 0; // Reset score
        startTime = currentTime; // Start the timer
        remainingTime = timeLimit; // Reset the timer display

        // Initialize the first random speed and its timer
        currentStepDelay = random(MIN_STEP_DELAY, MAX_STEP_DELAY + 1);
        lastSpeedChangeTime = currentTime;

        // Update timer alarm with initial speed
        timerAlarm(motorTimer, currentStepDelay, true, 0);

        Serial.print("Initial speed (stepDelay): ");
        Serial.print(currentStepDelay);
        Serial.println(" us.");

        // Start movement
        movingLeft = true;
        digitalWrite(D, HIGH); // Direction LEFT
        digitalWrite(E, LOW); // Enable motor
        motorEnabled = true;

        // Enable timer interrupt
        timerResume(motorTimer);
      } else {
        // --- STOPPING THE GAME ---
        unsigned long elapsedTime = currentTime - startTime;
        Serial.print("Game stopped by button. You survived for: ");
        Serial.print(elapsedTime / 1000.0, 2);
        Serial.println(" seconds.");

        // Stop timer
        timerPause(motorTimer);

        digitalWrite(E, HIGH); // Disable motor immediately
        motorEnabled = false;
        digitalWrite(S, LOW);  // Ensure step pin is LOW
      }
    }
  }
  lastButtonState = buttonState; // Remember the button state for the next loop
}

// --- SERIAL COMMANDS (BLOCKING) ---
void checkSerialCommands() {
  if (Serial.available() > 0) {
    String command = Serial.readStringUntil('\n');
    command.trim();

    // --- Commands that can run ANYTIME ---
    if (command.equalsIgnoreCase("stop")) {
      if (gameRunning) {
        Serial.println("Stopping game via Serial command...");
        gameRunning = false;
        timerPause(motorTimer);
        digitalWrite(E, HIGH);
        motorEnabled = false;
        digitalWrite(S, LOW);
      } else {
        Serial.println("Game is not running.");
      }
      return;
    }

    // --- Commands that run ONLY DURING GAME ---
    if (command.equalsIgnoreCase("touch")) {
      if (gameRunning) {
        Serial.println("Simulating touch via Serial...");
        triggerTouch();
      } else {
        Serial.println("Game is not running. Cannot simulate touch.");
      }
      return;
    }

    // If the game is running, block all other (debug) commands
    if (gameRunning) {
      Serial.println("Game is running. Press physical button or send 'stop' to halt.");
      return;
    }

    // --- Debug commands (only run if game is NOT running) ---
    if (command.equalsIgnoreCase("right")) {
      right();
    }
    if (command.equalsIgnoreCase("left")) {
      left();
    }
    if (command.equalsIgnoreCase("count")) {
      countSteps();
    }
    if (command.equalsIgnoreCase("center")) {
      center();
    }
    if (command.equalsIgnoreCase("lrcon")) {
      lr_continuous();
    }
    if (command.equalsIgnoreCase("start")) {
      Serial.println("Starting game via Serial command...");
      Serial.print("Survive ");
      Serial.print(timeLimit);
      Serial.println(" seconds! Don't get 10 hits.");
      gameRunning = true;
      touchCount = 0;
      startTime = millis();
      remainingTime = timeLimit;

      // Initialize the first random speed and its timer
      currentStepDelay = random(MIN_STEP_DELAY, MAX_STEP_DELAY + 1);
      lastSpeedChangeTime = millis();

      // Update timer alarm with initial speed
      timerAlarm(motorTimer, currentStepDelay, true, 0);

      Serial.print("Initial speed (stepDelay): ");
      Serial.print(currentStepDelay);
      Serial.println(" us.");

      movingLeft = true;
      digitalWrite(D, HIGH);
      digitalWrite(E, LOW);
      motorEnabled = true;

      // Enable timer
      timerResume(motorTimer);
    }
  }
}


// =======================================================
//   WARNING: BLOCKING UTILITY FUNCTIONS (For Debugging/Setup Only)
// =======================================================

/**
 * @brief Moves motor to RIGHT limit (limSWR). This is "Home".
 * @note This is a BLOCKING function. Temporarily disables timer during homing.
 */
void right() {
  Serial.println("going RIGHT (Home)...");
  timerPause(motorTimer); // Pause game timer during homing

  digitalWrite(E, LOW);  // Enable motor
  digitalWrite(D, LOW); // Direction 0 = RIGHT

  // Use a slower speed for homing (2ms per toggle = 4ms per full step)
  unsigned long homingDelay = 2000; // 2000 microseconds

  // Loop until the limit switch is pressed (reads LOW)
  while (digitalRead(limSWR) == HIGH) {
    digitalWrite(S, HIGH);
    delayMicroseconds(homingDelay);
    digitalWrite(S, LOW);
    delayMicroseconds(homingDelay);

    // Safety stop
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }
  }
  digitalWrite(E, HIGH); // Disable motor
  digitalWrite(S, LOW);  // Ensure step pin is LOW
  Serial.println("...arrived RIGHT!");
}

/**
 * @brief Moves motor to LEFT limit (limSWL). This is "End".
 * @note This is a BLOCKING function. Temporarily disables timer during homing.
 */
void left() {
  Serial.println("going LEFT (End)...");
  timerPause(motorTimer); // Pause game timer during homing

  digitalWrite(E, LOW);   // Enable motor
  digitalWrite(D, HIGH); // Direction 1 = LEFT

  // Use a slower speed for homing (2ms per toggle = 4ms per full step)
  unsigned long homingDelay = 2000; // 2000 microseconds

  // Loop until the limit switch is pressed (reads LOW)
  while (digitalRead(limSWL) == HIGH) {
    digitalWrite(S, HIGH);
    delayMicroseconds(homingDelay);
    digitalWrite(S, LOW);
    delayMicroseconds(homingDelay);

    // Safety stop
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }
  }
  digitalWrite(E, HIGH); // Disable motor
  digitalWrite(S, LOW);  // Ensure step pin is LOW
  Serial.println("...arrived LEFT!");
}

/**
 * @brief (BLOCKING) Moves back and forth continuously for debugging.
 */
void lr_continuous() {
  Serial.println("Moving back and forth (continuous)...");
  Serial.println("WARNING: This will loop forever. Send 's' or reset to stop.");

  timerPause(motorTimer);

  left(); // Go to one side to start
  digitalWrite(E, LOW); // Enable motor
  bool goingLeft = false; // We just arrived left, so next move is right

  unsigned long debugDelay = 500; // 500 microseconds for debug speed

  while (true) {
    // Check for serial 's' to stop
    if (Serial.available() > 0 && Serial.read() == 's') {
      Serial.println("STOP");
      break;
    }

    if (goingLeft) {
      digitalWrite(D, HIGH); // Direction 1 = LEFT
      while (digitalRead(limSWL) == HIGH) {
        digitalWrite(S, HIGH);
        delayMicroseconds(debugDelay);
        digitalWrite(S, LOW);
        delayMicroseconds(debugDelay);
        if (Serial.available() > 0 && Serial.read() == 's') break;
      }
      goingLeft = false;
      Serial.println("...hit left");
    } else {
      digitalWrite(D, LOW);  // Direction 0 = RIGHT
      while (digitalRead(limSWR) == HIGH) {
        digitalWrite(S, HIGH);
        delayMicroseconds(debugDelay);
        digitalWrite(S, LOW);
        delayMicroseconds(debugDelay);
        if (Serial.available() > 0 && Serial.read() == 's') break;
      }
      goingLeft = true;
      Serial.println("...hit right");
    }
  }
  digitalWrite(E, HIGH); // Disable motor
  digitalWrite(S, LOW);
}

/**
 * @brief (BLOCKING) Moves motor to the approximate center.
 */
void center() {
  right(); // Go home first
  Serial.println("centering...");
  timerPause(motorTimer);

  digitalWrite(E, LOW);
  digitalWrite(D, HIGH); // Move LEFT (away from home)

  unsigned long homingDelay = 2000;

  // Assumes 20000 steps total (adjust if you run countSteps())
  for (int i = 0; i < 10000; i++) {
    digitalWrite(S, HIGH);
    delayMicroseconds(homingDelay);
    digitalWrite(S, LOW);
    delayMicroseconds(homingDelay);
  }
  digitalWrite(E, HIGH);
  digitalWrite(S, LOW);
  Serial.println("...centered!");
}

/**
 * @brief (BLOCKING) Counts total steps between limits.
 */
void countSteps() {
  right(); // Go home first
  Serial.println("counting steps to left limit...");
  timerPause(motorTimer);

  digitalWrite(E, LOW);
  digitalWrite(D, HIGH); // Move LEFT

  unsigned long homingDelay = 2000;
  int counter = 0;

  while (digitalRead(limSWL) == HIGH) {
    digitalWrite(S, HIGH);
    delayMicroseconds(homingDelay);
    digitalWrite(S, LOW);
    delayMicroseconds(homingDelay);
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
