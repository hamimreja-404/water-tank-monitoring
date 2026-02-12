/*
 * Arduino Nano Water Tank Monitoring System
 * Adapted from ESP32 Version - Maintains Exact Logic
 */

#include <Arduino.h>
#include <TM1637Display.h>

/* ---------------- PIN DEFINITIONS (NANO MAPPING) ---------------- */
#define PIN_CLK     2   // Display CLK
#define PIN_DIO     3   // Display DIO
#define PIN_BUTTON  4   // Push Button
#define PIN_LDR     6   // LDR Sensor (Digital Output)
#define PIN_TRIG    9   // Ultrasonic Trig
#define PIN_ECHO    10  // Ultrasonic Echo
#define PIN_BUZZER  11  // Buzzer

/* ---------------- CONSTANTS ---------------- */
const int TANK_HEIGHT_CM = 120; // Max height of tank in cm

// Change thresholds (cm)
const int CHANGE_LIGHT = 3;
const int CHANGE_MEDIUM = 5;
const int CHANGE_SIGNIFICANT = 9;

// Intervals (milliseconds)
const unsigned long INTERVAL_30S = 30000UL;
const unsigned long INTERVAL_1M  = 60000UL;
const unsigned long INTERVAL_5M  = 300000UL;
const unsigned long INTERVAL_10M = 600000UL;
const unsigned long INTERVAL_15M = 900000UL;
const unsigned long INTERVAL_20M = 1200000UL;
const unsigned long INTERVAL_30M = 1800000UL;

const unsigned long DISPLAY_TIMEOUT = 5000;
const unsigned long LONG_PRESS_TIME = 2000;

// Alerts (Percentage)
const int ALERT_LOW = 30;
const int ALERT_HIGH = 95;

/* ---------------- DISPLAY ---------------- */
TM1637Display display(PIN_CLK, PIN_DIO);

/* ---------------- ENUMS ---------------- */
enum Zone { Z_LOW, Z_MID_LOW, Z_MID_HIGH, Z_HIGH };
enum Direction { FILLING, NOT_FILLING };
enum DayNight { DAY, NIGHT };
enum SystemState { NORMAL, SLEEP };

/* ---------------- GLOBALS ---------------- */
Zone zone;
Direction direction;
DayNight dnMode;
SystemState sysState = NORMAL;

int levelCM = 0;
int prevLevelCM = 0;
int percent = 0;
int deltaH = 0;

unsigned long measureInterval = INTERVAL_30S;
unsigned long lastMeasureTime = 0;
unsigned long displayOnTime = 0;

bool displayOn = false;
bool alertActive = false;
bool buzzerSilenced = false;

/* Sleep stability control */
unsigned int stableCount = 0;

/* Button */
bool btnPressed = false;
unsigned long btnStart = 0;

/* ---------------- FUNCTION DECLARATIONS ---------------- */
int readDistance();
void measureNow();
void updateZone();
void updateInterval();
void handleButton();
void handleBuzzer();
void updateDayNight();
unsigned long zoneMin();
unsigned long zoneMax();

/* ---------------- SETUP ---------------- */
void setup() {
  Serial.begin(115200); // Standard baud rate

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP); // Internal pullup for button

  display.setBrightness(0x0f);
  display.clear();
  digitalWrite(PIN_BUZZER, LOW);

  // Initial measurement
  measureNow();

  if (direction == FILLING)
    measureInterval = INTERVAL_30S;
  else
    measureInterval = zoneMin();

  lastMeasureTime = millis();
}

/* ---------------- LOOP ---------------- */
void loop() {
  handleButton();
  updateDayNight();

  // Sleep Logic (Stops logic if in SLEEP mode)
  if (sysState == SLEEP) {
    digitalWrite(PIN_BUZZER, LOW);
    if (displayOn) {
      display.clear();
      displayOn = false;
    }
    return; // Skip the rest of the loop
  }

  // Measurement Timer
  if (millis() - lastMeasureTime >= measureInterval) {
    measureNow();
    lastMeasureTime = millis();
  }

  // Display Timeout
  if (displayOn && millis() - displayOnTime > DISPLAY_TIMEOUT) {
    // Keep display ON if there is an alert during the DAY
    if (!(alertActive && dnMode == DAY)) {
      display.clear();
      displayOn = false;
    }
  }

  handleBuzzer();
}

