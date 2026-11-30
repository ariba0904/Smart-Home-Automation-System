<div align="center">

# 🏠 IoT-Based Smart Home Automation and Protection Using ESP32

**An ESP32-powered prototype for RFID door access, fire detection, environmental monitoring, and browser-based home control.**

![Platform](https://img.shields.io/badge/Platform-ESP32-00979D?logo=espressif)
![Language](https://img.shields.io/badge/Language-C%2B%2B-00599C?logo=cplusplus)
![IDE](https://img.shields.io/badge/IDE-Arduino%20IDE-00979D?logo=arduino)
![Project](https://img.shields.io/badge/Project-IoT%20%7C%20Embedded%20Systems-blue)

</div>

<p align="center">
  <img src="images/smart-home-prototype-demo.jpg" alt="Smart Home prototype with ESP32, sensors and web dashboard" width="85%">
</p>

## Overview

This project integrates access control, fire detection, and room-condition monitoring into one **ESP32 DevKit V1** smart-home prototype. Users can interact with the system through RFID cards, local hardware feedback (OLED, LEDs and buzzer), and a web dashboard hosted by the ESP32.

The ESP32 creates its own Wi-Fi access point, so the dashboard can be opened locally without an internet connection. It can also optionally connect to an existing Wi-Fi router.

## Features

- **RFID door access:** Reads RC522 card UIDs and checks them against an authorized-card list.
- **Servo-operated door:** Opens the prototype door for a configured period after valid RFID access or an authenticated web command.
- **Fire detection:** A flame sensor triggers a blinking red LED, buzzer alarm, OLED warning and dashboard alert.
- **Environment monitoring:** DHT22 readings provide temperature and relative humidity.
- **OLED feedback:** Displays system status, access results, sensor readings and fire warnings.
- **Web dashboard:** Displays live temperature, humidity, door state, fire state and recent card activity.
- **Remote door command:** The dashboard provides a PIN-protected “Open door” action.
- **Non-blocking control:** Uses `millis()`-based timing so the web server, sensors, alerts and access logic can operate together.

## Hardware Components

| Component | Purpose |
|---|---|
| ESP32 DevKit V1 | Main controller, Wi-Fi and web server |
| MFRC522 RFID reader + card/tag | Door access identification |
| SG90 servo motor | Opens/closes the model door |
| Flame sensor (digital output) | Flame detection |
| DHT22 | Temperature and humidity measurement |
| 1.3-inch OLED (I²C) | Local status and sensor display |
| Buzzer | Access feedback and fire alarm |
| Red and green LEDs | Denied/granted access and fire indication |
| Breadboard, jumper wires, 220 Ω resistors | Prototype wiring |

## System Photos

<p align="center">
  <img src="images/esp32-breadboard-overview.jpg" alt="ESP32 breadboard prototype overview" width="48%">
  <img src="images/rfid-module-setup.jpg" alt="RFID module connected to the ESP32 prototype" width="48%">
</p>
<p align="center">
  <img src="images/esp32-wiring-leds-oled.jpg" alt="ESP32 wiring, LEDs, buzzer and OLED" width="48%">
  <img src="images/full-system-dashboard.jpg" alt="Phone dashboard and smart home prototype" width="48%">
</p>
<p align="center">
  <img src="images/pic.jpg" alt="Smart Home Automation System" width="48%">
</p>

## Circuit Diagram

The circuit diagram below is based on the project's supplied wiring plan.

<p align="center">
  <img src="hardware/circuit-diagram.png" alt="ESP32 smart home circuit diagram" width="100%">
</p>

### Pin Connections

| Module | Signal | ESP32 GPIO |
|---|---|---:|
| RC522 | SDA / SS | 16 |
| RC522 | SCK | 18 |
| RC522 | MOSI | 23 |
| RC522 | MISO | 19 |
| RC522 | RST | 17 |
| OLED | SDA | 21 |
| OLED | SCL | 22 |
| SG90 servo | Signal | 25 |
| Buzzer | Positive | 26 |
| Flame sensor | D0 | 27 |
| Red LED | Anode through 220 Ω | 14 |
| Green LED | Anode through 220 Ω | 33 |
| DHT22 | Data | 32 |

**Power connections:** RC522, OLED, flame sensor and DHT22 use 3.3 V and GND as specified in the wiring plan. The SG90 servo is shown connected to the 5 V/VIN supply and GND. Ensure the supply can provide sufficient current and that all grounds are common.

## Software and Libraries

- Arduino IDE with the ESP32 board package
- Board selection: **ESP32 Dev Module**
- `MFRC522`
- `ESP32Servo`
- `U8g2`
- `DHT sensor library`
- `Adafruit Unified Sensor`
- Built-in ESP32 / Arduino libraries: `Wire`, `SPI`, `WiFi`, `WebServer`


## Public Dashboard Demo (GitHub Pages)

**Live demo:** https://ariba0904.github.io/Smart-Home-Automation-System/

The public website is a read-only preview of the dashboard interface and displays simulated sample sensor values. It does **not** connect to the physical ESP32 and its door button does not operate the hardware.

- Dashboard source: `web-dashboard/index.html`
- The hardware-connected dashboard is served by the ESP32 locally at `http://192.168.4.1` when your device is connected to the ESP32 access point.
- One GitHub Actions workflow deploys only the `web-dashboard` folder: `.github/workflows/pages.yml`.
- In **Settings → Pages**, set **Build and deployment → Source** to **GitHub Actions**.
- Do not add a second Pages deployment workflow (for example, a separate `static.yml`); duplicate workflows can conflict or cancel each other. Keep only `pages.yml`.

The demo data is intentionally simulated so the public page can be viewed without exposing the ESP32 to the internet.

## Getting Started

### 1. Open the firmware

Open `firmware/ESP32_Based_SmartHome.ino` in Arduino IDE.

### 2. Install the required libraries

In Arduino IDE, open **Library Manager** and install the libraries listed in the Software and Libraries section.

### 3. Configure your credentials

Before uploading, edit the configuration section in the sketch:

- Add your own RFID card UID(s) to `AUTHORIZED_UIDS`.
- Set a private ESP32 access-point password in `AP_PASS` (at least 8 characters).
- Set a private dashboard PIN in `WEB_PIN`.
- If you want the ESP32 to join your router, enter its Wi-Fi name and password in `WIFI_SSID` and `WIFI_PASS`. Leave both empty to use the ESP32 access point only.

**Do not commit real Wi-Fi passwords, access PINs or personal card UIDs to a public repository.** The repository copy uses placeholders/defaults rather than the credentials from the original local sketch.

### 4. Select the board and upload

1. Connect the ESP32 to your computer using USB.
2. Select **ESP32 Dev Module** and the correct COM port.
3. Upload the sketch.
4. Open Serial Monitor at **115200 baud**.

### 5. Open the dashboard

1. Connect a phone or laptop to the ESP32 network named `SmartHome-ESP32`.
2. Enter the password configured in `AP_PASS`.
3. Open `http://192.168.4.1` in a browser.
4. If router credentials have been configured, the dashboard can also be opened using the ESP32's local network IP printed by the firmware.

The dashboard is served by the ESP32 itself and does not require an external web server.

## How It Works

### RFID access

- The RC522 reads a card UID.
- The firmware compares it with the authorized UID list.
- An authorized card opens the servo door, gives a buzzer beep, blinks the green LED and records an allowed event.
- An unknown card keeps the door closed, gives two beeps, blinks the red LED and records a denied event.

### Fire detection

- The firmware checks the flame sensor's digital output.
- When flame is detected, the red LED and buzzer blink, and the OLED and dashboard show a fire warning.
- The fire alarm takes priority over normal card-result buzzer and red-LED feedback.

### Temperature and humidity

- The DHT22 is read periodically.
- Valid readings are displayed on the OLED and web dashboard.

### Web dashboard and remote door control

- The browser periodically requests live data from the ESP32.
- The dashboard displays temperature, humidity, door state, fire state and recent access events.
- The remote door command requires the configured PIN. The firmware locks remote control temporarily after repeated incorrect PIN attempts.

## Demonstration

A project demonstration video is included at [`images/smart-home-demo.mp4`](images/smart-home-demo.mp4).

## Repository Structure

```text
Smart-Home-Automation-System/
├── README.md
├── .gitignore
├── .github/
│   └── workflows/
│       └── pages.yml
├── web-dashboard/
│   └── index.html
├── firmware/
│   └── ESP32_Based_SmartHome.ino
├── hardware/
│   └── circuit-diagram.png
├── images/
│   ├── esp32-breadboard-overview.jpg
│   ├── rfid-module-setup.jpg
│   ├── esp32-wiring-leds-oled.jpg
│   ├── full-system-dashboard.jpg
│   ├── smart-home-prototype-demo.jpg
│   └── smart-home-demo.mp4
└── docs/
    └── project-working-procedure.pdf
```

## Known Limitations and Future Improvements

- The authorized RFID card list is stored in firmware and must be changed by editing and uploading the sketch.
- Access-event history is held in RAM and is cleared when the ESP32 restarts.
- The dashboard is intended for local-network use; remote access over the public internet is not implemented.
- The web interface uses HTTP, and the dashboard PIN is not protected by HTTPS encryption. This prototype should not be exposed directly to the public internet.
- Smoke/gas sensing and notification services could be added in a future version.

## Important Implementation Note

The supplied working-procedure document describes a **4-second** door-open interval, while the uploaded firmware currently sets `DOOR_OPEN_TIME_MS` to **5000 ms (5 seconds)**. The firmware value is the one that takes effect unless you change it.

## Team / Academic Context

Developed as an IoT and embedded-systems academic project for the course **Microprocessors, Microcontrollers and Embedded Systems Lab**, Department of Computer Science and Engineering.

The original working-procedure PDF is included with the group-member roster redacted from its cover page to avoid publishing student IDs in a public repository.

---

<div align="center">

**Built with ESP32 • Arduino • RFID • Sensors • Embedded C++**

</div>
