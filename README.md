# Squish Test Rig

Compression testing system for material samples using ESP32-S3 and HX711 load cell ADC.

## Hardware

- **ESP32-S3** (4MB flash variant)
- **MikroE Load Cell Click** (HX711-based)
- **DYMH-103** Load Cell (or similar strain gauge type)

### Wiring

**Load Cell Click to ESP32-S3:**

| Load Cell Click | ESP32-S3 |
|-----------------|----------|
| VCC | 3.3V |
| GND | GND |
| D0 | GPIO5 |
| CLK | GPIO4 |

**DYMH-103 to Load Cell Click:**

| DYMH-103 Wire | Load Cell Click |
|---------------|-----------------|
| Red | EX+ |
| Black | GND |
| Green | SA+ |
| White | SA- |
| Yellow | Leave unconnected |

## Features

- Real-time force measurement via web interface
- Auto-connects to WiFi or creates access point
- Tare and calibration from web UI
- Data logging with CSV export
- Test history saved to flash

## Quick Start

1. **Install PlatformIO**

2. **Build & Upload Firmware**
   ```bash
   cd firmware
   pio run -e esp32s3 -t upload
   ```

3. **Upload Web Files**
   ```bash
   pio run -e esp32s3 -t uploadfs
   ```

4. **Connect**
   - If your WiFi is "FW Studio": http://squishrig.local
   - Otherwise connect to AP "SquishRig" (password: testrig123)
   - Navigate to http://192.168.4.1

## Calibration

1. Open Settings page
2. Remove all load from cell
3. Click "Tare"
4. Apply known force (e.g., hang 1kg weight = 9.81N)
5. Enter force value and click "Calibrate"

## API Endpoints

| Endpoint | Method | Description |
|----------|--------|-------------|
| `/api/status` | GET | Current state and force reading |
| `/api/start` | POST | Start test (param: `sample`) |
| `/api/stop` | POST | Stop test and save data |
| `/api/pause` | POST | Pause test |
| `/api/resume` | POST | Resume paused test |
| `/api/data` | GET | Get test data points |
| `/api/data/csv` | GET | Download test as CSV |
| `/api/load-cell/tare` | POST | Zero the load cell |
| `/api/load-cell/calibrate` | POST | Calibrate (param: `force`) |
| `/api/logs` | GET | List saved tests |
| `/api/logs/download` | GET | Download log file |
| `/api/logs/delete` | DELETE | Delete log file |
| `/api/settings` | GET | Device settings |
| `/api/reboot` | POST | Reboot device |

## Project Structure

```
squish-test-rig/
├── firmware/
│   ├── src/
│   │   └── main.cpp       # Main firmware
│   ├── data/
│   │   ├── index.html     # Dashboard
│   │   └── settings.html  # Calibration page
│   └── platformio.ini     # Build config
└── README.md
```
