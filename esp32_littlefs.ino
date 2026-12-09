#include <WiFi.h>
#include <WebServer.h>           
#include <ArduinoJson.h>
#include <Preferences.h>
#include <PZEM004Tv30.h>
#include <DHT.h>
#include <PubSubClient.h>
#include <LittleFS.h>
#include <WiFiClientSecure.h>

//  DECLARATIONS 
void saveConfigToPrefs();
void loadConfigFromPrefs();
void clearPrefs();
bool readPZEMData(float &voltage, float &current, float &power, float &energy, float &frequency, float &pf);
void readDHTData(float &temperature, float &humidity);
void sendToMQTT(float voltage, float current, float power, float energy, float frequency, float pf, float temperature, float humidity);
bool mqttReconnect();
void mqttCallback(char* topic, byte* payload, unsigned int length);
bool initLittleFS();
bool hasOfflineReadings();
void saveReadingOffline(float voltage, float current, float power, float energy, float frequency, float pf, float temperature, float humidity);
void cleanOldReadings();
int getOfflineReadingsCount();
bool syncOfflineReadings();
void handleConfig();
void handleReset();
void handleStatus();
void handleRoot();
void setupAPMode();
void setupNormalMode();
void registerRoutes(bool setupMode);

//  PZEM-004T CONFIGURATION 
PZEM004Tv30 pzem(Serial2, 16, 17);

//  DHT22 CONFIGURATION 
#define DHT_PIN  4
#define DHT_TYPE DHT22
DHT dht(DHT_PIN, DHT_TYPE);

//  SIMULATION MODE 
// true = generated readings, no sensors needed
#define SIMULATION_MODE false

#if SIMULATION_MODE
  static float sim_voltage   = 220.0f;
  static float sim_current   = 2.5f;
  static float sim_power     = 550.0f;
  static float sim_energy    = 0.0f;
  static float sim_frequency = 50.0f;
  static float sim_pf        = 0.90f;
  static float sim_temperature = 25.0f;
  static float sim_humidity    = 50.0f;
#endif

//  CONFIGURATION 
const char* DEVICE_UUID = "DEV-001-ABC";
const char* AP_SSID     = "IoT-CONFIG-DEV001";
const char* AP_PASSWORD = "**********";

//  MQTT CONFIGURATION - HiveMQ Cloud 
const char* MQTT_SERVER = "*************.s1.eu.hivemq.cloud";
const int   MQTT_PORT = 8883;
const char* MQTT_USER = "**********";
const char* MQTT_PASS = "**********";
const char* MQTT_TOPIC = "devices/DEV-001-ABC/readings";
const char* MQTT_STATUS_TOPIC = "devices/DEV-001-ABC/status";
const bool USE_TLS = true;

//  OFFLINE STORAGE CONFIG 
#define MAX_OFFLINE_DURATION_MS (2 * 60 * 60 * 1000)  // 2 hours
#define READINGS_FILE "/offline_readings.jsonl"
#define SYNC_BATCH_SIZE 20        // each sync rewrites the file once,bigger batches = less flash wear
#define MAX_OFFLINE_BYTES 200000  // ~200 KB

//  PREFERENCES 
Preferences prefs;
#define PREFS_NAMESPACE "iot_config"

//  VARIABLES 
String wifi_ssid = "";
String wifi_password = "";
bool configured = false;
unsigned long lastSend = 0;
const unsigned long SEND_INTERVAL = 10000;  // 10 s

//  MQTT & NETWORK 
WiFiClientSecure espClientSecure;
WiFiClient espClient;
PubSubClient mqttClient(USE_TLS ? (Client&)espClientSecure : (Client&)espClient);
unsigned long lastReconnectAttempt = 0;

//OFFLINE SYNC
unsigned long lastSyncAttempt = 0;
const unsigned long SYNC_INTERVAL = 2000;
const unsigned long WIFI_RETRY_MS = 10000;
const unsigned long CLEANUP_INTERVAL = 300000;  // 5 min
#define RESET_BUTTON_PIN 0      // BOOT button
#define RESET_HOLD_MS    3000

