# ESP32 Industrial Energy Monitoring System

## Overview

An embedded energy monitoring system developed in C++ using the ESP32 and Arduino framework. The system collects electrical and environmental measurements, transmits data through MQTT, and ensures data continuity during network interruptions using local flash storage.

## Features

- Real-time electrical measurements using PZEM-004T.
- Temperature and humidity monitoring using DHT22.
- MQTT communication and JSON serialization.
- Offline data buffering using LittleFS.
- Automatic reconnection and batch data synchronization.
- Persistent configuration using NVS.
- Embedded web server for device configuration.
- Sensor simulation mode for development and testing.
- Non-blocking periodic execution using `millis()`.

## Technologies

| Category | Technologies |
|---|---|
| Programming language | C++ |
| Microcontroller | ESP32 |
| Framework | Arduino |
| Sensors | PZEM-004T, DHT22 |
| Communication | UART, Wi-Fi, MQTT |
| Storage | LittleFS, NVS |
| Data format | JSON |

## C++ Implementation

The firmware applies several C++ programming concepts:

- Pointers and references.
- Object-oriented library interfaces.
- Template-based JSON data structures.
- Callback functions.
- Modular function design.
- State management.
- Communication error handling and recovery.
- Hardware and software integration.

## System Architecture

The ESP32 acquires measurements from the electrical and environmental sensors, processes the collected data, and publishes JSON messages to an MQTT broker.

When network connectivity is unavailable, measurements are stored locally in the ESP32 flash memory. Once the connection is restored, buffered measurements are retransmitted.

## Dependencies

- ESP32 Arduino Core
- PZEM004Tv30
- DHT Sensor Library
- PubSubClient
- ArduinoJson
- LittleFS
- Preferences
- WebServer
- WiFiClientSecure

## Getting Started

1. Clone this repository.
2. Open `esp32_littlefs.ino` in Arduino IDE.
3. Install the required libraries.
4. Configure the ESP32 board and serial port.
5. Configure the Wi-Fi and MQTT parameters.
6. Compile and upload the firmware.

## Technical Challenges

- Maintaining data continuity during network interruptions.
- Managing persistent storage within embedded hardware constraints.
- Handling sensor acquisition and communication failures.
- Coordinating periodic measurements and network operations without unnecessary blocking.

## Security Considerations

The current prototype does not enforce TLS certificate verification. Certificate validation should be enabled before production deployment.

## Author

**Anis BEN KHALIFA**

Engineering Student — Embedded Systems
