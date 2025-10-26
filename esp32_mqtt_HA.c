#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_AHTX0.h>

#define WIFI_SSID     "SSID_AQUI"
#define WIFI_PASSWORD "SENHA_WIFI_AQUI"
#define MQTT_BROKER   "homeassistant.local"
#define MQTT_PORT     1883
#define MQTT_USER     "USUARIO_MQTT"
#define MQTT_PASS     "SENHA_MQTT"

const char* DEVICE_NAME     = "esp32-aht10-quarto";
const char* DEVICE_FRIENDLY = "AHT10 Quarto";

String base       = "homeassistant";
String availTopic = String("home/") + DEVICE_NAME + "/status";
String stateTopic = String("home/") + DEVICE_NAME + "/state";

WiFiClient espClient;
PubSubClient mqtt(espClient);
Adafruit_AHTX0 aht;
char payload[256];

bool beginAHT() {
  Serial.println("I2C init");
  Wire.begin(21, 22);
  Wire.setClock(100000);
  delay(100);
  Serial.println("AHT begin...");
  bool ok = aht.begin(&Wire);
  Serial.println(ok ? "AHT OK" : "AHT FAIL");
  return ok;
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.print("WiFi connect ");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    Serial.print(".");
    delay(250);
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? " OK" : " TIMEOUT");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("IP "); Serial.println(WiFi.localIP());
    Serial.print("RSSI "); Serial.println(WiFi.RSSI());
  }
}

void publishDiscovery() {
  String devObj = String("\"dev\":{") +
                  "\"ids\":[\"" + String(DEVICE_NAME) + "\"]," +
                  "\"name\":\"" + String(DEVICE_FRIENDLY) + "\"," +
                  "\"mdl\":\"ESP32+AHT10\",\"mf\":\"Andre\"}";
  String tempCfgTopic = base + "/sensor/" + DEVICE_NAME + "_temp/config";
  String humCfgTopic  = base + "/sensor/" + DEVICE_NAME + "_hum/config";
  String tempCfg = String("{\"name\":\"") + DEVICE_FRIENDLY + " Temperatura\"," +
                   "\"uniq_id\":\"" + String(DEVICE_NAME) + "_temp\"," +
                   "\"stat_t\":\"" + stateTopic + "\"," +
                   "\"avty_t\":\"" + availTopic + "\"," +
                   "\"val_tpl\":\"{{ value_json.temperature }}\"," +
                   "\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\"," + devObj + "}";
  String humCfg  = String("{\"name\":\"") + DEVICE_FRIENDLY + " Umidade\"," +
                   "\"uniq_id\":\"" + String(DEVICE_NAME) + "_hum\"," +
                   "\"stat_t\":\"" + stateTopic + "\"," +
                   "\"avty_t\":\"" + availTopic + "\"," +
                   "\"val_tpl\":\"{{ value_json.humidity }}\"," +
                   "\"unit_of_meas\":\"%\",\"dev_cla\":\"humidity\"," + devObj + "}";
  mqtt.publish(tempCfgTopic.c_str(), tempCfg.c_str(), true);
  mqtt.publish(humCfgTopic.c_str(),  humCfg.c_str(),  true);
}

bool connectMQTT(uint16_t keepAlive = 60) {
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setKeepAlive(keepAlive);
  mqtt.setBufferSize(512);

  // clientId único evita desconexão por sessão duplicada
  String clientId = String(DEVICE_NAME) + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);

  Serial.print("MQTT connect ");
  bool ok = mqtt.connect(
    clientId.c_str(),
    MQTT_USER, MQTT_PASS,
    availTopic.c_str(), 0, true, "offline", true // will retained e cleanSession
  );

  if (ok) {
    Serial.println(" OK");
    mqtt.publish(availTopic.c_str(), "online", true);
    publishDiscovery();
  } else {
    Serial.print(" fail rc="); Serial.println(mqtt.state());
  }
  return ok;
}

void setup() {
  Serial.begin(115200);
  delay(200);
  bool ahtOk = beginAHT();
  connectWiFi();

  // primeira tentativa
  connectMQTT();

  if (!ahtOk) Serial.println("Siga lendo sem AHT para debug");
}

// backoff progressivo para não derrubar o broker ou saturar a rede
uint32_t nextRetryAt = 0;
uint16_t backoffSec  = 2;

void ensureConnections() {
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }
  if (!mqtt.connected()) {
    if (millis() >= nextRetryAt) {
      bool ok = connectMQTT();
      if (!ok) {
        // limita reconexões
        backoffSec = min<uint16_t>(backoffSec * 2, 60);
        nextRetryAt = millis() + backoffSec * 1000UL;
        Serial.print("Retry in "); Serial.print(backoffSec); Serial.println("s");
      } else {
        backoffSec = 2;
        nextRetryAt = 0;
      }
    }
  }
}

void loop() {
  ensureConnections();
  mqtt.loop();

  sensors_event_t hum, temp;
  if (aht.getEvent(&hum, &temp)) {
    snprintf(payload, sizeof(payload), "{\"temperature\":%.2f,\"humidity\":%.2f}",
             temp.temperature, hum.relative_humidity);

    if (mqtt.connected()) {
      bool sent = mqtt.publish(stateTopic.c_str(), payload, true);
      Serial.print("PUB "); Serial.print(payload);
      Serial.println(sent ? " OK" : " FAIL");
    } else {
      Serial.print("SKIP no MQTT "); Serial.println(payload);
    }
  } else {
    Serial.println("Leitura AHT falhou");
  }

  delay(5000);
}