//WEB SERVER
WebServer server(80);

// LITTLEFS FUNCTIONS
bool initLittleFS() {
  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS error!");
    return false;
  }
  Serial.println("LittleFS initialized");

  Serial.println("Space: " + String(LittleFS.totalBytes()) + " bytes total");
  Serial.println("Used: " + String(LittleFS.usedBytes()) + " bytes");
  return true;
}

void saveReadingOffline(float voltage, float current, float power, float energy, float frequency, float pf,float temperature, float humidity) {
  File file = LittleFS.open(READINGS_FILE, FILE_APPEND);
  if (!file) {
    Serial.println("Cannot open offline file");
    return;
  }
  // full flash would also break the rename used by sync and cleanup
  if (file.size() >= MAX_OFFLINE_BYTES) {
    file.close();
    Serial.println("Offline storage full - reading not saved");
    return;
  }

  // same keys as the live message, so the receiver parses both the same way
  StaticJsonDocument<512> doc;
  doc["device"] = DEVICE_UUID;
  doc["voltage"] = round(voltage * 10) / 10.0;
  doc["current"] = round(current * 100) / 100.0;
  doc["power"] = round(power * 10) / 10.0;
  doc["energy"] = round(energy * 100) / 100.0;
  doc["frequency"] = round(frequency * 10) / 10.0;
  doc["powerFactor"] = round(pf * 100) / 100.0;
  if (!isnan(temperature)) doc["temperature"] = round(temperature * 10) / 10.0;
  if (!isnan(humidity))    doc["humidity"] = round(humidity * 10) / 10.0;
  doc["timestamp"] = millis();

  String line;
  serializeJson(doc, line);
  file.println(line);
  file.close();

  Serial.println("Saved offline (" + String(LittleFS.usedBytes()) + " bytes)");
}

void cleanOldReadings() {
  File file = LittleFS.open(READINGS_FILE, FILE_READ);
  if (!file) return;

  File tempFile = LittleFS.open("/temp.jsonl", FILE_WRITE);
  if (!tempFile) {
    file.close();
    return;
  }

  unsigned long currentTime = millis();
  int kept = 0, removed = 0;

  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) continue;

    StaticJsonDocument<512> doc;
    DeserializationError error = deserializeJson(doc, line);
    
    if (!error) {
      unsigned long timestamp = doc["timestamp"];
      // timestamp > now: saved before a reboot (millis() restarted), keep it
      if (timestamp > currentTime || currentTime - timestamp < MAX_OFFLINE_DURATION_MS) {
        tempFile.println(line);
        kept++;
      } else {
        removed++;
      }
    }
  }

  file.close();
  tempFile.close();

  // rename replaces the old file in one step, so a power cut can't leave us without a file
  if (!LittleFS.rename("/temp.jsonl", READINGS_FILE)) {
    Serial.println("Cleanup: rename failed");
  }

  if (removed > 0) {
    Serial.println("Removed " + String(removed) + " old readings (kept " + String(kept) + ")");
  }
}

// only checks the file size, much faster than reading every line
bool hasOfflineReadings() {
  if (!LittleFS.exists(READINGS_FILE)) return false;
  File file = LittleFS.open(READINGS_FILE, FILE_READ);
  if (!file) return false;
  bool notEmpty = file.size() > 0;
  file.close();
  return notEmpty;
}

int getOfflineReadingsCount() {
  File file = LittleFS.open(READINGS_FILE, FILE_READ);
  if (!file) return 0;

  int count = 0;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    if (line.length() > 0) count++;
  }
  file.close();
  return count;
}

