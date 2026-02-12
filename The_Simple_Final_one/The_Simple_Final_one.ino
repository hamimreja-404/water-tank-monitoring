/*
 * Arduino Nano Water Tank Monitoring System
 * VERSION: FAIL-SAFE & MOTOR AWARE
 */

#include <Arduino.h>
#include <TM1637Display.h>

/* ---------------- PIN DEFINITIONS ---------------- */
#define PIN_CLK     2
#define PIN_DIO     3
#define PIN_BUTTON  4
#define PIN_LDR     6
#define PIN_TRIG    9
#define PIN_ECHO    10
#define PIN_BUZZER  11

/* ---------------- CONFIG ---------------- */
const int SENSOR_HEIGHT_CM = 130; 
const int ALERT_LOW  = 15;
const int ALERT_HIGH = 80;

/* ---------------- TIMING ---------------- */
const unsigned long INTERVAL_NORMAL = 30000UL;
const unsigned long INTERVAL_FILL   = 15000UL;
const unsigned long ALERT_CONFIRM_TIME = 30000UL;
const unsigned long ALERT_REPEAT_TIME  = 300000UL;
const unsigned long BUZZER_PLAY_TIME   = 30000UL;

const unsigned long PRESS_SILENCE  = 1500;
const unsigned long PRESS_SHUTDOWN = 5000;

/* ---------------- OBJECTS ---------------- */
TM1637Display display(PIN_CLK, PIN_DIO);

/* ---------------- SYSTEM STATE ---------------- */
enum SystemState { STARTUP, RUNNING, SHUTDOWN, SENSOR_FAIL };
SystemState sysState = STARTUP;

/* ---------------- GLOBALS ---------------- */
int percent = 0;
int displayPercent = 0;
float waterLevelCM = 0;
float prevLevelCM  = 0;

bool isDay = true;
bool alertActive = false;
bool buzzerSilenced = false;
bool motorOn = false;

unsigned long lastMeasureTime = 0;
unsigned long lastBlinkTime = 0;
unsigned long lastAnimTime = 0;
bool colonState = false;

/* Button & Alert Globals */
bool btnPressed = false;
unsigned long btnStart = 0;
unsigned long alertConfirmStart = 0;
unsigned long buzzerStartTime = 0;
unsigned long lastAlertTime = 0;

/* Segments for "FAIL" */
const uint8_t SEG_FAIL[] = {
  0b01110001, // F
  0b01110111, // A
  0b00000110, // I
  0b00111000  // L
};

/* ---------------- FUNCTION DECLARATIONS ---------------- */
void measureNow();
void handleButton();
void handleBuzzer();
void refreshDisplay();
void startupAnimation();
void motorAnimation();

void setup() {
  Serial.begin(115200);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  display.setBrightness(0x0f);
  display.clear();
  lastMeasureTime = millis();
}

void loop() {
  handleButton();
  
  if (sysState == SHUTDOWN) return;

  if (sysState == SENSOR_FAIL) {
    display.setSegments(SEG_FAIL);
    if (millis() - lastMeasureTime > 5000) { // Retry every 5s
      measureNow();
    }
    return;
  }

  if (sysState == STARTUP) {
    startupAnimation();
    if (millis() - lastMeasureTime >= 2000) {
      measureNow(); 
      // If measureNow succeeds, it switches state to RUNNING
    }
    return;
  }

  // Handle Display Blinking (Colon)
  if (millis() - lastBlinkTime >= 500) {
    lastBlinkTime = millis();
    colonState = !colonState;
    refreshDisplay();
  }

  // Timing logic for measurement
  unsigned long interval = motorOn ? INTERVAL_FILL : INTERVAL_NORMAL;
  if (millis() - lastMeasureTime >= interval) {
    measureNow();
  }

  handleBuzzer();
}

