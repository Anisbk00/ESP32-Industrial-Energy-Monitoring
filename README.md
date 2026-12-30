# ESP32 Industrial Energy Monitoring

I wrote the ESP32 firmware for a five-person project on industrial energy monitoring and predictive maintenance. My part covered sensor integration, MQTT communication and local storage during network outages. This repository contains the firmware. The analytics backend and dashboard were separate parts of the team project.

When Wi-Fi comes back, the ESP32 has two kinds of readings to send. **How can the dashboard tell a fresh measurement from one recorded during the outage?**

## Live readings and offline replay

Every 10 seconds, the ESP32 reads voltage, current, power, energy, frequency and power factor from a PZEM-004T meter, plus temperature and humidity from a DHT22. It publishes the measurements as JSON over MQTT.

```mermaid
flowchart TD
    A[PZEM-004T] --> C[ESP32]
    B[DHT22] --> C
    C -->|Live and replayed readings| D[MQTT broker]
    C -->|Offline or publish failed| E[LittleFS]
    E -->|After reconnection| C
```

When the device detects a lost connection or a publish fails, `saveReadingOffline()` appends one JSON record to `/offline_readings.jsonl`. Once connected, `syncOfflineReadings()` attempts to publish up to 20 saved readings every two seconds.

I added **`"replay": true`** to each republished message so a subscriber can distinguish historical samples from live data. The timestamp comes from `millis()`, so it measures time since boot and resets when the ESP32 restarts.

## Try it without sensors

I added simulation mode to test the MQTT and storage paths with just an ESP32 and a test broker.

1. Open [esp32_littlefs.ino](esp32_littlefs.ino) in Arduino IDE with the ESP32 Arduino core. Install PZEM004Tv30, DHT Sensor Library, PubSubClient and ArduinoJson.
2. Set `SIMULATION_MODE` to `true`, configure your test broker and topic in the sketch, then select the board and port and upload.
3. Open the serial monitor at **115200 baud**. On a device without saved Wi-Fi settings, join the setup access point and open the URL printed in the monitor. The firmware saves Wi-Fi settings in NVS.
4. Subscribe to the topic configured in `MQTT_TOPIC` and confirm that live readings arrive. Interrupt the ESP32’s Wi-Fi connection without powering down the board until you see several `Saved offline` messages.
5. Restore Wi-Fi. Match the `Offline sync` entries in the serial monitor with messages carrying `"replay": true` on the subscriber. Live readings should continue without that flag.

For physical sensors, set `SIMULATION_MODE` back to `false`. The sketch uses UART2 at 9600 baud (RX 16, TX 17) for the PZEM-004T and GPIO 4 for the DHT22.

## Prototype limits

- Storage is finite. The firmware stops appending once the file reaches 200,000 bytes. Periodic cleanup uses a two-hour retention window.
- MQTT uses QoS 0. Readings sent before the device detects a broken connection can be lost.
- The prototype skips TLS certificate verification. Enable broker certificate validation before deployment.

## Related project

In [DriveGuard](https://github.com/Anisbk00/DriveGuard), I use C++17 to replay motor telemetry and test exactly when a drive detects an overcurrent or overtemperature fault.