bool syncOfflineReadings() {
  if (!mqttClient.connected()) return false;

  File file = LittleFS.open(READINGS_FILE, FILE_READ);
  if (!file) return true;

  File tempFile = LittleFS.open("/temp.jsonl", FILE_WRITE);
  if (!tempFile) {
    file.close();
    return false;
  }

  int synced = 0;
  int remaining = 0;
  bool success = true;

  while (file.available() && synced < SYNC_BATCH_SIZE) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) continue;

    // marked as replay and not retained: an old reading must not look like the latest value
    String replayed = "{\"replay\":true," + line.substring(1);
    bool sent = mqttClient.publish(MQTT_TOPIC, replayed.c_str(), false);
    
    if (sent) {
      synced++;
      Serial.println("Offline sync [" + String(synced) + "]");
    } else {
      tempFile.println(line);
      remaining++;
      success = false;
      break;  // link is probably down, retry the rest later
    }
  }

  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.length() > 0) {
      tempFile.println(line);
      remaining++;
    }
  }

  file.close();
  tempFile.close();

  if (remaining > 0) {
    if (!LittleFS.rename("/temp.jsonl", READINGS_FILE)) {
      Serial.println("Sync: rename failed");
    }
    Serial.println(String(remaining) + " readings left to sync");
  } else {
    LittleFS.remove(READINGS_FILE);
    LittleFS.remove("/temp.jsonl");
    Serial.println("All offline readings synced!");
  }

  return success && remaining == 0;
}

//  MQTT FUNCTIONS 
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  Serial.print("Message received [");
  Serial.print(topic);
  Serial.print("]: ");
  for (unsigned int i = 0; i < length; i++) {
    Serial.print((char)payload[i]);
  }
  Serial.println();
}

bool mqttReconnect() {
  if (WiFi.status() != WL_CONNECTED) return false;

  Serial.print("MQTT connection " + String(MQTT_SERVER) + "...");
  
  if (USE_TLS) {
    espClientSecure.setInsecure();  // TODO: setCACert
    espClientSecure.setHandshakeTimeout(5);  // router up but no internet: don't block the loop too long
  }
  
  String clientId = "ESP32_" + String(DEVICE_UUID) + "_" + String(random(0xffff), HEX);
  // last will: the broker publishes "offline" by itself if the ESP32 disappears
  String willMessage = "{\"device\":\"" + String(DEVICE_UUID) + "\",\"status\":\"offline\"}";
  bool connected = mqttClient.connect(clientId.c_str(), MQTT_USER, MQTT_PASS,MQTT_STATUS_TOPIC, 1, true, willMessage.c_str());

  if (connected) {
    Serial.println(" connected");
    
    StaticJsonDocument<128> statusDoc;
    statusDoc["device"] = DEVICE_UUID;
    statusDoc["status"] = "online";
    statusDoc["ip"] = WiFi.localIP().toString();
    statusDoc["broker"] = USE_TLS ? "HiveMQ Cloud (TLS)" : "MQTT";
    
    String statusPayload;
    serializeJson(statusDoc, statusPayload);
    mqttClient.publish(MQTT_STATUS_TOPIC, statusPayload.c_str(), true);

    return true;
  } else {
    Serial.println(" failed, rc=" + String(mqttClient.state()));
    Serial.println("   MQTT states: -4=timeout, -3=connection lost, -2=failed, -1=disconnected");
    Serial.println("   0=connected, 1=bad protocol, 2=rejected, 3=unavailable, 4=bad credentials, 5=unauthorized");
    return false;
  }
}

