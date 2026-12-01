#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <ctype.h>
#include <stdio.h>
#include <MFRC522.h>
#include <LiquidCrystal_I2C.h>

#ifndef ENABLE_SD_LOGGING
#define ENABLE_SD_LOGGING 0
#endif

#if ENABLE_SD_LOGGING
#include <SD.h>
#endif

// Pin assignments from the project sheet, with non-conflicting MFRC522 pins.
constexpr uint8_t RIGHT_IR_PIN = A0;
constexpr uint8_t LEFT_IR_PIN = A1;

constexpr uint8_t ULTRASONIC_TRIG_PIN = 3;
constexpr uint8_t ULTRASONIC_ECHO_PIN = 4;

constexpr uint8_t MOTOR_IN1_PIN = 5;
constexpr uint8_t MOTOR_IN2_PIN = 6;
constexpr uint8_t MOTOR_IN3_PIN = 9;
constexpr uint8_t MOTOR_IN4_PIN = 10;

constexpr uint8_t BUZZER_PIN = 8;

// The MFRC522 uses the UNO hardware SPI bus: SCK=D13, MISO=D12, MOSI=D11.
// D10 is already assigned to the L298N, so the reader's chip-select is D7.
constexpr uint8_t RFID_SS_PIN = 7;
constexpr uint8_t RFID_RST_PIN = 2;

// Optional SD module shares SPI with the MFRC522 and has its own chip-select.
constexpr uint8_t SD_CS_PIN = A3;

constexpr uint8_t IR_ACTIVE_STATE = LOW;  // Change to HIGH for active-high IR modules.
constexpr uint8_t LCD_I2C_ADDRESS = 0x27; // Change to 0x3F if that is your LCD backpack address.
constexpr uint8_t LCD_COLUMNS = 16;
constexpr uint8_t LCD_ROWS = 2;

constexpr float OBSTACLE_DISTANCE_CM = 20.0f;
constexpr unsigned long ULTRASONIC_TIMEOUT_US = 25000UL;
constexpr unsigned long CHECKPOINT_REARM_DELAY_MS = 250UL;
constexpr uint16_t DENIED_BEEP_FREQUENCY_HZ = 2200;
constexpr uint8_t DENIED_BEEP_COUNT = 3;

// Replace the placeholder with each permitted card's UID, formatted as
// uppercase byte pairs separated by spaces, for example "04 A1 B2 C3 D4".
// The placeholder deliberately matches no physical card (fail-closed default).
const char *AUTHORIZED_UIDS[] = {
  "REPLACE_WITH_CARD_UID"
};
constexpr size_t AUTHORIZED_UID_COUNT =
    sizeof(AUTHORIZED_UIDS) / sizeof(AUTHORIZED_UIDS[0]);

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
LiquidCrystal_I2C lcd(LCD_I2C_ADDRESS, LCD_COLUMNS, LCD_ROWS);

bool sdReady = false;
bool obstacleWasPresent = false;
bool checkpointArmed = true;
bool clearingCheckpoint = false;
bool markerClearTiming = false;
unsigned long markerClearSinceMs = 0;
uint16_t checkpointNumber = 1;

void displayMessage(const char *line1, const char *line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1);
  lcd.setCursor(0, 1);
  lcd.print(line2);
}

void stopMotors() {
  digitalWrite(MOTOR_IN1_PIN, LOW);
  digitalWrite(MOTOR_IN2_PIN, LOW);
  digitalWrite(MOTOR_IN3_PIN, LOW);
  digitalWrite(MOTOR_IN4_PIN, LOW);
}

void leftMotorForward() {
  digitalWrite(MOTOR_IN1_PIN, HIGH);
  digitalWrite(MOTOR_IN2_PIN, LOW);
}

void rightMotorForward() {
  digitalWrite(MOTOR_IN3_PIN, HIGH);
  digitalWrite(MOTOR_IN4_PIN, LOW);
}

void driveForward() {
  leftMotorForward();
  rightMotorForward();
}

void steerLeft() {
  stopMotors();
  rightMotorForward();
}

void steerRight() {
  stopMotors();
  leftMotorForward();
}

