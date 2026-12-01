# Castform Machine

Castform V0.2 runs on the Seeed Studio XIAO ESP32-S3. The board hosts the control page over its own Wi-Fi network. **Sunny** commands 0°, **Rainy** commands 180°, and the slider commands angles in 5° steps. The MS18 servo gets the command, and the OLED shows the mode and commanded angle.

## Upload and test on macOS

1. Use the Week 9 Castform bench wiring with the plush and linkage detached. The MS18 signal goes to **D0 (GPIO1)**, with the tested 5 V servo supply and a shared ground. The 128 × 64 SSD1306 OLED uses **D4 (GPIO5)** for SDA, **D5 (GPIO6)** for SCL, and address **0x3C**. Use the OLED power and ground from the Castform board.
2. In Arduino IDE, use **esp32 by Espressif Systems 3.3.5**. Its Boards Manager URL is `https://espressif.github.io/arduino-esp32/package_esp32_index.json`. In Library Manager, install **Adafruit SSD1306 2.5.15** and accept its dependencies. [Seeed XIAO ESP32-S3 setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/) · [Adafruit SSD1306 release](https://github.com/adafruit/Adafruit_SSD1306/releases/tag/2.5.15)
3. Copy the `castform_v0/` sketch folder to the Mac. Attach the XIAO's Wi-Fi antenna and connect it with a USB data cable. Open `castform_v0/castform_v0.ino`, select **XIAO_ESP32S3** and its USB serial port under **Tools > Port**, then click **Upload**. The servo is commanded to the center when the board starts.
4. Join **Castform** Wi-Fi with the test passphrase `castform-test` and open `http://192.168.4.1`. The page should start at **90°**, and the OLED should show **Manual** and **90 deg**. Try a small slider move, then click **Sunny** and **Rainy**. Check that the servo moves and that the OLED and page show the expected 0° and 180° commands.
5. Set **45°** and reload the page. The page and OLED should still show 45°. Reset the XIAO, rejoin Castform Wi-Fi if needed, and reload. The board should command 90° again.

Serial Monitor at 115200 baud shows the Wi-Fi address and reports OLED or PWM initialization errors. If the serial port is missing, hold **BOOT** while plugging in the USB data cable, release **BOOT**, and select the port that appears. [Seeed bootloader instructions](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/#bootloader-mode)

## How the code works

### What runs where

- `castform_v0.ino` runs on the board. Arduino calls `setup()` once to start Wi-Fi, prepare the outputs, and register the web server's routes. It then calls `loop()` repeatedly. `server.handleClient()` checks for browser requests and calls the matching function. [Read the sketch](castform_v0/castform_v0.ino)
- `control_page.h` contains the page sent to the browser. HTML defines the buttons and slider, CSS controls how they look, and JavaScript sends the user's choices back to the board. The page lives in flash as part of the firmware. [Read the control page](castform_v0/control_page.h)

### Follow a Sunny click

The browser first requests `GET /` to load the page, then `GET /api/position` to ask for the current angle. Pressing **Sunny** makes it send a new request.

```mermaid
sequenceDiagram
    participant Browser
    participant XIAO
    participant Servo
    participant OLED
    Browser->>XIAO: POST /api/position with angle=0
    XIAO->>Servo: Repeat a 500 µs pulse at 50 Hz
    XIAO->>OLED: Show Sunny and 0 deg
    XIAO-->>Browser: Return the commanded angle as JSON
```

1. `setPosition()` receives the form value. `parseAngle()` checks that it contains digits and is a multiple of 5 between 0 and 180.
2. `applyPosition()` turns that number into a pulse width. The XIAO sends one pulse every 20 milliseconds. A pulse of **500 µs** commands one end of the MS18's tested range, **1,500 µs** commands the center, and **2,500 µs** commands the other end. The Arduino LEDC driver keeps repeating the pulse. [Espressif LEDC reference](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/ledc.html)
3. Once the XIAO sets the pulse width, it updates `commandedAngle`. `showPosition()` draws the label and angle on the OLED over I²C. `sendPosition()` replies with a small JSON message, such as `{"angle":0}` for Sunny. The browser uses that reply for **Commanded position**.

The slider shows your selection as you drag. It sends the new angle on release and on keyboard changes. If another choice arrives while a request is in flight, `sendAngle()` remembers the newest pending choice. The browser and OLED display the command sent to the servo. You can compare it to the physical angle during the bench test.

### Why refresh keeps the angle and reset clears it

`commandedAngle` lives in RAM, the memory the board uses while running. Refreshing reloads the browser page and asks the still-running board for that value. Pressing **RESET** or unplugging and reconnecting USB power restarts the board, so the program starts again with `commandedAngle = 90` and sends the center command to the servo.

## Build and verification

With the Espressif 3.3.5 board package installed, run these commands from the repo root.

```sh
arduino-cli lib install "Adafruit SSD1306@2.5.15"
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 castform_v0
```

V0.1 passed its Wi-Fi and browser checks on the Mac. V0.2 built on Windows and the control page passed in Chrome against a mock HTTP endpoint. The Windows checkout holds the compiled image at `castform_v0/build/v0.2/castform_v0.ino.merged.bin`. The V0.2 servo and OLED bench check is pending on the Mac.

## Next milestone

Once V0.2 passes on the board, V0.3 adds adjustable servo endpoints and gradual movement. Then test plush rotation and dress coverage before designing the arms. [Networking and Communications](https://academy.cba.mit.edu/classes/networking_communications/index.html) · [Interface and Application Programming](https://academy.cba.mit.edu/classes/interface_application_programming/index.html)