void sendToMQTT(float voltage, float current, float power, float energy, float frequency, float pf,float temperature, float humidity) {
  
  StaticJsonDocument<512> doc;
  doc["device"] = DEVICE_UUID;
  doc["voltage"] = round(voltage * 10) / 10.0;
  doc["current"] = round(current * 100) / 100.0;
  doc["power"] = round(power * 10) / 10.0;
  doc["energy"] = round(energy * 100) / 100.0;
  doc["frequency"] = round(frequency * 10) / 10.0;
  doc["powerFactor"] = round(pf * 100) / 100.0;
  if (!isnan(temperature)) doc["temperature"] = round(temperature * 10) / 10.0;
  if (!isnan(humidity))    doc["humidity"] = round(humidity * 10) / 10.0;
  doc["timestamp"] = millis();

  String payload;
  serializeJson(doc, payload);

  if (WiFi.status() == WL_CONNECTED && mqttClient.connected()) {
    bool success = mqttClient.publish(MQTT_TOPIC, payload.c_str(), false);  // QoS 0
    
    if (success) {
      Serial.println("Sent to MQTT");
    } else {
      Serial.println("MQTT publish failed");
      saveReadingOffline(voltage, current, power, energy, frequency, pf, temperature, humidity);
    }
  } else {
    Serial.println("WiFi or MQTT down - saving offline");
    saveReadingOffline(voltage, current, power, energy, frequency, pf, temperature, humidity);
  }
}

//  PZEM FUNCTIONS 
bool readPZEMData(float &voltage, float &current, float &power, float &energy, float &frequency, float &pf) {

#if SIMULATION_MODE
  auto frand = [](float lo, float hi) -> float {
    return lo + ((float)random(0, 10000) / 10000.0f) * (hi - lo);
  };

  sim_voltage   = constrain(sim_voltage   + frand(-0.5f,  0.5f), 215.0f, 235.0f);
  sim_current   = constrain(sim_current   + frand(-0.05f, 0.05f), 0.5f,  10.0f);
  sim_power     = sim_voltage * sim_current * sim_pf;
  sim_energy   += sim_power * (SEND_INTERVAL / 1000.0f) / 3600000.0f;  // W over 10 s -> kWh
  sim_frequency = constrain(sim_frequency + frand(-0.02f, 0.02f), 49.5f, 50.5f);
  sim_pf        = constrain(sim_pf        + frand(-0.005f,0.005f), 0.75f,  1.0f);

  voltage   = sim_voltage;
  current   = sim_current;
  power     = sim_power;
  energy    = sim_energy;
  frequency = sim_frequency;
  pf        = sim_pf;

  Serial.println("[SIM] Simulated data generated");
  return true;

#else
  voltage = pzem.voltage();
  current = pzem.current();
  power = pzem.power();
  energy = pzem.energy();
  frequency = pzem.frequency();
  pf = pzem.pf();

  if (isnan(voltage)) {
    Serial.println("PZEM-004T read error!");
    Serial.println("   Check the wiring:");
    Serial.println("   PZEM TX -> ESP32 RX2 (GPIO16)");
    Serial.println("   PZEM RX -> ESP32 TX2 (GPIO17)");
    Serial.println("   PZEM VCC -> 5V");
    Serial.println("   PZEM GND -> GND");
    return false;
  }

  return true;
#endif
}

//  DHT22 FUNCTIONS 
void readDHTData(float &temperature, float &humidity) {
#if SIMULATION_MODE
  temperature = sim_temperature = constrain(sim_temperature + ((float)random(-10, 11) / 100.0f), 15.0f, 40.0f);
  humidity    = sim_humidity    = constrain(sim_humidity    + ((float)random(-20, 21) / 100.0f), 20.0f, 90.0f);
#else
  temperature = dht.readTemperature();
  humidity    = dht.readHumidity();
  if (isnan(temperature) || isnan(humidity)) {
    // energy readings are still sent, only the DHT22 fields are missing
    Serial.println("DHT22 read error! Check the wiring (DATA -> GPIO" + String(DHT_PIN) + ")");
  }
#endif
}

//  PREFERENCES FUNCTIONS 
void saveConfigToPrefs() {
  prefs.begin(PREFS_NAMESPACE, false);
  prefs.putBool("configured", true);
  prefs.putString("ssid", wifi_ssid);
  prefs.putString("password", wifi_password);
  prefs.end();
  Serial.println("\nConfig saved!");
}

