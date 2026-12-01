#include <WebServer.h>
#include <WiFi.h>

#include "control_page.h"

constexpr char kAccessPointName[] = "Castform";
constexpr char kTestPassphrase[] = "castform-test";
constexpr int kMaximumAngle = 180;
constexpr int kAngleStep = 5;

WebServer server(80);
int commandedAngle = 90;
bool accessPointReady = false;

bool parseAngle(const String& text, int& angle) {
  if (text.isEmpty() || text.length() > 3) {
    return false;
  }

  int value = 0;
  for (size_t index = 0; index < text.length(); ++index) {
    char digit = text[index];
    if (digit < '0' || digit > '9') {
      return false;
    }
    value = value * 10 + (digit - '0');
  }

  if (value > kMaximumAngle || value % kAngleStep != 0) {
    return false;
  }

  angle = value;
  return true;
}

void sendControlPage() {
  server.send_P(200, "text/html; charset=utf-8", kControlPage);
}

void sendPosition() {
  char json[24];
  snprintf(json, sizeof(json), "{\"angle\":%d}", commandedAngle);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

void setPosition() {
  int angle;
  if (!parseAngle(server.arg("angle"), angle)) {
    server.send(400, "text/plain", "Use an angle from 0 to 180 in 5 degree steps.");
    return;
  }

  commandedAngle = angle;
  sendPosition();
}
void setup() {
  Serial.begin(115200);
  delay(2000);

  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);

  // 1. Check if the RF hardware can receive nearby 2.4 GHz signals
  int n = WiFi.scanNetworks();
  Serial.printf("Nearby 2.4 GHz networks found: %d\n", n);
  for (int i = 0; i < n && i < 5; ++i) {
    Serial.printf("  %s (%d dBm)\n", WiFi.SSID(i).c_str(), WiFi.RSSI(i));
  }

  // 2. Start AP explicitly on channel 6 with reduced TX power
  accessPointReady = WiFi.softAP(kAccessPointName, kTestPassphrase, 6, 0, 4);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);

  if (!accessPointReady) {
    Serial.println("Could not start the Castform Wi-Fi network.");
    return;
  }

  server.on("/", HTTP_GET, sendControlPage);
  server.on("/api/position", HTTP_GET, sendPosition);
  server.on("/api/position", HTTP_POST, setPosition);
  server.begin();

  Serial.print("Castform Control at http://");
  Serial.println(WiFi.softAPIP());
}

void loop() {
  if (accessPointReady) {
    server.handleClient();
  }
  delay(2);
}
