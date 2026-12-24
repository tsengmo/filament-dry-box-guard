/*
 * filament-dry-box-guard.ino
 * 3D 列印耗材乾燥箱濕度守護 — ESP32 韌體 (MIT)
 * 量測: SHT31 溫濕度, 門開關, 加熱片溫度(DS18B20)
 * 控制: 目標濕度滯環控制加熱/風扇繼電器, 乾燥計時, 過溫與感測故障斷熱
 * 目標參考: PLA/PETG <=20%RH, 尼龍/TPU <=15%RH (依耗材廠建議)
 * 通訊: Wi-Fi + MQTT, 濕度超標蜂鳴提醒
 * 安全: 加熱元件須有獨立溫度保險絲/過溫切斷, 勿無人長時間加熱,
 *       箱體與耗材耐溫須高於設定溫度。
 */
#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_SHT31.h>
#include <OneWire.h>
#include <DallasTemperature.h>

const char* WIFI_SSID = "YOUR_SSID";
const char* WIFI_PASS = "YOUR_PASSWORD";
const char* MQTT_HOST = "192.168.1.10";
#define PIN_HEATER 26
#define PIN_FAN 27
#define PIN_DOOR 25    // LOW=關閉
#define PIN_BUZZER 33
#define PIN_ONEWIRE 4
const float TARGET_RH = 20.0;      // 目標濕度 %RH
const float RH_HYSTERESIS = 3.0;
const float BOX_TEMP_MAX = 60.0;   // 箱內溫度上限 C, 依耗材調整
const float HEATER_TEMP_MAX = 90.0;
const unsigned long DRY_MAX_MS = 8UL*60*60*1000; // 單次最長乾燥 8h

Adafruit_SHT31 sht31;
OneWire oneWire(PIN_ONEWIRE); DallasTemperature ds(&oneWire);
WiFiClient net; PubSubClient mqtt(net);
bool drying = false; unsigned long dryStart = 0, lastReport = 0;

void setHeater(bool on) {
  digitalWrite(PIN_HEATER, on ? HIGH : LOW);
  digitalWrite(PIN_FAN, on ? HIGH : LOW);
}
void setup() {
  Serial.begin(115200); Wire.begin();
  pinMode(PIN_HEATER, OUTPUT); pinMode(PIN_FAN, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT); pinMode(PIN_DOOR, INPUT_PULLUP);
  setHeater(false);
  sht31.begin(0x44); ds.begin();
  WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(MQTT_HOST, 1883);
  Serial.println("filament-dry-box-guard boot");
}
void loop() {
  if (WiFi.status()==WL_CONNECTED && !mqtt.connected()) mqtt.connect("dry-box");
  mqtt.loop();
  if (millis() - lastReport < 5000) return;
  lastReport = millis();
  float rh = sht31.readHumidity(), tempC = sht31.readTemperature();
  ds.requestTemperatures(); float heaterC = ds.getTempCByIndex(0);
  bool doorClosed = digitalRead(PIN_DOOR) == LOW;
  bool fault = isnan(rh) || isnan(tempC) || tempC > BOX_TEMP_MAX ||
               heaterC > HEATER_TEMP_MAX || !doorClosed;
  if (fault) { drying = false; setHeater(false); }
  else if (!drying && rh > TARGET_RH + RH_HYSTERESIS) {
    drying = true; dryStart = millis(); setHeater(true);
  } else if (drying && (rh <= TARGET_RH || millis()-dryStart > DRY_MAX_MS)) {
    drying = false; setHeater(false);
  }
  if (!fault && rh > 35.0) { // 嚴重受潮提醒
    digitalWrite(PIN_BUZZER, HIGH); delay(100); digitalWrite(PIN_BUZZER, LOW);
  }
  char msg[224];
  snprintf(msg, sizeof(msg),
    "{\"rh\":%.1f,\"temp_c\":%.1f,\"heater_c\":%.1f,\"drying\":%s,\"fault\":%s,\"door\":%s}",
    rh, tempC, heaterC, drying?"true":"false", fault?"true":"false",
    doorClosed?"true":"false");
  Serial.println(msg);
  if (mqtt.connected()) mqtt.publish("filament/dry-box", msg);
}