void loadConfigFromPrefs() {
  prefs.begin(PREFS_NAMESPACE, true);
  if (prefs.getBool("configured", false)) {
    configured = true;
    wifi_ssid = prefs.getString("ssid", "");
    wifi_password = prefs.getString("password", "");
    prefs.end();
    Serial.println("Config loaded: " + wifi_ssid);
  } else {
    prefs.end();
    Serial.println("No config, AP mode");
  }
}

void clearPrefs() {
  prefs.begin(PREFS_NAMESPACE, false);
  prefs.clear();
  prefs.end();
  Serial.println("Config erased");
}

//  WEB API 
void handleConfig() {
  if (server.method() != HTTP_POST) {
    server.send(405, "application/json", "{\"error\":\"Method not allowed\"}");
    return;
  }

  StaticJsonDocument<512> doc;
  DeserializationError error = deserializeJson(doc, server.arg("plain"));

  if (error) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }

  wifi_ssid = doc["ssid"] | "";
  wifi_password = doc["password"] | "";

  if (wifi_ssid.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"Missing SSID\"}");
    return;
  }

  saveConfigToPrefs();
  server.send(200, "application/json", "{\"status\":\"ok\"}");

  Serial.println("\nConfig: " + wifi_ssid);
  delay(1000);
  ESP.restart();
}

void handleReset() {
  clearPrefs();
  server.send(200, "application/json", "{\"status\":\"ok\"}");
  delay(1000);
  ESP.restart();
}

void handleStatus() {
  StaticJsonDocument<512> doc;
  doc["device"] = DEVICE_UUID;
  doc["wifi_connected"] = WiFi.status() == WL_CONNECTED;
  doc["mqtt_connected"] = mqttClient.connected();
  doc["offline_readings"] = getOfflineReadingsCount();
  doc["storage_used"] = LittleFS.usedBytes();
  doc["storage_total"] = LittleFS.totalBytes();
  doc["uptime"] = millis();
  
  String payload;
  serializeJson(doc, payload);
  server.send(200, "application/json", payload);
}

