# Mini Flipper - Universal IR Remote (ESP32)

Turn a cheap ESP32 + an IR LED into a universal TV / projector / set-top-box remote,
controlled from your phone. No app install needed - the phone app is served by the ESP32 itself.

## Features

- **Universal IR remote for your phone** - 189 brands (TV, projector, set-top box), every button
- **Learns from any remote** - point a remote at the IR receiver, save its code into one of 12 buttons per profile
- **AUTO brand finder** - sends each brand's Power / Ch+ code in a loop until your device reacts
- **3 profiles** - TV, Projector, Set Top Box, each with 12 learned buttons stored in flash
- **433 MHz record / replay** (optional module) - for old fixed-code gate/doorbell remotes
- **Wi-Fi network scanner** and **motion sensor** input (optional)

## Hardware

| Part | ESP32 pin |
|---|---|
| IR LED (through 100-220 ohm resistor) | GPIO 4 |
| IR receiver (OUT) | GPIO 15 |
| 433 MHz receiver DATA | GPIO 27 |
| 433 MHz transmitter DATA | GPIO 26 |
| IR proximity sensor OUT | GPIO 13 |

Optional range booster: BC548 transistor - `VIN -> IR LED -> 110 ohm -> Collector`, `GPIO4 -> 220 ohm -> Base`, `Emitter -> GND`.

## Build and flash

Requirements: Arduino IDE or arduino-cli, ESP32 core 3.x, libraries `IRremote` (by Armin Joachimsmeyer).

```
arduino-cli compile --fqbn esp32:esp32:esp32 miniflipper
arduino-cli upload  -p <COM_PORT> --fqbn esp32:esp32:esp32 miniflipper
```

The phone app must be flashed to the filesystem (1.5 MB SPIFFS/LittleFS partition at 0x290000):

```
mklittlefs -c miniflipper/data -b 4096 -p 256 -s 0x160000 app-fs.bin
esptool --chip esp32 --port <COM_PORT> write_flash 0x290000 app-fs.bin
```

## Usage

1. Power the ESP32, connect your phone to Wi-Fi `MiniFlipper`
2. Open `http://192.168.4.1/app` - the remote app
3. Or `http://192.168.4.1` - learn / save / AUTO brand finder tools
4. Pick a brand, point the IR LED at your device, press buttons

## Project layout

```
miniflipper/
  miniflipper.ino        firmware
  ircodes.h              generated: Power / Ch+ codes per brand
  data/app.html          generated: the phone app (served at /app)
remote-app/
  template.html          app source (UI)
  db.json                generated: full button database
  MiniFlipperRemote.html standalone build (works offline from phone storage)
tools/
  extract-ir.ps1         build ircodes.h from Flipper-IRDB
  extract-app-db.ps1     build db.json from Flipper-IRDB
```

## Rebuilding the code database

```
git clone https://github.com/Lucaslhm/Flipper-IRDB
powershell tools/extract-ir.ps1     -Root Flipper-IRDB -OutFile miniflipper/ircodes.h
powershell tools/extract-app-db.ps1 -Root Flipper-IRDB -OutFile remote-app/db.json
# then merge db.json into template.html (replace __DB__) -> data/app.html
```

## Credits

- IR code data: [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) (CC0-1.0)
- IR library: [IRremote](https://github.com/Arduino-IRremote/Arduino-IRremote) by Armin Joachimsmeyer