/* ---------------- CORE LOGIC ---------------- */
void measureNow() {
  int dist = readDistance();
  // Cap distance at tank height
  if (dist > TANK_HEIGHT_CM) dist = TANK_HEIGHT_CM;

  prevLevelCM = levelCM;
  levelCM = TANK_HEIGHT_CM - dist; // Convert distance to liquid height
  percent = constrain(map(levelCM, 0, TANK_HEIGHT_CM, 0, 100), 0, 100);

  deltaH = abs(levelCM - prevLevelCM);
  direction = (levelCM > prevLevelCM) ? FILLING : NOT_FILLING;

  updateZone();
  updateInterval();

  // Check Alerts
  alertActive = (percent <= ALERT_LOW || percent >= ALERT_HIGH);
  if (!alertActive) buzzerSilenced = false; // Reset silence if alert clears

  // Update Display
  display.showNumberDec(percent, false);
  displayOn = true;
  displayOnTime = millis();

  /* Sleep decision (NIGHT ONLY) */
  // If Night + Stable Level + Max Interval reached -> Go to Sleep
  if (dnMode == NIGHT && deltaH < CHANGE_LIGHT && measureInterval >= INTERVAL_30M) {
    stableCount++;
    if (stableCount >= 2) sysState = SLEEP;
  } else {
    stableCount = 0;
    sysState = NORMAL;
  }

  // Log to Serial (Replaced printf for Nano compatibility)
  Serial.print("Level:"); Serial.print(levelCM);
  Serial.print("cm "); Serial.print(percent);
  Serial.print("% D:"); Serial.print(deltaH);
  Serial.print(" Int:"); Serial.print(measureInterval / 1000);
  Serial.print("s Mode:"); Serial.println(direction == FILLING ? "FILL" : "USE");
}

void updateInterval() {
  if (direction == FILLING) {
    measureInterval = INTERVAL_30S;
    return;
  }

  unsigned long minI = zoneMin();
  unsigned long maxI = (dnMode == NIGHT) ? INTERVAL_30M : zoneMax();

  // Adaptive Logic
  if (deltaH >= CHANGE_SIGNIFICANT) {
    measureInterval = minI;
  } else if (deltaH >= CHANGE_MEDIUM) {
    measureInterval = max(measureInterval / 2, minI);
  } else if (deltaH < CHANGE_LIGHT) {
    measureInterval = min(measureInterval * 2, maxI);
  }

  measureInterval = constrain(measureInterval, minI, maxI);
}

void updateZone() {
  if (percent <= 30) zone = Z_LOW;
  else if (percent <= 50) zone = Z_MID_LOW;
  else if (percent <= 85) zone = Z_MID_HIGH;
  else zone = Z_HIGH;
}

unsigned long zoneMin() {
  if (zone == Z_LOW) return INTERVAL_30S;
  if (zone == Z_MID_LOW) return INTERVAL_1M;
  if (zone == Z_MID_HIGH) return INTERVAL_5M;
  return INTERVAL_10M;
}

unsigned long zoneMax() {
  if (zone == Z_LOW) return 120000; // 2 minutes
  if (zone == Z_MID_LOW) return INTERVAL_5M;
  if (zone == Z_MID_HIGH) return INTERVAL_10M;
  return INTERVAL_20M;
}

/* ---------------- BUTTON ---------------- */
void handleButton() {
  bool state = digitalRead(PIN_BUTTON) == LOW; // Active LOW

  // Detect Press
  if (state && !btnPressed) {
    btnPressed = true;
    btnStart = millis();
  }

  // Detect Release (Short Press)
  if (!state && btnPressed) {
    unsigned long dur = millis() - btnStart;
    if (dur < LONG_PRESS_TIME) {
      // Short press: Silence buzzer or wake display
      if (alertActive) {
        buzzerSilenced = true;
        digitalWrite(PIN_BUZZER, LOW);
      }
      display.showNumberDec(percent, false);
      displayOn = true;
      displayOnTime = millis();
    }
    btnPressed = false;
  }

  // Detect Long Hold
  if (state && btnPressed && millis() - btnStart >= LONG_PRESS_TIME) {
    // Long press: Reset System State to NORMAL
    sysState = NORMAL;
    measureNow(); // Force immediate measurement
    btnPressed = false; // Prevent re-triggering until release
  }
}

/* ---------------- BUZZER ---------------- */
void handleBuzzer() {
  // Buzzer works only in DAY mode and if not silenced
  if (alertActive && dnMode == DAY && !buzzerSilenced)
    digitalWrite(PIN_BUZZER, HIGH);
  else
    digitalWrite(PIN_BUZZER, LOW);
}

/* ---------------- DAY / NIGHT ---------------- */
void updateDayNight() {
  // Assumes LDR Module outputs HIGH when DARK (Night)
  // If your module is opposite, swap DAY/NIGHT
  dnMode = (digitalRead(PIN_LDR) == HIGH) ? NIGHT : DAY;
  
  // Auto-wake if Sun rises
  if (dnMode == DAY && sysState == SLEEP) sysState = NORMAL;
}

/* ---------------- ULTRASONIC ---------------- */
int readDistance() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  // pulseIn timeout 30000 microseconds (approx 5 meters max)
  long d = pulseIn(PIN_ECHO, HIGH, 30000);
  
  if (d == 0) return TANK_HEIGHT_CM; // Timeout/Error -> assume empty/max distance
  return d * 0.034 / 2;
}