void handleRoot() {
  String storageUsed = String(LittleFS.usedBytes());
  
  String html = R"rawliteral(
  <!DOCTYPE html>
  <html lang="en">
  <head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Energy Monitor - MQTT + Offline Storage</title>
    <style>
      :root {
        --bg-primary: #0a0a0f;
        --bg-secondary: #13131a;
        --bg-card: #1a1a23;
        --border-color: #2a2a35;
        --text-primary: #f0f0f5;
        --text-secondary: #8b8b9e;
        --accent-teal: #10b981;
        --accent-orange: #f59e0b;
        --accent-blue: #3b82f6;
        --accent-red: #ef4444;
        --accent-purple: #8b5cf6;
      }
      * { margin: 0; padding: 0; box-sizing: border-box; }
      body {
        font-family: -apple-system, BlinkMacSystemFont, Arial, sans-serif;
        background: var(--bg-primary);
        color: var(--text-primary);
        min-height: 100vh;
        padding: 32px;
      }
      .container {
        max-width: 1200px;
        margin: 0 auto;
      }
      .header {
        text-align: center;
        margin-bottom: 48px;
      }
      .header h1 {
        font-size: 32px;
        font-weight: 700;
        background: linear-gradient(135deg, var(--accent-teal), var(--accent-blue));
        -webkit-background-clip: text;
        -webkit-text-fill-color: transparent;
        margin-bottom: 8px;
      }
      .header p {
        color: var(--text-secondary);
        font-size: 14px;
      }
      .form-section {
        background: var(--bg-card);
        border: 1px solid var(--border-color);
        border-radius: 16px;
        padding: 32px;
        max-width: 600px;
        margin: 0 auto;
      }
      .form-header {
        text-align: center;
        margin-bottom: 32px;
      }
      .form-header h2 {
        font-size: 20px;
        font-weight: 600;
        margin-bottom: 8px;
      }
      .form-header p {
        font-size: 13px;
        color: var(--text-secondary);
      }
      .device-badge {
        display: inline-flex;
        align-items: center;
        gap: 8px;
        background: rgba(59, 130, 246, 0.1);
        border: 1px dashed rgba(59, 130, 246, 0.3);
        padding: 10px 16px;
        border-radius: 10px;
        font-family: monospace;
        font-size: 13px;
        color: var(--accent-blue);
        margin-bottom: 24px;
      }
      .alert-box {
        background: rgba(245, 158, 11, 0.08);
        border: 1px solid rgba(245, 158, 11, 0.2);
        border-radius: 12px;
        padding: 16px;
        margin-bottom: 24px;
        font-size: 13px;
        line-height: 1.6;
      }
      .alert-box strong {
        color: var(--accent-orange);
        display: block;
        margin-bottom: 8px;
      }
      .form-group {
        margin-bottom: 20px;
      }
      .form-group label {
        display: block;
        font-size: 13px;
        font-weight: 600;
        color: var(--text-secondary);
        margin-bottom: 8px;
        text-transform: uppercase;
        letter-spacing: 0.5px;
      }
      .form-group input {
        width: 100%;
        padding: 14px 16px;
        background: var(--bg-secondary);
        border: 1px solid var(--border-color);
        border-radius: 12px;
        color: var(--text-primary);
        font-size: 15px;
        font-family: inherit;
      }
      .form-group input:focus {
        outline: none;
        border-color: var(--accent-teal);
        box-shadow: 0 0 0 3px rgba(16, 185, 129, 0.15);
      }
      .btn {
        display: flex;
        align-items: center;
        justify-content: center;
        gap: 10px;
        padding: 14px 28px;
        border: none;
        border-radius: 12px;
        font-size: 15px;
        font-weight: 600;
        font-family: inherit;
        cursor: pointer;
        transition: all 0.2s ease;
        width: 100%;
      }
      .btn-primary {
        background: linear-gradient(135deg, var(--accent-teal), #059669);
        color: white;
        box-shadow: 0 4px 16px rgba(16, 185, 129, 0.25);
      }
      .btn-primary:hover {
        transform: translateY(-1px);
        box-shadow: 0 6px 24px rgba(16, 185, 129, 0.35);
      }
      .btn-secondary {
        background: transparent;
        border: 1px solid var(--border-color);
        color: var(--text-secondary);
        margin-top: 12px;
      }
      .btn-secondary:hover {
        background: var(--bg-secondary);
        color: var(--text-primary);
        border-color: var(--accent-red);
      }
    </style>
  </head>
  <body>
    <div class="container">
      <div class="header">
        <h1>Energy Monitor</h1>
        <p>MQTT + Offline Storage | PZEM-004T</p>
      </div>
      
      <div class="form-section">
        <div class="form-header">
          <h2>WiFi Configuration</h2>
          <p>Connect the meter to your network</p>
        </div>
        
        <div class="device-badge">
          <span>)rawliteral" + String(DEVICE_UUID) + R"rawliteral(</span>
        </div>
        
        <div class="alert-box">
          <strong>MQTT Configuration (HiveMQ Cloud)</strong>
          Broker: )rawliteral" + String(MQTT_SERVER) + R"rawliteral(<br>
          Port: )rawliteral" + String(MQTT_PORT) + R"rawliteral( )rawliteral" + String(USE_TLS ? "(TLS)" : "") + R"rawliteral(<br>
          Topic: )rawliteral" + String(MQTT_TOPIC) + R"rawliteral(<br>
          Offline storage: )rawliteral" + storageUsed + R"rawliteral( bytes<br>
          <br>
          <strong>PZEM-004T Wiring</strong><br>
          PZEM TX -> ESP32 RX2 (GPIO16)<br>
          PZEM RX -> ESP32 TX2 (GPIO17)<br>
          VCC -> 5V | GND -> GND<br>
          <br>
          <strong>DHT22 Wiring</strong><br>
          DATA -> GPIO4 | VCC -> 3.3V | GND -> GND
        </div>
        
        <form id="configForm">
          <div class="form-group">
            <label>WiFi SSID</label>
            <input type="text" id="ssid" placeholder="Network name" required>
          </div>
          <div class="form-group">
            <label>Password</label>
            <input type="password" id="password" placeholder="WiFi password">
          </div>
          <button type="submit" class="btn btn-primary">
            <span>Save & Restart</span>
          </button>
        </form>
        
        <button class="btn btn-secondary" onclick="resetConfig()">
          <span>Erase configuration</span>
        </button>
      </div>
    </div>

    <script>
      document.getElementById('configForm').addEventListener('submit', async (e) => {
        e.preventDefault();
        try {
          const response = await fetch('/api/config', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              ssid: document.getElementById('ssid').value,
              password: document.getElementById('password').value
            })
          });
          const data = await response.json();
          if (data.status === 'ok') {
            alert('Configuration saved, restarting...');
          } else {
            alert('Error: ' + (data.error || 'Unknown'));
          }
        } catch (err) {
          alert('Connection error');
        }
      });
      
      async function resetConfig() {
        if (!confirm('Erase the whole configuration?')) return;
        try {
          await fetch('/api/reset', { method: 'POST' });
          alert('Configuration erased, restarting...');
        } catch (err) {
          alert('Error');
        }
      }
    </script>
  </body>
  </html>
  )rawliteral";

  server.send(200, "text/html", html);
}

