# ESP32 Industrial Energy Monitoring

This project was developed as part of a team of five working on an industrial energy monitoring and predictive maintenance system.

My responsibility was to develop the ESP32 firmware in C++ and integrate the electrical and environmental sensors.

The device collects voltage, current, power, energy consumption, frequency, power factor, temperature and humidity measurements, then publishes them as JSON messages over MQTT.

## How it works

```mermaid
flowchart TD
    A[PZEM-004T] --> B[ESP32]
    C[DHT22] --> B
    B -->|Connected| D[MQTT Broker]
    B -->|Offline| E[LittleFS]
    E -->|Reconnection and replay| D
```

One of the main challenges I worked on was maintaining data collection during network interruptions.

In an industrial monitoring system, losing connectivity should not mean losing the measurements collected during that period.

I implemented a local storage mechanism using LittleFS that allows the ESP32 to continue recording measurements while Wi-Fi or MQTT is unavailable.

Once the connection is restored, the firmware progressively republishes stored measurements. Replayed messages are explicitly marked so that historical data can be distinguished from live readings.

## Firmware

The complete firmware is available in [esp32_littlefs.ino](esp32_littlefs.ino).

The main functionalities include:

- Electrical measurements using the PZEM-004T.
- Temperature and humidity acquisition using the DHT22.
- MQTT communication and automatic reconnection.
- Offline data storage and synchronization using LittleFS.
- Persistent configuration using NVS.
- Device configuration through an embedded web server.
- Sensor simulation mode for development without physical hardware.

I also included a simulation mode so I could develop and test communication and storage behaviour independently of the sensors.

## Testing offline synchronization

To reproduce a communication interruption:

1. Monitor the ESP32 serial output and subscribe to the MQTT topic.
2. Stop the MQTT broker for several sampling intervals.
3. Check that the firmware reports `Saved offline`.
4. Restart the broker.
5. Verify the replayed measurements against the `Offline sync` logs.

The two main functions responsible for this behaviour are `saveReadingOffline()` and `syncOfflineReadings()`.

## Hardware and dependencies

| Component | Purpose |
|---|---|
| ESP32 | Data acquisition and communication |
| PZEM-004T | Electrical measurements |
| DHT22 | Temperature and humidity |
| MQTT | Data transmission |
| LittleFS | Local measurement storage |
| NVS | Persistent device configuration |

The firmware was developed using the Arduino framework for ESP32.

Required libraries:

- PZEM004Tv30
- DHT Sensor Library
- PubSubClient
- ArduinoJson

Configure the board, serial port, Wi-Fi credentials and MQTT broker before uploading the firmware.

## Related project

Working on industrial telemetry and electrical measurements led me to explore how embedded software can respond to abnormal operating conditions.

I developed [DriveGuard](https://github.com/Anisbk00/DriveGuard), an independent C++17 project focused on motor drive simulation, fault detection, multithreaded telemetry processing and automated software validation.

---

This repository contains my firmware contribution to the larger team project. The predictive maintenance backend and monitoring dashboard are maintained separately.

The current prototype does not enforce TLS certificate verification. Certificate validation should be enabled before production deployment.
