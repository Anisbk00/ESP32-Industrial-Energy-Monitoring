# ESP32 industrial energy monitoring

ESP32 firmware for an industrial energy monitoring and predictive maintenance team project. I developed the C++ firmware and integrated the PZEM-004T electrical meter and DHT22 temperature/humidity sensor.

The device publishes readings as JSON over MQTT. When the connection drops, it stores measurements in LittleFS and replays them after reconnection.

```mermaid
flowchart TD
    A[PZEM-004T and DHT22] --> B[ESP32]
    B -->|Connected| C[MQTT broker]
    B -->|Offline| D[LittleFS]
    D -->|Reconnect and replay| C
```

## Firmware

[esp32_littlefs.ino](esp32_littlefs.ino) contains sensor acquisition, MQTT reconnection, offline storage, configuration through an embedded web server and persistent settings using NVS. A simulation mode is available for development without physical sensors.

To build it, use Arduino IDE with the ESP32 Arduino core, PZEM004Tv30, DHT Sensor Library, PubSubClient and ArduinoJson. The ESP32 core supplies LittleFS, Preferences, WebServer and WiFiClientSecure. Configure the board, serial port, Wi-Fi and broker before uploading.

## Checking offline replay

1. Monitor the serial port and subscribe to the configured MQTT topic.
2. With the device publishing, stop the broker for several sampling intervals.
3. Look for `Saved offline` in the serial output.
4. Restart the broker and compare replayed messages with the `Offline sync` logs.

The relevant functions are `saveReadingOffline()` and `syncOfflineReadings()`.

This repository contains the firmware portion of the team project, not the complete analytics backend. The prototype does not enforce TLS certificate verification; enable certificate validation before any production deployment.
