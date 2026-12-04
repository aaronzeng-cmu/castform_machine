# Castform Machine

## Rev B integration

Start with the seven component profiles below, then flash `full`. Each profile exercises the same component code used by the combined build. The servo starts without PWM and waits for a command. The initial Sunny and Rainy endpoints are 1100 and 1900 µs. Treat them as unloaded starting values for calibration.

### Build and upload from the Mac

Run these commands from the repo root with Python 3.8+ and Arduino CLI in your path. [Arduino CLI installation](https://arduino.github.io/arduino-cli/1.3/installation/)

```sh
python3 scripts/castform.py deps
arduino-cli board list
CASTFORM_PORT=/dev/cu.usbmodem1101
python3 scripts/castform.py upload servo "$CASTFORM_PORT"
```

Use the port from `board list`. Replace `servo` with a profile name to upload its code. `python3 scripts/castform.py build all` compiles the seven component images followed by `full` without connecting a board. Open Serial Monitor at **115200 baud** with a newline ending. Enter `help` for that profile and `status` for its current state.

The script uses the XIAO ESP32-S3's 8 MB flash and enables OPI PSRAM. For `voice` and `full`, it flashes the ESP-SR models into the dedicated `model` partition. It also produces `castform-<profile>.flash.bin` under `castform_integration/build/<profile>/`. Use the script's `upload` command to retain the saved calibration and weather cache when changing profiles. [Seeed board setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/) · [Espressif speech recognition](https://docs.espressif.com/projects/esp-sr/en/latest/esp32s3/speech_command_recognition/README.html)

### Rev B connections

- **J2 MS18 servo** uses D0/GPIO1 for the PWM signal, with 5 V and common ground. Start with the arm and plush detached.
- **J6 physical button** connects D7/GPIO44 to ground when pressed.
- **J3 OLED** is a 128 × 64 SSD1306 at I²C address `0x3C`. SDA is D4/GPIO5, SCL is D5/GPIO6, and the header supplies 3.3 V and ground.
- **J4 addressable RGB lighting** takes DIN from D1/GPIO2 through the board resistor, with 5 V and ground. Set `CF_PIXEL_COUNT` to the number of GRB pixels on the strip. The default is one.
- **J5 MAX98357A amplifier** takes BCLK from D2/GPIO3, LRCLK from D3/GPIO4, and audio data from D6/GPIO43. Connect the speaker across the amplifier's two speaker outputs.
- **J9 external I²S microphone** shares BCLK and LRCLK with J5 and sends data to D8/GPIO7. Use the J9 3.3 V and ground pins. J9 pin 6 grounds the microphone's channel select for the left slot. [Adafruit microphone pinout](https://learn.adafruit.com/adafruit-i2s-mems-microphone-breakout/pinouts)

### Individual component tests

1. **`servo`**. Join the `Castform-XXXX` network printed on Serial Monitor and open `http://192.168.4.1`. Use the test passphrase `castform-test`. Click **Center servo** and verify 1500 µs. Move the pulse slider, then click **Send preview**. Find unloaded endpoints, enter them, and click **Save endpoints**. Verify Sunny and Rainy use your chosen endpoints. With gradual motion checked, the commanded pulse should ramp toward the target. After a reset, confirm the endpoint values were retained and PWM waits for a command.
2. **`button`**. Tap J6 and check for one `short press: toggle` line. Hold it for at least 0.8 s and check for one `long press: auto` line. Hold J6 through reset and verify `J6 held at boot`. The full build uses that boot press to select AP mode.
3. **`oled`**. The screen should show Castform and Ready. Send `sunny`, then `rainy` in Serial Monitor. The large mode label should change each time.
4. **`weather`**. Copy `castform_integration/local_config.example.h` to `local_config.h` in the same folder and enter the 2.4 GHz Wi-Fi credentials. The default coordinates are Cambridge, MA. Upload again and open the IP address printed on Serial Monitor. After the clock syncs, use **Fetch weather** and check for `Live`, a weather code, and a timestamp. Click **Test offline** and confirm the same reading appears as `Cached`. **Resume fetching** should restore `Live` when the station can reach Open-Meteo. A first offline boot with empty cache shows `Default · Sunny`. Wi-Fi settings stay in the Git-ignored local file. [Open-Meteo forecast docs](https://open-meteo.com/en/docs)
5. **`audio`**. Send `sunny` and `rainy` in Serial Monitor. Hear a rising two-note chime for Sunny and a falling chime for Rainy. Check that playback returns to silence after each.
6. **`lighting`**. Send `sunny`, `rainy`, and `off`. Verify amber, blue, then dark across the configured pixel count.
7. **`voice`**. Check for `Voice ready` and that `Mic peak` rises when you speak. Say **Hi ESP**, wait for `wake word heard`, then say **Sunny**, **Rainy**, or **Change form**. Verify the command on Serial Monitor. Do this with the J9 microphone connected and repeat each phrase.

### Full-system and power test

1. Flash `full` after the isolated checks pass. Confirm **Idle** on the OLED and **Servo waiting for a command** on the webpage. The XIAO uses the configured Wi-Fi station by default. With no credentials or a failed initial join it starts the local AP. To go straight to AP for the demo, hold J6 while resetting.
2. Command Sunny and Rainy from the page, the button, and voice. The servo, screen, lighting, and chime should follow the same state. Tap J6 to toggle. Hold J6 or click **Use automatic weather** to follow weather. A manual command takes priority and exits automatic mode. In Auto, rain, snow, and thunderstorms select Rainy. Dry codes select Sunny. The board fetches every 15 minutes when online, uses the last cached reading if offline, and falls back to Sunny if the cache is empty.
3. Use the calibrated endpoints and the validated 5 V supply on J1/J8. With the linkage detached for the first run, click **Run test** or send `load` over serial. It requests 12 alternating transitions at 3 s intervals and queues a weather refresh when online. Track the load count, OLED, lighting, chimes, supply voltage, peak current, and any reset messages. The Wi-Fi-only reading below 0.30 A is the comparison baseline.
4. Check **Stop test** or `stop` while a run is in progress. It cancels future cycles and holds the current PWM. Repeat the run in AP mode and check that J6, the page, and the cached or default weather state still work. Test voice again during a quiet gap. The firmware keeps the I²S bus running and feeds silence to recognition during chimes and commanded motion to reduce false triggers.

### How the integration code works

- `castform_integration.ino` receives browser, button, serial, voice, and weather events. A command reaches the same form handler whichever input sent it. That handler sets a servo target, updates the selected form, and starts the light and sound effects.
- `peripherals.cpp` turns the requested pulse into a repeated 50 Hz signal. `loop()` advances the target a small step at a time and leaves time between steps for new input. The screen shows the commanded form and target pulse.
- `castform_network.cpp` asks Open-Meteo for a weather code on a separate task. The main loop uses a completed reading and stores the code and timestamp in flash. Cache and calibration survive a power cycle.
- `audio.cpp` uses one I²S bus for the shared Rev B clocks. Speaker samples go out on D6. Samples from the microphone's left slot come in on D8 and go to the offline speech model. A recognized word joins the same command path as a button press.
- `control_page.h` stores the webpage in flash. Its JavaScript asks the board for `/api/status` and sends actions to `/api/command`. The response reports the pulse the XIAO is generating and its target. You can compare these to the actual movement at the bench.

### Verification

All eight XIAO profiles compiled on Windows. The voice and full images contain the speech models at 0x340000. ESP-SR may emit its generic partition warning with this custom 8 MB table. The build script checks the actual partition and includes the model bytes.

The calibration and full-load page passed in Chrome against a mock board. The Open-Meteo response and HTTPS chain were checked from Windows. The Mac checklist covers the physical outputs, recognition, and peak current measurements.

## V0.2 reference

<details>
<summary>Degree-based prototype and its code walkthrough</summary>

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

</details>
