# GateX

**An RFID access control and attendance system built with an ESP32: employees check in and out with a card, and the manager gets a Telegram message.**

![Six GateX screens: home, check-in, unknown card, employees, PIN and settings](images/overview.png)

*The screen images are rendered from the drawing code of this firmware on a computer, with sample names. They are not photos of the device.*

## What it does

- **Check-in and check-out:** the first scan checks a person in, the next one checks them out, with sound and a clear screen.
- **Up to 100 employees:** new cards are added on the touchscreen or from Telegram.
- **Live count:** the home screen shows how many people are registered and how many are inside.
- **Telegram alerts:** every scan, unknown card and new employee is sent to your chat.
- **Telegram commands:** list, add and delete employees, check the status or change the PIN from your phone.
- **Cloud logging:** each scan can be sent as JSON to any HTTP or HTTPS endpoint, with an optional token.
- **Setup from a browser:** a page on the device sets the cloud endpoint and the Telegram bot, so no code change is needed.
- **Admin PIN:** the employee list, WiFi and cloud settings are protected by a 4-digit PIN.
- **WiFi on the screen:** remembers 5 networks and reconnects in the background.
- **Local time:** 12 time zones with daylight saving, synced over NTP.

## Screens

| Home | Check-in | Unknown card | Admin PIN |
|---|---|---|---|
| ![Home screen animation](images/home.gif) | ![Check-in screen](images/check-in.png) | ![Access denied screen](images/access-denied.png) | ![PIN screen](images/pin.png) |

| Employees | New card | WiFi manager | Cloud and Telegram |
|---|---|---|---|
| ![Employee list](images/employees.png) | ![Name entry for a new card](images/new-card.png) | ![WiFi manager](images/wifi.png) | ![Cloud and Telegram setup](images/cloud-telegram.png) |

**Setup page in the browser**

![Setup page for the cloud endpoint and Telegram](images/setup-page.png)

## How it works

```mermaid
flowchart LR
    Card[RFID card] --> Reader[MFRC522 reader]
    Reader --> ESP[ESP32]
    Touch[TFT touchscreen] <--> ESP
    ESP --> Buzzer[Buzzer]
    ESP <--> Flash[Employees and settings in SPIFFS]
    ESP <-- HTTPS --> TG[Telegram bot]
    ESP -- JSON --> Cloud[Your endpoint]
    Browser[Setup page] <-- WiFi --> ESP
```

## Hardware

| Module | Used for |
|---|---|
| ESP32 (classic) | Main controller |
| 240x320 SPI TFT with resistive touch | Screen and touch input |
| MFRC522 | Reading RFID cards |
| Buzzer | Sound feedback |

## Wiring

| Signal | ESP32 |
|---|---|
| SPI SCK | GPIO 18 |
| SPI MISO | GPIO 19 |
| SPI MOSI | GPIO 23 |
| MFRC522 SS (SDA) | GPIO 15 |
| MFRC522 RST | GPIO 13 |
| Touch CS | GPIO 21 |
| Touch IRQ | GPIO 22 |
| Buzzer | GPIO 27 |

Power the MFRC522 from **3V3, not 5V**. The CS, DC and RST pins of the screen are set in `User_Setup.h` of the TFT_eSPI library.

## Getting started

1. In the Arduino IDE, install the ESP32 boards package, version **2.x**. The buzzer code uses functions that version 3 removed.
2. Install the libraries `TFT_eSPI`, `MFRC522` and `ArduinoJson` (version **6**).
3. Edit `User_Setup.h` in the TFT_eSPI library for your screen driver and pins.
4. Open `gatex/gatex.ino`, select your ESP32 board and upload it.
5. Touch the four red dots to calibrate the screen.
6. Open **SETTINGS > WiFi Networks** and choose your network. The default PIN is `1234`, so change it under **Change Admin PIN**.
7. Open **SETTINGS > Cloud & Telegram**, press **START** and open the shown address on a phone in the same network.

No WiFi password, bot token or endpoint is stored in this repository. They are entered on the device.

## Telegram commands

| Command | What it does |
|---|---|
| `/status` | Device, network and time status |
| `/list` | Employees and who is inside |
| `/add A1B2C3D4 John Doe` | Add an employee |
| `/del A1B2C3D4` | Delete an employee |
| `/pin 2468` | Change the admin PIN |
| `/cloud`, `/tg` | Cloud and Telegram status |
| `/help` | Show all commands |

Only the saved chat ID can use them.

## An engineering detail

The card reader and the touch controller share one SPI bus, so the code releases the other chip's select line before it talks to either of them. The reader is also restarted every 20 seconds on the home screen, so it recovers by itself if it stops responding.

## Known limits

- Cards are recognised by their UID only, and a UID can be copied. Do not use GateX as the only lock on a door.
- HTTPS certificates are not verified, and settings are stored unencrypted in flash.
- The setup page has no password. It runs only after an admin starts it and closes after 5 minutes.
- Scans made without internet are shown on the screen but are not sent later.
- The on-screen employee list shows the first 7 people. Use `/list` in Telegram for all of them.
- Who is inside is kept in memory, so it resets after a restart.