//  SETUP 
void setup() {
  Serial.begin(115200);
#if !SIMULATION_MODE
  Serial2.begin(9600, SERIAL_8N1, 16, 17);
  dht.begin();
#else
  Serial.println("[SIM] PZEM / DHT22 not read, values are simulated");
#endif
  randomSeed(esp_random());
  
  Serial.println("\n-----------------------------------------");
  Serial.println("Energy Monitor MQTT + Offline");
  Serial.println("UUID   : " + String(DEVICE_UUID));
  Serial.println("Broker : HiveMQ Cloud");
  Serial.println("TLS    : " + String(USE_TLS ? "Enabled (8883)" : "Disabled (1883)"));
  Serial.println("Buffer : 2 hours max");
  Serial.println("-----------------------------------------\n");

  if (!initLittleFS()) {
    Serial.println("Continuing without offline storage");
  }

  // no cleanup at startup: millis() restarts at 0, so saved readings would look too old

  pinMode(RESET_BUTTON_PIN, INPUT_PULLUP);

  loadConfigFromPrefs();

  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setBufferSize(512);
  mqttClient.setKeepAlive(15);  // with QoS 0, a dead link is only noticed after ~1.5x keep-alive (~20 s)

  if (configured) {
    Serial.println("Config found -> NORMAL mode");
    setupNormalMode();
  } else {
    Serial.println("CONFIGURATION mode (AP)");
    setupAPMode();
  }
}

void setupAPMode() {
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  IPAddress IP = WiFi.softAPIP();

  Serial.println("Access point active");
  Serial.println("SSID : " + String(AP_SSID));
  Serial.println("IP   : " + IP.toString());
  Serial.println("\nOpen: http://" + IP.toString());

  registerRoutes(true);
}

// normal mode: read-only status only, so nobody on the network can change the config
void registerRoutes(bool setupMode) {
  server.on("/api/status", HTTP_GET, handleStatus);
  if (setupMode) {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/config", HTTP_POST, handleConfig);
    server.on("/api/reset", HTTP_POST, handleReset);
  }
  server.begin();
}

