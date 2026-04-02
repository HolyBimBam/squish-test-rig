# CLAUDE.md - Project Context

## Project Overview
Squish Test Rig - Compression testing system for material samples using ESP32-S3 and HX711 load cell ADC.

## Hardware
- **MCU**: ESP32-S3 (4MB flash, 2MB PSRAM)
- **Load Cell ADC**: HX711 via MikroE Load Cell Click board
- **Load Cell**: DYMH-103 (5-wire: Red=EX+, Black=GND, Green=SA+, White=SA-, Yellow=shield)

## Pin Configuration
| Function | GPIO |
|----------|------|
| HX711 D0 (data) | 5 |
| HX711 CLK (clock) | 4 |
| Status LED | 2 |

## Build Commands
```bash
cd firmware

# Build
pio run -e esp32s3

# Upload firmware
pio run -e esp32s3 -t upload

# Upload web files (LittleFS)
pio run -e esp32s3 -t uploadfs
```

## WiFi Configuration
- **Station mode**: Connects to "FW Studio" (password: "Kupferfabrik")
- **AP fallback**: Creates "SquishRig" network (password: "testrig123")
- **mDNS**: http://squishrig.local

## Key Files
- `firmware/src/main.cpp` - Main firmware with HX711, WiFi, web server
- `firmware/data/index.html` - Dashboard with live force chart
- `firmware/data/settings.html` - Calibration page
- `firmware/platformio.ini` - Build configuration

## Current Issues
- HX711 readings need verification - check wiring if values don't change

## Load Cell Wiring (DYMH-103 to Load Cell Click)
| DYMH-103 | Load Cell Click |
|----------|-----------------|
| Red | EX+ |
| Black | GND |
| Green | SA+ |
| White | SA- |
| Yellow | Leave unconnected |
