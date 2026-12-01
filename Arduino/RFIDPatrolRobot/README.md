# RFID-Based Access-Control and Patrol Robot

This is a standalone Arduino UNO firmware project for the RFID-based patrol robot described in the project sheet. It lives beside the existing UNO BLE sketch and does not change the Raspberry Pi camera sender or CarView receiver.

## Implemented behavior

1. The two IR modules follow a predefined physical line track.
2. A wide checkpoint stripe is detected when both IR modules are active together.
3. The robot stops at the checkpoint and waits for an MFRC522 RFID card or tag.
4. The firmware reads the tag UID and compares it with the configured authorized UID list.
5. An authorized tag displays ACCESS GRANTED on the I2C LCD and records the checkpoint visit.
6. An unauthorized tag displays ACCESS DENIED, sounds the buzzer, and records the event.
7. If the optional SD module is enabled, each decision is appended to patrol.csv.
8. After the result is shown, the robot moves off the checkpoint marker and continues following the track.
9. The HC-SR04 is checked during movement. When an obstacle is within 20 cm, the motors stop and remain stopped until the path clears.

The program waits at a checkpoint until a tag is presented. This avoids silently skipping a verification point. The allowlist is fail-closed: the default placeholder does not authorize any physical card.

## Components

| Component | Quantity |
| --- | ---: |
| Arduino UNO | 1 |
| MFRC522 RFID reader module | 1 |
| RFID cards/tags | 4–5 |
| IR sensor modules | 2 |
| HC-SR04 ultrasonic sensor | 1 |
| DC gear motors | 2 |
| L298N motor driver | 1 |
| Robot chassis and wheels | 1 set |
| Buzzer | 1 |
| I2C LCD | 1 |
| SD card module | Optional, 1 |
| MicroSD card | Optional, 1 |
| Battery pack | 1 |
| Connecting wires | As required |

## Wiring

### Pins specified in the project sheet

| Device signal | Arduino UNO pin |
| --- | --- |
| Right IR sensor digital output | A0 |
| Left IR sensor digital output | A1 |
| HC-SR04 TRIG | D3 |
| HC-SR04 ECHO | D4 |
| L298N IN1 | D5 |
| L298N IN2 | D6 |
| L298N IN3 | D9 |
| L298N IN4 | D10 |
| Buzzer / error alert | D8 |

The firmware interprets both IR sensors active at the same time as a checkpoint marker. Use a line track with a wider transverse stripe at each checkpoint. The two sensors should be positioned so that the ordinary track line does not activate both at once.

### Additional module pins

| Module | Signal | Arduino UNO pin |
| --- | --- | --- |
| MFRC522 | SDA / SS | D7 |
| MFRC522 | RST | D2 |
| MFRC522 | SCK | D13 |
| MFRC522 | MISO | D12 |
| MFRC522 | MOSI | D11 |
| MFRC522 | 3.3V | 3.3V |
| MFRC522 | GND | GND |
| I2C LCD | SDA | A4 |
| I2C LCD | SCL | A5 |
| I2C LCD | VCC / GND | Supply appropriate to the LCD module |
| Optional SD module | CS | A3 |
| Optional SD module | SCK / MISO / MOSI | D13 / D12 / D11 |

The handwritten D13 and D12 notes are used as the UNO SPI clock and MISO pins. D11 is also required for SPI MOSI. D8 is used for the listed buzzer/error alert. The MFRC522 chip-select is D7 rather than D10 because D10 is already assigned to L298N IN4.

The SD module shares the SPI bus with the MFRC522, but uses its own chip-select pin. Leave SD logging disabled unless the module is installed.

### Power and motor notes

- Power the MFRC522 from 3.3V, not 5V. The UNO's SPI/control outputs are 5V; use a suitable logic-level shifter on the signals going from the UNO to the MFRC522 (SS, SCK, MOSI and RST).
- Connect the grounds of the UNO, sensors, RFID reader, LCD, motor driver and battery supply together.
- Power the DC motors from the motor driver's motor supply and battery pack. Do not power the motors from the UNO 5V pin.
- Fit the L298N ENA and ENB jumpers for the fixed-speed wiring used by this pin map. If the motor directions are reversed, swap the corresponding motor wires or reverse that motor's HIGH/LOW assignments in the firmware.
- Check the voltage requirements of the LCD and SD breakout boards before connecting their VCC pins.

## Configure authorized RFID tags

1. Build and upload the firmware with the default allowlist.
2. Open the PlatformIO serial monitor at 115200 baud.
3. Present each card at the reader. The firmware prints the UID and marks it unauthorized by default.
4. Copy the printed UID into AUTHORIZED_UIDS in src/main.cpp. Use the same uppercase byte-pair format, including spaces.
5. Build and upload again.

For example, replace the placeholder with the actual UID printed for your card:

    const char *AUTHORIZED_UIDS[] = {
      "04 A1 B2 C3 D4",
      "12 34 56 78"
    };

Those example values are formatting examples only; they are not pre-authorized credentials. Do not use a UID copied from someone else's card.

## Build and upload

Install PlatformIO Core:

    python -m pip install --upgrade platformio

From this project directory:

    pio run
    pio run -t upload

To choose a specific serial port:

    pio run -t upload --upload-port COM5

Replace COM5 with the appropriate port on your computer. PlatformIO downloads the Arduino AVR platform and the MFRC522 and LiquidCrystal_I2C libraries listed in platformio.ini.

## Optional SD logging

SD logging is disabled by default. To enable it, change ENABLE_SD_LOGGING from 0 to 1 near the top of src/main.cpp, install the SD module using CS=A3, and rebuild.

The CSV file is named patrol.csv and contains uptime_ms, checkpoint, uid and result columns. The UNO sketch has no real-time clock, so uptime_ms is elapsed time since the latest reset, not a calendar timestamp. Events are also printed to the serial monitor whether or not SD logging is enabled.

## Calibration and test sequence

1. Raise the chassis so the wheels are clear of the floor. Confirm that both motors move forward; correct wiring or motor direction if needed.
2. Adjust the IR sensor potentiometers and set IR_ACTIVE_STATE to LOW or HIGH to match the sensor output on the track.
3. Test the HC-SR04 with an object in front of the robot. It should stop within the configured 20 cm threshold and resume after the path clears.
4. Present an unlisted RFID tag. The LCD should show ACCESS DENIED and the buzzer should sound.
5. Add that card's actual UID to the allowlist, rebuild, and verify ACCESS GRANTED.
6. If SD logging is enabled, check patrol.csv for both authorized and unauthorized events.

## Security limitation

This project uses the MFRC522 card UID comparison described in the project sheet. A card UID can be copied or emulated, so this is suitable as an educational demonstration and basic checkpoint logger, not as a production-grade security or door-lock system. The project sheet does not specify a physical lock actuator; this firmware reports and logs the access decision but does not unlock a gate.