void setupNormalMode() {
  Serial.println("\nWiFi connection: " + wifi_ssid);
  WiFi.begin(wifi_ssid.c_str(), wifi_password.c_str());

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  registerRoutes(false);

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n\nWiFi connected!");
    Serial.println("IP : " + WiFi.localIP().toString());
    Serial.println("Status: http://" + WiFi.localIP().toString() + "/api/status");
    
    Serial.println("\nTesting PZEM-004T...");
    float v, c, p, e, f, pf;
    if (readPZEMData(v, c, p, e, f, pf)) {
#if SIMULATION_MODE
      Serial.println("[SIM] PZEM simulated - fake data OK");
#else
      Serial.println("PZEM-004T detected!");
#endif
    }
    
    Serial.println("\nMQTT connection...");
    mqttReconnect();

  } else {
    // keep the config: the loop keeps measuring offline and retries WiFi
    Serial.println("\nWiFi failed at startup - working offline, retrying in background");
  }
}

//  LOOP 
void loop() {
  server.handleClient();

  // hold BOOT 3 s = reset WiFi config (not at boot: GPIO0 is a strapping pin)
  static unsigned long pressStart = 0;
  if (digitalRead(RESET_BUTTON_PIN) == LOW) {
    if (pressStart == 0) pressStart = millis();
    if (millis() - pressStart >= RESET_HOLD_MS) {
      Serial.println("BOOT held 3 s - erasing WiFi config");
      clearPrefs();
      delay(500);
      ESP.restart();
    }
  } else {
    pressStart = 0;
  }

  if (!configured) {
    return;
  }

  // non-blocking WiFi: readings are still taken and saved offline while it's down
  bool wifiUp = (WiFi.status() == WL_CONNECTED);
  static unsigned long lastWifiAttempt = 0;
  if (!wifiUp && millis() - lastWifiAttempt >= WIFI_RETRY_MS) {
    lastWifiAttempt = millis();
    Serial.println("WiFi lost - trying to reconnect...");
    WiFi.reconnect();
  }

  if (wifiUp && !mqttClient.connected()) {
    unsigned long now = millis();
    if (now - lastReconnectAttempt > 5000) {
      lastReconnectAttempt = now;
      Serial.println("MQTT reconnect...");
      if (mqttReconnect()) {
        lastReconnectAttempt = 0;
      }
    }
  } else if (wifiUp) {
    mqttClient.loop();
  }

  // timer first, so the file isn't checked on every loop
  if (wifiUp && mqttClient.connected() && millis() - lastSyncAttempt >= SYNC_INTERVAL) {
    lastSyncAttempt = millis();
    if (hasOfflineReadings()) {
      Serial.println("\nBackground sync...");
      syncOfflineReadings();
    }
  }

  unsigned long now = millis();
  if (now - lastSend >= SEND_INTERVAL) {
    lastSend = now;

    float voltage, current, power, energy, frequency, pf;
    
    if (readPZEMData(voltage, current, power, energy, frequency, pf)) {
      float temperature, humidity;
      readDHTData(temperature, humidity);
      
      sendToMQTT(voltage, current, power, energy, frequency, pf, temperature, humidity);

      Serial.println("\nENERGY MONITOR LIVE");
      Serial.println("Voltage : " + String(voltage, 1) + " V");
      Serial.println("Current : " + String(current, 2) + " A");
      Serial.println("Power   : " + String(power, 1) + " W");
      Serial.println("Energy  : " + String(energy, 3) + " kWh");
      Serial.println("Freq    : " + String(frequency, 1) + " Hz");
      Serial.println("PF      : " + String(pf, 2));
      Serial.println("Temp    : " + (isnan(temperature) ? String("n/a") : String(temperature, 1) + " C"));
      Serial.println("Humidity: " + (isnan(humidity) ? String("n/a") : String(humidity, 1) + " %"));
      Serial.println("WiFi: " + String(WiFi.status() == WL_CONNECTED ? "ok" : "down") + " | MQTT: " + String(mqttClient.connected() ? "ok" : "down"));
      Serial.println("Offline: " + String(hasOfflineReadings() ? "readings waiting" : "empty"));
    }

    static unsigned long lastCleanup = 0;
    if (now - lastCleanup >= CLEANUP_INTERVAL) {
      lastCleanup = now;
      cleanOldReadings();
    }
  }
}
