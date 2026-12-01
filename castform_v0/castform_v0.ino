#include <WebServer.h>
#include <WiFi.h>

#include "control_page.h" // Control page HTML

constexpr char kAccessPointName[] = "Castform";
constexpr char kTestPassphrase[] = "castform-test";
constexpr int kMaximumAngle = 180;
constexpr int kAngleStep = 5;

WebServer server(80); // Web server on port 80
int commandedAngle = 90; // Commanded angle in degrees
bool accessPointReady = false;

bool parseAngle(const String& text, int& angle) { // Parse angle from string
  if (text.isEmpty() || text.length() > 3) {
    return false;
  }

  int value = 0; // Value of angle
  for (size_t index = 0; index < text.length(); ++index) {
    char digit = text[index]; // Digit of angle
    if (digit < '0' || digit > '9') {
      return false;
    }
    value = value * 10 + (digit - '0'); // Value of angle
  }

  if (value > kMaximumAngle || value % kAngleStep != 0) { // Check if angle is valid
    return false;
  }

  angle = value; // Set angle
  return true;
}

void sendControlPage() { // Send control page
  server.send_P(200, "text/html; charset=utf-8", kControlPage);
}

void sendPosition() { // Send position
  char json[24];
  snprintf(json, sizeof(json), "{\"angle\":%d}", commandedAngle);
  server.sendHeader("Cache-Control", "no-store"); // No caching
  server.send(200, "application/json", json);
}

void setPosition() { // Set position
  int angle;
  if (!parseAngle(server.arg("angle"), angle)) {
    server.send(400, "text/plain", "Use an angle from 0 to 180 in 5 degree steps.");
    return;
  }

  commandedAngle = angle;
  sendPosition();
}

void setup() { // Setup
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  accessPointReady = WiFi.softAP(kAccessPointName, kTestPassphrase); // Start access point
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
