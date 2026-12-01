#include <Adafruit_SSD1306.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>

#include "control_page.h" // Control page HTML

constexpr char kAccessPointName[] = "Castform";
constexpr char kTestPassphrase[] = "castform-test";
constexpr int kMaximumAngle = 180;
constexpr int kAngleStep = 5;

constexpr uint8_t kServoPin = D0;
constexpr uint32_t kServoFrequencyHz = 50;
constexpr uint8_t kServoResolutionBits = 14;
constexpr uint32_t kServoPeriodUs = 1000000 / kServoFrequencyHz;
constexpr uint32_t kServoMinPulseUs = 500;
constexpr uint32_t kServoMaxPulseUs = 2500;

constexpr uint8_t kOledSda = D4;
constexpr uint8_t kOledScl = D5;
constexpr uint8_t kOledAddress = 0x3C;
constexpr uint8_t kOledWidth = 128;
constexpr uint8_t kOledHeight = 64;
constexpr uint32_t kOledClockHz = 100000;

WebServer server(80); // Web server on port 80
Adafruit_SSD1306 oled(kOledWidth, kOledHeight, &Wire, -1, kOledClockHz, kOledClockHz);
int commandedAngle = 90; // Commanded angle in degrees
bool accessPointReady = false;
bool servoReady = false;
bool oledReady = false;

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

bool startOled() {
  if (!Wire.begin(kOledSda, kOledScl, kOledClockHz)) {
    return false;
  }

  // The module has no reset pin, and Wire is already configured.
  Wire.beginTransmission(kOledAddress);
  return Wire.endTransmission() == 0 &&
         oled.begin(SSD1306_SWITCHCAPVCC, kOledAddress, false, false);
}

void showPosition() {
  if (!oledReady) {
    return;
  }

  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.println(F("Castform"));

  oled.setTextSize(2);
  oled.setCursor(0, 16);
  if (commandedAngle == 0) {
    oled.println(F("Sunny"));
  } else if (commandedAngle == kMaximumAngle) {
    oled.println(F("Rainy"));
  } else {
    oled.println(F("Manual"));
  }

  oled.setCursor(0, 40);
  oled.print(commandedAngle);
  oled.print(F(" deg"));
  oled.display();
}

bool applyPosition(int angle) {
  // Interpolate between the two pulse widths tested with the MS18 in Week 9.
  const uint32_t pulseUs = kServoMinPulseUs +
      (kServoMaxPulseUs - kServoMinPulseUs) * angle / kMaximumAngle;
  const uint32_t duty = pulseUs * (1UL << kServoResolutionBits) / kServoPeriodUs;
  if (!servoReady || !ledcWrite(kServoPin, duty)) {
    return false;
  }

  commandedAngle = angle;
  showPosition();
  return true;
}

void sendServoError() {
  server.send(503, "text/plain", "Servo PWM unavailable. Check Serial Monitor.");
}

void sendControlPage() { // Send control page
  server.send_P(200, "text/html; charset=utf-8", kControlPage);
}

void sendPosition() { // Send position
  if (!servoReady) {
    sendServoError();
    return;
  }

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

  if (!applyPosition(angle)) {
    Serial.println(F("Could not update servo PWM on D0."));
    sendServoError();
    return;
  }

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

  oledReady = startOled();
  if (!oledReady) {
    Serial.println(F("Could not initialize the OLED at 0x3C."));
  }

  servoReady = ledcAttach(kServoPin, kServoFrequencyHz, kServoResolutionBits);
  if (!applyPosition(commandedAngle)) {
    servoReady = false;
    Serial.println(F("Could not start servo PWM on D0."));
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
