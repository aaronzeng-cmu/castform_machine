# Castform Machine

## Rev B integration

Start with the component profiles below, then flash `full`. Each profile exercises the same component code used by the combined build. The servo starts without PWM and waits for a command. The initial Sunny and Rainy endpoints are 1100 and 1900 µs. Treat them as unloaded starting values for calibration.

### Build and upload from the Mac

Run these commands from the repo root with Python 3.8+ and Arduino CLI in your path. [Arduino CLI installation](https://arduino.github.io/arduino-cli/1.3/installation/)

```sh
python3 scripts/castform.py deps
arduino-cli board list
CASTFORM_PORT=/dev/cu.usbmodem1101
python3 scripts/castform.py upload servo "$CASTFORM_PORT"
```

Use the port from `board list`. Replace `servo` with a profile name to upload its code. `python3 scripts/castform.py build all` compiles the eight component images (including `voice` and `sneeze`) followed by `full` without connecting a board. Open Serial Monitor at **115200 baud** with a newline ending. Enter `help` for that profile and `status` for its current state.

The script uses the XIAO ESP32-S3's 8 MB flash and enables OPI PSRAM. For `voice`, it flashes the ESP-SR models into the dedicated `model` partition; `full` no longer uses voice commands, because the microphone now belongs to the [Sneeze helper](#sneeze-helper). It also produces `castform-<profile>.flash.bin` under `castform_integration/build/<profile>/`. Use the script's `upload` command to retain the saved calibration and weather cache when changing profiles. [Seeed board setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/) · [Espressif speech recognition](https://docs.espressif.com/projects/esp-sr/en/latest/esp32s3/speech_command_recognition/README.html)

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
3. **`oled`**. The screen should show Castform and Ready. Send `sunny`, then `rainy` in Serial Monitor a few times. The large mode label should change cleanly each time. The screen runs at 400 kHz I²C so each update takes about 25 ms; if it ever shows garbage or stays blank, set `kOledHz` back to `100000` in `castform_integration/peripherals.cpp` and upload again.
4. **`weather`**. Copy `castform_integration/local_config.example.h` to `local_config.h` in the same folder and enter the 2.4 GHz Wi-Fi credentials. The default coordinates are Cambridge, MA. Upload again and open the IP address printed on Serial Monitor. After the clock syncs, use **Fetch weather** and check for `Live`, a weather code, and a timestamp. Click **Test offline** and confirm the same reading appears as `Cached`. **Resume fetching** should restore `Live` when the station can reach Open-Meteo. A first offline boot with empty cache shows `Default · Sunny`. Wi-Fi settings stay in the Git-ignored local file. [Open-Meteo forecast docs](https://open-meteo.com/en/docs)
5. **`audio`**. Send `sunny` and `rainy` in Serial Monitor. Hear a rising two-note chime for Sunny and a falling chime for Rainy. Check that playback returns to silence after each.
6. **`lighting`**. Send `sunny`, `rainy`, and `off`. Verify amber, blue, then dark across the configured pixel count.
7. **`voice`** (standalone test only). Check for `Voice ready` and that `Mic peak` rises when you speak. Say **Hi ESP**, wait for `wake word heard`, then say **Sunny**, **Rainy**, or **Change form**. Verify the command on Serial Monitor. Do this with the J9 microphone connected and repeat each phrase.
8. **`sneeze`**. Follow steps 1–5 of the [Sneeze helper bench test](#bench-test).

### Full-system and power test

1. Flash `full` after the isolated checks pass. Confirm **Idle** on the OLED and **Servo waiting for a command** on the webpage. The XIAO uses the configured Wi-Fi station by default. With no credentials or a failed initial join it starts the local AP. To go straight to AP for the demo, hold J6 while resetting.
2. Command Sunny and Rainy from the page and the button. The servo, screen, lighting, and chime should follow the same state. Tap J6 to toggle. Hold J6 or click **Use automatic weather** to follow weather. A manual command takes priority and exits automatic mode. In Auto, rain, snow, and thunderstorms select Rainy. Dry codes select Sunny. The board fetches every 15 minutes when online, uses the last cached reading if offline, and falls back to Sunny if the cache is empty.
3. Use the calibrated endpoints and the validated 5 V supply on J1/J8. With the linkage detached for the first run, click **Run test** or send `load` over serial. It requests 12 alternating transitions at 3 s intervals and queues a weather refresh when online. Track the load count, OLED, lighting, chimes, supply voltage, peak current, and any reset messages. The Wi-Fi-only reading below 0.30 A is the comparison baseline.
4. Check **Stop test** or `stop` while a run is in progress. It cancels future cycles and holds the current PWM. Repeat the run in AP mode and check that J6, the page, and the cached or default weather state still work. The Sneeze helper stops listening during chimes, its own reply and servo motion, so a run should never make it say "Bless you!". `status` reports `loopGapMaxMs`, the longest gap between main-loop passes since boot; compare it with a run after `sneeze off` (each flip's OLED update takes about 25 ms).

### How the integration code works

- `castform_integration.ino` receives browser, button, serial, and weather events (and voice events in the `voice` test profile). A command reaches the same form handler whichever input sent it. That handler sets a servo target, updates the selected form, and starts the light and sound effects.
- `peripherals.cpp` turns the requested pulse into a repeated 50 Hz signal. `loop()` advances the target a small step at a time and leaves time between steps for new input. The screen shows the commanded form and target pulse.
- `castform_network.cpp` asks Open-Meteo for a weather code on a separate task. The main loop uses a completed reading and stores the code and timestamp in flash. Cache and calibration survive a power cycle.
- `audio.cpp` uses one I²S bus for the shared Rev B clocks. Speaker samples go out on D6 from a speaker task that plays one sound at a time (chimes and "Bless you!"). Samples from the microphone's left slot come in on D8 and go to the Sneeze helper (or, in the `voice` profile, to the offline speech model).
- `sneeze.cpp` runs the Sneeze helper's two tasks on core 0: one reads the microphone in 20 ms blocks, the other feeds them to the detector in `sneeze_dsp.cpp` and asks the speaker task for "Bless you!". `sneeze_model_data.h` holds the trained network and its self-test data. The reply comes from `bless_you_clip_local.h` (your own recording; Git ignores it) when that file exists, otherwise from the placeholder voice in `bless_you_clip.h`. See [Sneeze helper](#sneeze-helper).
- `control_page.h` stores the webpage in flash. Its JavaScript asks the board for `/api/status` and sends actions to `/api/command`. The response reports the pulse the XIAO is generating and its target. You can compare these to the actual movement at the bench.

### Verification

All nine XIAO profiles compiled on Windows. The voice image contains the speech models at 0x340000. ESP-SR may emit its generic partition warning with this custom 8 MB table. The build script checks the actual partition and includes the model bytes.

The calibration and full-load page passed in Chrome against a mock board. The Open-Meteo response and HTTPS chain were checked from Windows. The Mac checklist covers the physical outputs, recognition, and peak current measurements.

## Sneeze helper

When someone in the room sneezes, Castform says **"Bless you!"** through its speaker about a second later, at about the loudness of its chimes. One sneeze is enough, and it replies once per sneeze or burst of sneezes (it then waits 6 s). It does nothing else: no flip, no light or screen change. It runs in the `full` profile and in the `sneeze` bench profile.

Castform listens all the time, but everything happens on the board. Nothing is stored or sent anywhere, except during `capture_audio.py`, which sends sound only over the USB cable to your computer.

It does not listen while Castform is chiming, speaking or flipping, or for a moment after, so its own sounds and motor never set it off. A flip that starts during "Bless you!" lets the words finish (under 1.5 s), then chimes; the flip itself starts on time.

### On, off and volume

- It is **on every time Castform starts**. Pause it with **Pause until restart** on the web page or `sneeze off`; resume with **Resume listening**, `sneeze on`, or a restart.
- `sneeze volume 1` to `10` sets the reply loudness (6, the default, matches the chimes). It is saved across restarts.

### Serial commands

Open Serial Monitor at 115200 baud with a newline ending (`sneeze` and `full` profiles; `help` lists them).

| Command | What it does |
|---|---|
| `bless` | Plays "Bless you!" now (not counted as a reply). |
| `sneeze` | One-line state: listening or paused, threshold, volume, replies since start. |
| `sneeze off` / `sneeze on` | Pause until the next restart / resume. |
| `sneeze watch on` / `off` | Prints a line for each loud sound it checks, with its sneeze, cough and speech scores. |
| `sneeze threshold` / `sneeze threshold 0.85` | Shows / sets how sure it must be (0.50–0.99, saved). Higher means pickier. |
| `sneeze volume 6` | Reply loudness 1–10 (saved). |
| `sneeze defaults` | Resets threshold and volume. Servo and weather settings are unchanged. |
| `sneeze selftest` | Checks the model on the board: `Self-test PASS (model …)`. |
| `capture` | Explains how to record the microphone with `capture_audio.py` (`sneeze` profile only). |

When it replies, Serial Monitor shows `Bless you! (sneeze score 0.93)`. The rare line `Sneeze helper skipped a moment of sound because the board was busy` is harmless now and then; report it if it repeats every minute.

### Web page

In `full`, the status line shows `Sneeze helper ready` or `unavailable`, and a **Sneeze helper** card shows whether it is listening, how many replies it has made, **Pause until restart** / **Resume listening**, and **Play "Bless you!"**. Threshold and volume are changed only from Serial Monitor.

### Computer tools (run in the repo folder on the Mac)

- **Record the room through Castform's microphone.** Upload `sneeze`, close Serial Monitor, then run `python3 scripts/capture_audio.py /dev/cu.usbmodem1101 --minutes 15`. It saves `recordings/room-YYYYMMDD-HHMM.wav` (never overwriting), keeps the Mac awake, shows a level bar, and keeps what it recorded if the cable or board drops (if the cable came out, press the board's reset button before recording again). **Press Enter whenever someone sneezes**; the time goes into a `.marks.txt` file next to the recording. Needs pyserial (`python3 -m pip install pyserial`). `recordings/` is not committed.
- **Use your own "Bless you!".** Record a Voice Memo, then run `python3 scripts/make_clip.py ~/Desktop/bless-you.m4a`. It trims, removes rumble, levels the voice to chime loudness, writes `castform_integration/bless_you_clip_local.h` and a preview you can play with `afplay recordings/bless-you-preview.wav`, then upload `full` again. Git ignores that file, so your voice stays on your computer and is never pushed; the firmware uses it whenever it is present and falls back to a placeholder computer voice otherwise. Run it on each computer you build from.

### What to record (when you have time)

- **Your room, about 1 hour in total**, in sessions of 15–30 minutes, with Castform where it will live while you study, chat, watch TV or play music. It teaches Castform what to ignore in your room. No sneezes needed; press Enter if one happens. Tell roommates first.
- **Your "Bless you!"**: 3–4 separate Voice Memos in a quiet room, phone 20–30 cm away, friendly voice. Pick the one you like for `make_clip.py`.

### Bench test

Each step: **Do** → **Done when** → **If it goes wrong**. The two test tracks (`test-sneezes.wav`: 20 held-out sneezes 10 s apart; `must-not-trigger.wav`: coughs, laughter, talking and music) are made on the training PC with `python -m ml.sneeze.make_test_tracks --manifest <manifest.csv> --out recordings/test-tracks` and copied to a phone; they are not in Git because they contain dataset audio.

1. **Speaker.** Upload `audio`, send `sunny`, then `rainy`. → Two different chimes, then silence. → Check the J5 amplifier and speaker wires.
2. **Upload `sneeze`.** → `Sneeze helper: listening (threshold …, volume 6).` → `the microphone did not start`: check the J9 cable. `self-test failed`: rebuild and upload.
3. **Reply sound.** Send `bless`. → You hear "Bless you!". → Adjust with `sneeze volume`.
4. **Microphone.** Send `sneeze watch on`, clap once, then talk. → A `Heard (…)` line for the clap and for talking, nothing in a quiet room. Send `sneeze watch off`. → No lines at all: check J9.
5. **Test recording.** Close Serial Monitor, run `capture_audio.py` for 1 minute while talking, play the file on the Mac. → You hear yourself clearly. → Silent or crackly: report it before going on.
6. **Model check.** Send `sneeze selftest`. → `Self-test PASS`. → Rebuild and upload.
7. **Sneeze test.** Play `test-sneezes.wav` from a phone at full volume, 1.5 m from Castform. → About 13 replies out of 20 (the PC scores 13 when the track is fed in directly; the default favours few false replies over catching every sneeze). → Fewer than 10: send `sneeze watch on`, play it again and save the lines; lowering `sneeze threshold` by 0.05 catches more but risks more false replies.
8. **Real sneezes.** When they happen (acted ones count), note whether it replied.
9. **Must not trigger.** Play `must-not-trigger.wav`, then 10 real coughs at 1 m, 2 minutes of talking and laughing, and 5 minutes of TV or music. → No replies. → If it replies, raise `sneeze threshold` by 0.05 and repeat.
10. **Upload `full`.** → Sunny, Rainy, button tap and hold, the web page and Auto weather work as before, and the page shows the Sneeze helper card.
11. **Pause.** Click **Pause until restart**, play a few test sneezes. → No replies. Reset the board. → It is listening again.
12. **Load test with the helper on.** Run the full-system load test above, note `loopGapMaxMs` from `status`, then reset, send `sneeze off` and run it again. → 12/12 flips both times, no "Bless you!" during flips, no resets, and `loopGapMaxMs` about the same in both runs (each flip's OLED update takes about 25 ms, so the number itself is not a pass mark).
13. **Your own voice** (any time). `make_clip.py`, listen to the preview, upload `full` again.

### How it works

`sneeze_dsp.cpp` turns each 20 ms of sound into 40 frequency bands, and every 200 ms a small neural network (about 24,000 weights, trained in `ml/sneeze/`) scores the last second as sneeze, cough, other vocal sound, speech, music or background. It only checks sounds clearly louder than the room's background, and it replies when two checks in a row score above the threshold (default 0.85). The same calculation runs on the PC (`tests/host/`), where tests check it against the Python training code clip by clip.

**How well it works (PC tests on recordings it never trained on).** The default threshold is chosen to keep false replies rare, at the cost of missing some sneezes. In a quiet room it replies to about half of recorded sneezes and to none of 3,000 coughs, laughs, sighs, sniffs and throat clears. During continuous talking it made about one false reply per 3 hours; in a deliberately harsh mix (talking, music and hundreds of coughs and laughs per hour, with no quiet) about one per hour. For even fewer false replies use `sneeze threshold 0.90` (none during talking in the same test, about 4 in 10 sneezes caught); lower it to catch more sneezes. Recordings of your own room (see above) are the best way to improve it.

The model was trained with these datasets (non-commercial project): [VocalSound](https://github.com/YuanGongND/vocalsound) (CC BY-SA 4.0), [MUSAN](https://www.openslr.org/17/) (see its licence files), [OpenSLR 28 room impulse responses and noises](https://www.openslr.org/28/) (Apache 2.0), and [ESC-50](https://github.com/karolpiczak/ESC-50) (CC BY-NC, used only for testing).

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
