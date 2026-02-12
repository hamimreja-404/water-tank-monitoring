/*
 * ESP32 Water Tank Monitoring System (FINAL FIXED VERSION)
 * Meets ALL user-defined requirements
 */

#include <Arduino.h>
#include <TM1637Display.h>

/* ---------------- PIN DEFINITIONS ---------------- */
#define PIN_TRIG    5
#define PIN_ECHO    18
#define PIN_CLK     22
#define PIN_DIO     23
#define PIN_LDR     19
#define PIN_BUZZER  21
#define PIN_BUTTON  4

/* ---------------- CONSTANTS ---------------- */
const int TANK_HEIGHT_CM = 120;

// Change thresholds
const int CHANGE_LIGHT = 3;
const int CHANGE_MEDIUM = 5;
const int CHANGE_SIGNIFICANT = 9;

// Intervals (ms)
const unsigned long INTERVAL_30S = 30000UL;
const unsigned long INTERVAL_1M  = 60000UL;
const unsigned long INTERVAL_5M  = 300000UL;
const unsigned long INTERVAL_10M = 600000UL;
const unsigned long INTERVAL_15M = 900000UL;
const unsigned long INTERVAL_20M = 1200000UL;
const unsigned long INTERVAL_30M = 1800000UL;

const unsigned long DISPLAY_TIMEOUT = 5000;
const unsigned long LONG_PRESS_TIME = 2000;

// Alerts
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
  Serial.begin(115200);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  display.setBrightness(0x0f);
  display.clear();
  digitalWrite(PIN_BUZZER, LOW);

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

  if (sysState == SLEEP) {
    digitalWrite(PIN_BUZZER, LOW);
    if (displayOn) {
      display.clear();
      displayOn = false;
    }
    return;
  }

  if (millis() - lastMeasureTime >= measureInterval) {
    measureNow();
    lastMeasureTime = millis();
  }

  if (displayOn && millis() - displayOnTime > DISPLAY_TIMEOUT) {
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
  if (dist > TANK_HEIGHT_CM) dist = TANK_HEIGHT_CM;

  prevLevelCM = levelCM;
  levelCM = TANK_HEIGHT_CM - dist;
  percent = constrain(map(levelCM, 0, TANK_HEIGHT_CM, 0, 100), 0, 100);

  deltaH = abs(levelCM - prevLevelCM);
  direction = (levelCM > prevLevelCM) ? FILLING : NOT_FILLING;

  updateZone();
  updateInterval();

  alertActive = (percent <= ALERT_LOW || percent >= ALERT_HIGH);
  if (!alertActive) buzzerSilenced = false;

  display.showNumberDec(percent, false);
  displayOn = true;
  displayOnTime = millis();

  /* Sleep decision (NIGHT ONLY) */
  if (dnMode == NIGHT && deltaH < CHANGE_LIGHT && measureInterval >= INTERVAL_30M) {
    stableCount++;
    if (stableCount >= 2) sysState = SLEEP;
  } else {
    stableCount = 0;
    sysState = NORMAL;
  }

  Serial.printf("Level:%dcm %d%% Δ:%d Int:%lus Mode:%s\n",
                levelCM, percent, deltaH, measureInterval / 1000,
                direction == FILLING ? "FILL" : "USE");
}

void updateInterval() {
  if (direction == FILLING) {
    measureInterval = INTERVAL_30S;
    return;
  }

  unsigned long minI = zoneMin();
  unsigned long maxI = (dnMode == NIGHT) ? INTERVAL_30M : zoneMax();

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
  if (zone == Z_LOW) return 120000;
  if (zone == Z_MID_LOW) return INTERVAL_5M;
  if (zone == Z_MID_HIGH) return INTERVAL_10M;
  return INTERVAL_20M;
}

/* ---------------- BUTTON ---------------- */
void handleButton() {
  bool state = digitalRead(PIN_BUTTON) == LOW;

  if (state && !btnPressed) {
    btnPressed = true;
    btnStart = millis();
  }

  if (!state && btnPressed) {
    unsigned long dur = millis() - btnStart;
    if (dur < LONG_PRESS_TIME) {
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

  if (state && btnPressed && millis() - btnStart >= LONG_PRESS_TIME) {
    sysState = NORMAL;
    measureNow();
    btnPressed = false;
  }
}

/* ---------------- BUZZER ---------------- */
void handleBuzzer() {
  if (alertActive && dnMode == DAY && !buzzerSilenced)
    digitalWrite(PIN_BUZZER, HIGH);
  else
    digitalWrite(PIN_BUZZER, LOW);
}

/* ---------------- DAY / NIGHT ---------------- */
void updateDayNight() {
  dnMode = (digitalRead(PIN_LDR) == HIGH) ? NIGHT : DAY;
  if (dnMode == DAY && sysState == SLEEP) sysState = NORMAL;
}

/* ---------------- ULTRASONIC ---------------- */
int readDistance() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long d = pulseIn(PIN_ECHO, HIGH, 30000);
  if (d == 0) return TANK_HEIGHT_CM;
  return d * 0.034 / 2;
}
