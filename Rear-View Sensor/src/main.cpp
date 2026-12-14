// Rear-View Sensor
// A reverse parking sensor: an HC-SR04 ultrasonic sensor measures the distance
// to the object behind the car. The ESP32:
//   - prints the distance and a warning zone on the Serial Monitor (115200 baud)
//   - sends the distance over Wi-Fi to the Display Unit, which shows it on its
//     Rear view page when the driver selects R
//
// Wiring (full details in guide.html):
//   HC-SR04 Vcc  -> 5V rail          HC-SR04 Trig -> ESP32 G19
//   HC-SR04 Gnd  -> GND rail         HC-SR04 Echo -> 1k resistor -> ESP32 G18
//                                    (and a 2k resistor from G18 to GND)
//
// Wi-Fi: copy include/secrets.example.h to include/secrets.h and put in the
// same hotspot name and password as the Display Unit.

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill in your hotspot"
#endif

// ---------- Pins ----------
const int TRIG_PIN = 19;   // sends the sound pulse
const int ECHO_PIN = 18;   // receives the echo (through the resistor divider)

// ---------- Warning zones (in cm) ----------
// The Display Unit uses the same zones (REAR_ZONE_* in its config.h)
const float ZONE_CAUTION = 150;  // closer than this: caution
const float ZONE_WARNING = 100;  // closer than this: warning
const float ZONE_DANGER  = 50;   // closer than this: danger
const float ZONE_STOP    = 30;   // closer than this: stop

// ---------- Settings ----------
const unsigned long ECHO_TIMEOUT_US = 30000;  // 30 ms: about 5 m, beyond the sensor's range
const unsigned long LOOP_DELAY_MS   = 100;    // about 6 to 8 updates per second
const unsigned long PRINT_EVERY_MS  = 200;    // the Serial Monitor updates 5 times a second
const float SOUND_CM_PER_US         = 0.0343; // speed of sound at about 20 C

// ---------- Sending to the Display Unit ----------
// The other units already broadcast on this UDP port; the Display Unit
// listens on it. Each packet is a small JSON message:
//   {"type":"rear","cm":85.4}   an object 85.4 cm behind
//   {"type":"rear","cm":-1}     nothing in range
const uint16_t UDP_PORT = 4210;

WiFiUDP udp;
bool wasConnected = false;
unsigned long lastPrintMs = 0;

// Takes one reading. Returns the distance in cm, or -1 if no echo came back.
float readOnceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);   // a 10 microsecond pulse starts a measurement
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long t = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  if (t == 0) return -1;          // nothing in range
  return t * SOUND_CM_PER_US / 2; // the sound goes there and back, so halve it
}

// Takes three readings and returns the middle one. This throws away a single
// wrong reading (for example a stray echo) and keeps the display steady.
float readDistanceCm() {
  float a = readOnceCm(); delay(10);
  float b = readOnceCm(); delay(10);
  float c = readOnceCm();

  // A missing echo counts as "very far" so it sorts to the end
  if (a < 0) a = 9999;
  if (b < 0) b = 9999;
  if (c < 0) c = 9999;

  float middle = max(min(a, b), min(max(a, b), c));
  return (middle >= 9999) ? -1 : middle;
}

// Sends the reading to the Display Unit (and anything else on the hotspot)
void sendToDisplay(float d) {
  if (WiFi.status() != WL_CONNECTED) return;
  char msg[48];
  if (d < 0) {
    snprintf(msg, sizeof(msg), "{\"type\":\"rear\",\"cm\":-1}");
  } else {
    snprintf(msg, sizeof(msg), "{\"type\":\"rear\",\"cm\":%.1f}", d);
  }
  udp.beginPacket(WiFi.broadcastIP(), UDP_PORT);
  udp.write(reinterpret_cast<const uint8_t *>(msg), strlen(msg));
  udp.endPacket();
}

// Prints Wi-Fi connecting and disconnecting, once each time it happens
void reportWifi() {
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected == wasConnected) return;
  wasConnected = connected;
  if (connected) {
    Serial.printf("[Wi-Fi] Connected to %s, IP %s: sending to the Display Unit\n", WIFI_SSID,
                  WiFi.localIP().toString().c_str());
  } else {
    Serial.println("[Wi-Fi] Not connected: still measuring, trying to reconnect");
  }
}

// Draws a bar that gets longer as the object gets closer, for example [#######---]
void printBar(float d) {
  int filled = 0;
  if (d >= 0 && d < ZONE_CAUTION) {
    filled = map((int)d, 0, (int)ZONE_CAUTION, 10, 0);
  }
  Serial.print("[");
  for (int i = 0; i < 10; i++) Serial.print(i < filled ? "#" : "-");
  Serial.print("] ");
}

void printReading(float d) {
  printBar(d);

  if (d < 0 || d >= ZONE_CAUTION) {
    Serial.println("SAFE     | nothing close behind");
  } else if (d >= ZONE_WARNING) {
    Serial.printf("CAUTION  | %3.0f cm\n", d);
  } else if (d >= ZONE_DANGER) {
    Serial.printf("WARNING  | %3.0f cm - slow down\n", d);
  } else if (d >= ZONE_STOP) {
    Serial.printf("DANGER   | %3.0f cm - very close\n", d);
  } else {
    Serial.printf("STOP!!!  | %3.0f cm - STOP NOW\n", d);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  // Wi-Fi connects in the background: the sensor works even before it does
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  delay(500);
  Serial.println();
  Serial.println("=================================");
  Serial.println("   Rear-View Sensor is ready");
  Serial.println("   Move your hand towards it");
  Serial.println("=================================");
  Serial.printf("[Wi-Fi] Connecting to %s...\n", WIFI_SSID);
}

void loop() {
  float d = readDistanceCm();

  reportWifi();
  sendToDisplay(d);

  if (millis() - lastPrintMs >= PRINT_EVERY_MS) {
    lastPrintMs = millis();
    printReading(d);
  }

  delay(LOOP_DELAY_MS);
}
