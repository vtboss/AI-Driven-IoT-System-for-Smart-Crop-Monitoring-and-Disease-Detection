/*
 * AI-Driven IoT Crop Monitoring
 * ESP32 DevKit V1 / ESP32 WROOM-32 — SENSOR NODE
 *
 * Wiring from the supplied circuit diagram:
 *   DHT22 DATA          -> GPIO 4
 *   Capacitive soil AO -> GPIO 34
 *   LDR module AO       -> GPIO 35 (optional; disabled by default)
 *   Rain sensor DO      -> GPIO 27
 *
 * IMPORTANT API CONTRACT (matches your uploaded backend/app.py + sensor_data.py):
 *   POST http://<LAPTOP_IP>:5000/api/sensor-data
 *   JSON keys: temperature, humidity, soil_moisture, rain
 *   soil_moisture MUST be RAW ADC (0..4095), NOT percentage.
 *   rain = 0 means rain detected; rain = 1 means no rain.
 *
 * Do not upload this sketch to ESP32-CAM.
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "DHT.h"

// ---------------- WIFI / FLASK CONFIG ----------------
const char* WIFI_SSID = "Moto";
const char* WIFI_PASSWORD = "20042005";

// Laptop IPv4 from your screenshot. Recheck with `ipconfig` if it changes.
const char* SERVER_URL = "http://10.42.226.142:5000/api/sensor-data";

// ---------------- SENSOR PINS ----------------
#define DHTPIN 4
#define DHTTYPE DHT22
#define SOIL_PIN 34
#define LDR_PIN 35
#define RAIN_PIN 27

DHT dht(DHTPIN, DHTTYPE);

// Enable only if LDR AO is physically connected to GPIO35.
// LDR is not currently part of the Flask sensor_data contract.
const bool LDR_CONNECTED = false;

// Rain module logic expected by your backend's documented contract:
// rain=0 -> rain detected; rain=1 -> no rain.
// Most LM393-style rain modules drive DO LOW when wet.
const bool RAIN_ACTIVE_LOW = true;

// ---------------- TIMING ----------------
const unsigned long SEND_INTERVAL_MS = 5000;
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;
unsigned long lastSendTime = 0;
unsigned long lastWiFiRetry = 0;

// ---------------- WIFI ----------------
bool connectWiFi(unsigned long timeoutMs = 20000) {
  if (WiFi.status() == WL_CONNECTED) return true;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Connecting to mobile hotspot");
  const unsigned long started = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - started < timeoutMs) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[OK] Wi-Fi connected");
    Serial.print("ESP32 IP: ");
    Serial.println(WiFi.localIP());
    Serial.print("Flask URL: ");
    Serial.println(SERVER_URL);
    return true;
  }

  Serial.println("[ERROR] Wi-Fi connection timed out; retry will follow.");
  return false;
}

// ---------------- SENSOR READS ----------------
int readSoilRaw() {
  // Average 10 ADC samples to reduce noise.
  uint32_t total = 0;
  for (int i = 0; i < 10; i++) {
    total += analogRead(SOIL_PIN);
    delay(5);
  }
  return (int)(total / 10);
}

int readRainValueForBackend() {
  const int digitalLevel = digitalRead(RAIN_PIN);
  const bool rainDetected = RAIN_ACTIVE_LOW
      ? (digitalLevel == LOW)
      : (digitalLevel == HIGH);

  // Existing backend/database contract: 0=rain, 1=no rain.
  return rainDetected ? 0 : 1;
}

// ---------------- SEND TO EXISTING FLASK API ----------------
void sendSensorData() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WARN] Wi-Fi disconnected; skipping this POST.");
    return;
  }

  const float temperature = dht.readTemperature();
  const float humidity = dht.readHumidity();

  if (isnan(temperature) || isnan(humidity)) {
    Serial.println("[ERROR] DHT22 read failed. Check 3.3V, GND, DATA and pull-up.");
    return;
  }

  const int soilRaw = readSoilRaw();
  const int rainValue = readRainValueForBackend();

  Serial.println();
  Serial.println("========== SENSOR READINGS ==========");
  Serial.printf("Temperature : %.1f C\n", temperature);
  Serial.printf("Humidity    : %.1f %%\n", humidity);
  Serial.printf("Soil ADC raw: %d / 4095\n", soilRaw);
  Serial.printf("Rain        : %s (backend rain=%d)\n",
                rainValue == 0 ? "DETECTED" : "NOT DETECTED",
                rainValue);

  WiFiClient client;
  HTTPClient http;

  if (!http.begin(client, SERVER_URL)) {
    Serial.println("[ERROR] HTTP begin failed.");
    return;
  }

  http.setTimeout(8000);
  http.addHeader("Content-Type", "application/json");

  // Match backend/app.py exactly:
  // temperature (float), humidity (float), soil_moisture (RAW ADC int), rain (0/1).
  StaticJsonDocument<200> jsonDoc;
  jsonDoc["temperature"] = temperature;
  jsonDoc["humidity"] = humidity;
  jsonDoc["soil_moisture"] = soilRaw;
  jsonDoc["rain"] = rainValue;

  String payload;
  serializeJson(jsonDoc, payload);

  Serial.println("POST payload:");
  Serial.println(payload);

  const int responseCode = http.POST(payload);
  Serial.printf("Flask HTTP response: %d\n", responseCode);

  // Your uploaded app.py returns HTTP 201 when a reading is stored.
  if (responseCode == 201 || responseCode == 200) {
    Serial.println("[OK] Flask accepted and stored the sensor reading.");
    Serial.println("Server response:");
    Serial.println(http.getString());
  } else if (responseCode == 404) {
    Serial.println("[ERROR] 404: check that URL path is /api/sensor-data.");
    Serial.println(http.getString());
  } else if (responseCode < 0) {
    Serial.println("[ERROR] Could not reach Flask. Check laptop IP, port, firewall and hotspot.");
    Serial.println(http.errorToString(responseCode));
  } else {
    Serial.println("[ERROR] Flask rejected the reading:");
    Serial.println(http.getString());
  }

  http.end();

  if (LDR_CONNECTED) {
    const int ldrRaw = analogRead(LDR_PIN);
    Serial.printf("LDR ADC raw: %d (not currently sent to backend)\n", ldrRaw);
  }

  Serial.println("=====================================");
}

// ---------------- SETUP ----------------
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("======================================");
  Serial.println(" SMART AGRICULTURE SENSOR NODE");
  Serial.println(" ESP32 WROOM-32 / DEVKIT V1");
  Serial.println("======================================");

  pinMode(SOIL_PIN, INPUT);
  pinMode(LDR_PIN, INPUT);
  pinMode(RAIN_PIN, INPUT_PULLUP);
  analogReadResolution(12); // 0..4095

  dht.begin();
  connectWiFi();
}

// ---------------- LOOP ----------------
void loop() {
  const unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED &&
      now - lastWiFiRetry >= WIFI_RETRY_INTERVAL_MS) {
    lastWiFiRetry = now;
    connectWiFi(10000);
  }

  if (now - lastSendTime >= SEND_INTERVAL_MS) {
    lastSendTime = now;
    sendSensorData();
  }

  delay(10);
}