bool irSensorOnLine(uint8_t pin) {
  return digitalRead(pin) == IR_ACTIVE_STATE;
}

bool isCheckpointMarker(bool leftOnLine, bool rightOnLine) {
  // A wide marker stripe must be visible to both IR sensors at once.
  return leftOnLine && rightOnLine;
}

bool obstacleDetected() {
  digitalWrite(ULTRASONIC_TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(ULTRASONIC_TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(ULTRASONIC_TRIG_PIN, LOW);

  const unsigned long durationUs =
      pulseIn(ULTRASONIC_ECHO_PIN, HIGH, ULTRASONIC_TIMEOUT_US);

  // A zero duration means no echo was received within the sensor timeout.
  if (durationUs == 0) {
    return false;
  }

  const float distanceCm = (durationUs * 0.0343f) / 2.0f;
  return distanceCm <= OBSTACLE_DISTANCE_CM;
}

void formatCurrentUid(char *output, size_t outputSize) {
  if (outputSize == 0) {
    return;
  }

  output[0] = '\0';
  size_t used = 0;

  for (uint8_t i = 0; i < rfid.uid.size; ++i) {
    const int written = snprintf(
        output + used,
        outputSize - used,
        (i == 0) ? "%02X" : " %02X",
        rfid.uid.uidByte[i]);

    if (written < 0 || static_cast<size_t>(written) >= outputSize - used) {
      output[0] = '\0';
      return;
    }

    used += static_cast<size_t>(written);
  }
}

bool equalsIgnoreCase(const char *left, const char *right) {
  while (*left != '\0' && *right != '\0') {
    if (toupper(static_cast<unsigned char>(*left)) !=
        toupper(static_cast<unsigned char>(*right))) {
      return false;
    }
    ++left;
    ++right;
  }

  return *left == '\0' && *right == '\0';
}

bool isAuthorizedUid(const char *uid) {
  for (size_t i = 0; i < AUTHORIZED_UID_COUNT; ++i) {
    if (equalsIgnoreCase(uid, AUTHORIZED_UIDS[i])) {
      return true;
    }
  }

  return false;
}

void soundAccessDenied() {
  for (uint8_t i = 0; i < DENIED_BEEP_COUNT; ++i) {
    tone(BUZZER_PIN, DENIED_BEEP_FREQUENCY_HZ, 180);
    delay(230);
  }
  noTone(BUZZER_PIN);
}

void logAccessEvent(const char *uid, bool authorized) {
  Serial.print(F("checkpoint="));
  Serial.print(checkpointNumber);
  Serial.print(F(",uid="));
  Serial.print(uid);
  Serial.print(F(",result="));
  Serial.println(authorized ? F("AUTHORIZED") : F("UNAUTHORIZED"));

#if ENABLE_SD_LOGGING
  if (!sdReady) {
    return;
  }

  const bool newLogFile = !SD.exists("patrol.csv");
  File logFile = SD.open("patrol.csv", FILE_WRITE);

  if (!logFile) {
    Serial.println(F("SD log write failed"));
    return;
  }

  if (newLogFile) {
    logFile.println(F("uptime_ms,checkpoint,uid,result"));
  }

  logFile.print(millis());
  logFile.print(',');
  logFile.print(checkpointNumber);
  logFile.print(',');
  logFile.print(uid);
  logFile.print(',');
  logFile.println(authorized ? F("AUTHORIZED") : F("UNAUTHORIZED"));
  logFile.close();
#endif
}

void handleCheckpoint() {
  char secondLine[17];
  snprintf(secondLine, sizeof(secondLine), "Scan #%u", checkpointNumber);
  displayMessage("CHECKPOINT", secondLine);

  Serial.print(F("Checkpoint "));
  Serial.print(checkpointNumber);
  Serial.println(F(": waiting for RFID card/tag"));

  // The robot remains stopped until a tag is presented. This is fail-safe:
  // no tag means no verification and no patrol movement from this checkpoint.
  while (true) {
    if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
      break;
    }
    delay(40);
  }

  char uidText[32];
  formatCurrentUid(uidText, sizeof(uidText));
  const bool authorized = isAuthorizedUid(uidText);

  if (authorized) {
    displayMessage("ACCESS GRANTED", "Visit recorded");
  } else {
    displayMessage("ACCESS DENIED", "Alert generated");
    soundAccessDenied();
  }

  logAccessEvent(uidText, authorized);

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  ++checkpointNumber;
  delay(900);
  displayMessage("PATROL RESUMING", "Next checkpoint");
}

void setup() {
  Serial.begin(115200);

  pinMode(RIGHT_IR_PIN, INPUT);
  pinMode(LEFT_IR_PIN, INPUT);

  pinMode(ULTRASONIC_TRIG_PIN, OUTPUT);
  pinMode(ULTRASONIC_ECHO_PIN, INPUT);
  digitalWrite(ULTRASONIC_TRIG_PIN, LOW);

  pinMode(MOTOR_IN1_PIN, OUTPUT);
  pinMode(MOTOR_IN2_PIN, OUTPUT);
  pinMode(MOTOR_IN3_PIN, OUTPUT);
  pinMode(MOTOR_IN4_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  stopMotors();

  pinMode(RFID_SS_PIN, OUTPUT);
  digitalWrite(RFID_SS_PIN, HIGH);

#if ENABLE_SD_LOGGING
  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(SD_CS_PIN, HIGH);
#endif

  Wire.begin();
  lcd.init();
  lcd.backlight();

  SPI.begin();
  rfid.PCD_Init();

#if ENABLE_SD_LOGGING
  sdReady = SD.begin(SD_CS_PIN);
  if (sdReady) {
    Serial.println(F("SD logging enabled"));
  } else {
    Serial.println(F("SD initialization failed; serial logging remains available"));
  }
#else
  Serial.println(F("SD logging disabled at build time"));
#endif

  displayMessage("RFID PATROL BOT", "Starting...");
  Serial.println(F("RFID access-control patrol robot ready"));
  Serial.println(F("Place the robot on its line track; both IR sensors mark checkpoints."));
  delay(1000);
  displayMessage("PATROL RUNNING", "Following track");
}

void loop() {
  if (obstacleDetected()) {
    stopMotors();

    if (!obstacleWasPresent) {
      displayMessage("OBSTACLE AHEAD", "Waiting to clear");
      Serial.println(F("Obstacle detected; motors stopped"));
      obstacleWasPresent = true;
    }

    delay(60);
    return;
  }

  if (obstacleWasPresent) {
    obstacleWasPresent = false;
    displayMessage("PATROL RUNNING", "Following track");
    Serial.println(F("Path clear; patrol resumed"));
  }

  const bool leftOnLine = irSensorOnLine(LEFT_IR_PIN);
  const bool rightOnLine = irSensorOnLine(RIGHT_IR_PIN);

  if (clearingCheckpoint) {
    if (isCheckpointMarker(leftOnLine, rightOnLine)) {
      markerClearTiming = false;
    } else if (!markerClearTiming) {
      markerClearSinceMs = millis();
      markerClearTiming = true;
    } else if (millis() - markerClearSinceMs >= CHECKPOINT_REARM_DELAY_MS) {
      clearingCheckpoint = false;
      checkpointArmed = true;
      markerClearTiming = false;
    }

    // Keep following the ordinary track while moving off the wider checkpoint
    // stripe. Stopping here would leave the robot stranded as soon as one IR
    // sensor stopped seeing the marker.
    if (leftOnLine && !rightOnLine) {
      steerLeft();
    } else if (!leftOnLine && rightOnLine) {
      steerRight();
    } else {
      driveForward();
    }

    delay(20);
    return;
  }

  if (checkpointArmed && isCheckpointMarker(leftOnLine, rightOnLine)) {
    stopMotors();
    checkpointArmed = false;
    clearingCheckpoint = true;
    markerClearTiming = false;
    handleCheckpoint();
    return;
  }

  // The two IR modules follow the physical track. A single active sensor
  // steers toward that side; neither active sensor means continue forward.
  if (leftOnLine && !rightOnLine) {
    steerLeft();
  } else if (!leftOnLine && rightOnLine) {
    steerRight();
  } else {
    driveForward();
  }

  delay(20);
}
