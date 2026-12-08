#include <WiFi.h>
#include <PubSubClient.h>
#include "DHT.h"

#define DHTPIN 15
#define DHTTYPE DHT22
#define BUTTON_PIN 4

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";

const char* MQTT_SERVER    = "broker.hivemq.com";
const int   MQTT_PORT      = 1883;
const char* MQTT_TOPIC     = "ttopic/nanda";
const char* MQTT_CLIENT_ID = "esp32-nanda";

const unsigned long PUBLISH_INTERVAL_MS   = 5000;
const unsigned long RECONNECT_INTERVAL_MS = 10000;
const unsigned long DEBOUNCE_MS           = 50;


const int BUFFER_SIZE = 20;
float buffer[BUFFER_SIZE];
int bufHead  = 0;   
int bufCount = 0;   

DHT dht(DHTPIN, DHTTYPE);
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

unsigned long lastPublish = 0;
unsigned long lastReconnectAttempt = 0;
unsigned long lastButtonChange = 0;

bool outage = false;
bool lastButtonReading = HIGH;


void bufferPush(float value) {
  if (bufCount == BUFFER_SIZE) {
    bufHead = (bufHead + 1) % BUFFER_SIZE;
    bufCount--;
    Serial.println("Buffer full: dropped oldest reading");
  }
  int tail = (bufHead + bufCount) % BUFFER_SIZE;
  buffer[tail] = value;
  bufCount++;
}


void flushBuffer() {
  Serial.print("Sending ");
  Serial.print(bufCount);
  Serial.println(" buffered reading(s)...");
  while (bufCount > 0 && mqtt.connected()) {
    char msg[16];
    dtostrf(buffer[bufHead], 4, 1, msg);
    if (!mqtt.publish(MQTT_TOPIC, msg)) break;   
    Serial.print("Published: ");
    Serial.println(msg);
    bufHead = (bufHead + 1) % BUFFER_SIZE;
    bufCount--;
  }
}

void handleButton(unsigned long now) {
  bool reading = digitalRead(BUTTON_PIN);
  if (reading != lastButtonReading && now - lastButtonChange > DEBOUNCE_MS) {
    lastButtonChange = now;
    lastButtonReading = reading;
    if (reading == LOW) {
      outage = !outage;
      if (outage) {
        Serial.println("*** Simulated outage: disconnecting ***");
        mqtt.disconnect();
        WiFi.disconnect();
      } else {
        Serial.println("*** Outage over: will try to reconnect ***");
        lastReconnectAttempt = now - RECONNECT_INTERVAL_MS;  
      }
    }
  }
}

void maintainConnection(unsigned long now) {
  if (WiFi.status() == WL_CONNECTED && mqtt.connected()) return;
  if (now - lastReconnectAttempt < RECONNECT_INTERVAL_MS) return;
  lastReconnectAttempt = now;

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi down, reconnecting...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  } else {
    Serial.println("MQTT down, reconnecting...");
    if (mqtt.connect(MQTT_CLIENT_ID)) {
      Serial.println("MQTT connected");
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  dht.begin();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(MQTT_SERVER, MQTT_PORT);
}

void loop() {
  unsigned long now = millis();

  handleButton(now);

  if (!outage) {
    maintainConnection(now);
    if (mqtt.connected()) mqtt.loop();
  }

  if (now - lastPublish >= PUBLISH_INTERVAL_MS) {
    lastPublish += PUBLISH_INTERVAL_MS;
    float temp = dht.readTemperature();
    if (isnan(temp)) {
      Serial.println("Sensor read failed");
    } else {
      bufferPush(temp);                      
      if (mqtt.connected()) {
        flushBuffer();                        
      } else {
        Serial.print("Offline: buffering. Stored: ");
        Serial.println(bufCount);
      }
    }
  }
}