void measureNow() {
  lastMeasureTime = millis();
  isDay = (digitalRead(PIN_LDR) == LOW);

  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  // pulseIn with 30ms timeout
  long duration = pulseIn(PIN_ECHO, HIGH, 30000);
  
  if (duration <= 0) {
    sysState = SENSOR_FAIL;
    return;
  }

  float distCM = duration * 0.034 / 2;
  
  if (distCM > SENSOR_HEIGHT_CM + 10 || distCM < 2) {
    sysState = SENSOR_FAIL;
    return;
  }

  // If we reach here, sensor is working
  sysState = RUNNING;

  prevLevelCM = waterLevelCM;
  waterLevelCM = SENSOR_HEIGHT_CM - distCM;
  waterLevelCM = constrain(waterLevelCM, 0, SENSOR_HEIGHT_CM);

  percent = map(waterLevelCM, 0, SENSOR_HEIGHT_CM, 0, 100);
  percent = constrain(percent, 0, 100);

  displayPercent = percent;
  // Apply a small offset for sensor clearance if needed
  if (displayPercent > 0 && displayPercent < 96) displayPercent += 4;
  displayPercent = constrain(displayPercent, 0, 100);

  // Motor Detection: 1.5cm rise suggests pump activity
  motorOn = (waterLevelCM - prevLevelCM) >= 1.5;

  // Logic for Alert
  alertActive = (percent < ALERT_LOW) || (motorOn && percent > ALERT_HIGH);

  if (alertActive && isDay && !buzzerSilenced) {
    if (alertConfirmStart == 0) alertConfirmStart = millis();
    if (millis() - alertConfirmStart >= ALERT_CONFIRM_TIME &&
        millis() - lastAlertTime >= ALERT_REPEAT_TIME) {
      buzzerStartTime = millis();
      lastAlertTime = millis();
    }
  } else {
    alertConfirmStart = 0;
  }

  refreshDisplay();
}

void refreshDisplay() {
  if (motorOn) {
    motorAnimation();
  } else {
    uint8_t mask = colonState ? 0x40 : 0x00;
    display.showNumberDecEx(displayPercent, mask, false);
  }
}

void motorAnimation() {
  static uint8_t frame = 0;
  if (millis() - lastAnimTime < 250) return;
  lastAnimTime = millis();

  uint8_t segs[4];
  uint8_t anim[4] = {0b00000001, 0b00000010, 0b00000100, 0b00001000};

segs[0] = display.encodeDigit(displayPercent / 10);
segs[1] = display.encodeDigit(displayPercent % 10);

  segs[2] = anim[frame];
  segs[3] = anim[(frame + 1) % 4];

  display.setSegments(segs);
  frame = (frame + 1) % 4;
}

void startupAnimation() {
  static unsigned long lastAnim = 0;
  static int pos = 0;
  static int dir = 1;
  if (millis() - lastAnim < 120) return;
  lastAnim = millis();
  uint8_t segs[4] = {0, 0, 0, 0};
  segs[pos] = 0b01000000;
  display.setSegments(segs);
  pos += dir;
  if (pos == 3 || pos == 0) dir = -dir;
}

void handleButton() {
  bool pressed = (digitalRead(PIN_BUTTON) == LOW);

  if (sysState == SHUTDOWN) {
    if (pressed) {
      sysState = STARTUP;
      buzzerSilenced = false;
      delay(500);
    }
    return;
  }

  if (pressed && !btnPressed) {
    btnPressed = true;
    btnStart = millis();
  }

  if (pressed && btnPressed) {
    unsigned long d = millis() - btnStart;
    if (d >= PRESS_SILENCE && d < PRESS_SHUTDOWN) {
      buzzerSilenced = true;
      digitalWrite(PIN_BUZZER, LOW);
    }
    if (d >= PRESS_SHUTDOWN) {
      sysState = SHUTDOWN;
      display.clear();
      digitalWrite(PIN_BUZZER, LOW);
      while (digitalRead(PIN_BUTTON) == LOW);
      btnPressed = false;
    }
  }

  if (!pressed && btnPressed) {
    if (millis() - btnStart < PRESS_SILENCE) {
      measureNow();
    }
    btnPressed = false;
  }
}

void handleBuzzer() {
  static unsigned long buzzerTimer = 0;
  static bool bState = false;
  if (!alertActive || !isDay || buzzerSilenced) {
    digitalWrite(PIN_BUZZER, LOW);
    return;
  }
  if (millis() - buzzerStartTime >= BUZZER_PLAY_TIME) {
    digitalWrite(PIN_BUZZER, LOW);
    return;
  }
  unsigned long interval = bState ? 200 : 150;
  if (millis() - buzzerTimer >= interval) {
    buzzerTimer = millis();
    bState = !bState;
    digitalWrite(PIN_BUZZER, bState);
  }
}