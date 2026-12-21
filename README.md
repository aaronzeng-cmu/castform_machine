# Castform

**A plush that changes with the weather and says "Bless you!" when you sneeze.**

[![Castform summary slide: the plush in its Sunny and Rainy forms on the machine. Click to play the one-minute video.](docs/images/castform-summary.jpg)](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/presentation.mp4)

[**Final project page**](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/final_project/index.html) · [One-minute video](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/presentation.mp4) · [Xiangjian (Aaron) Zeng](https://aaronzeng-cmu.github.io/)

Castform is a Pokémon based on Japanese teru teru bōzu dolls. Its plush swaps between a Sunny and a Rainy form when you turn it upside down. This machine flips it automatically. A Seeed Studio XIAO ESP32-S3 checks the weather every 15 minutes, a servo turns the plush over, and a weighted hem lets gravity pull the dress into place. An OLED, four RGB lights and a short classical chime mark each change. A small neural network on the board listens for sneezes and answers "Bless you!" through the speaker, without any cloud service.

Castform was my final project for How to Make (Almost) Anything (MIT 6.9020) in Fall 2026, and I demonstrated it at the class open house on December 15, 2026. This repository holds everything needed to build one: the firmware, the 3D-print and laser-cut files, the circuit board, the parts list, the sneeze model's training code and the bench tests. The [final project page](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/final_project/index.html) tells the full build story.

## See it work

| Sunny → Rainy | Rainy → Sunny |
|:---:|:---:|
| [![Castform turning from Sunny to Rainy](docs/images/sunny-to-rainy.jpg)](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/videos/W13/sunny_to_rainy.mp4) | [![Castform turning from Rainy back to Sunny](docs/images/rainy-to-sunny.jpg)](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/videos/W13/rainy_to_sunny.mp4) |

Click a picture to play the video. There are two more videos: [the sneeze test with sound](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/videos/final/sneeze.mp4), in which a laptop plays the sneeze and Castform replies, and [the flip seen from the back](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/videos/W13/rear_rotation.mp4).

## What it does

- **Follows the weather.** The board asks [Open-Meteo](https://open-meteo.com/en/docs) for the current weather code every 15 minutes. Clear, cloudy and foggy weather selects Sunny. Drizzle, rain and thunderstorms select Rainy. Snow uses the Rainy side with icy lighting and its own chime. The OLED shows **Live** for a fresh reading, **Cached** for the last saved reading when offline, or **Default** (Sunny) when there is no reading yet.
- **Takes manual commands.** Tap the front button to switch forms, or hold it for about 0.8 s to return to automatic weather. The control page does the same and shows the machine's status. Open it at the address on the OLED or at `castform.local`.
- **Plays a chime and changes the lights.** Sunny plays Grieg's *Morning Mood* with amber light. Rainy plays Chopin's *Raindrop* Prelude with blue light. Snow plays Tchaikovsky's *Dance of the Sugar Plum Fairy* with icy white light. Listen to them: [Sunny](docs/audio/Sunny.wav) · [Rainy](docs/audio/Rainy.wav) · [Snow](docs/audio/Snow.wav).
- **Says "Bless you!"** A sneeze detector runs entirely on the XIAO and replies once per sneeze. It stays quiet while Castform is chiming, speaking or moving. See [Sneeze helper](#sneeze-helper).
- **Works without internet.** The board can store three Wi-Fi networks. Holding the button while it powers up starts its own Wi-Fi network instead. The last weather reading and the servo calibration are kept in flash and survive a power cycle.

## Hardware

| Rev B board | Inside the base |
|:---:|:---:|
| <img src="docs/images/board-rev-b.jpg" alt="Front of the Castform Rev B circuit board with the XIAO ESP32-S3" width="440"> | <img src="docs/images/inside-clear-base.jpg" alt="Board, wiring and speaker seen through the clear acrylic bottom" width="300"> |

- Seeed Studio XIAO ESP32-S3 (8 MB flash, PSRAM) on a custom Rev B carrier board
- MG996R servo turning a 3D-printed arm at the top of a mast. The MS18 was used in earlier versions.
- 128 × 64 SSD1306 OLED, MAX98357A I²S amplifier and speaker, I²S MEMS microphone, four GRB addressable LEDs and a push button
- 5 V, 3 A wall adapter. A 1000 µF capacitor across 5 V at the board stops servo starts from resetting the XIAO.
- 3D-printed case with a laser-cut 3 mm clear acrylic bottom, so you can see the board without opening the case

## Build your own

All the files needed to make a Castform are in [`hardware/`](hardware/).

| Folder | Contents |
|---|---|
| [`hardware/bom.csv`](hardware/bom.csv) | Parts list with sources and prices. The listed parts come to about US$74. The last rows list the lab-stock items that were not priced. |
| [`hardware/3d-print/`](hardware/3d-print/) | Production STL files in millimeters. The number of copies to print is in each file name. |
| [`hardware/acrylic/`](hardware/acrylic/) | Laser-cut 3 mm clear acrylic bottom tray (R12 DXF and SVG, mm, 1:1), a small fit-check cut and the four printed board spacers |
| [`hardware/pcb/Castform_RevB/`](hardware/pcb/Castform_RevB/) | Rev B carrier board for the XIAO ESP32-S3 (KiCad schematic, layout and footprints) |
| [`hardware/fusion/`](hardware/fusion/) | Editable Fusion archive of the whole assembly (design v17) |
| [`hardware/step/`](hardware/step/) | STEP export of each printed part, for other CAD tools |

The [final project page](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/final_project/index.html) has photos of every stage. You also need the reversible two-form Castform plush shown there.

1. **Make the board.** Fabricate the Rev B board and solder on the XIAO ESP32-S3 Sense, the headers and the power terminals. Add a 1000 µF capacitor across 5 V and ground at the board. Without it, servo starts can reset the XIAO.
2. **Print the parts.** Import the STLs at 100% in millimeters and print them in PLA. The roof (`Base`), the shell (`Electronics Case`) and the bottom cover each need a 180 × 230 mm bed, and the mast stands 183 mm tall. Print the diffusers rim side down in white PLA. Print `Fit Gauge` first to check M3 tapping in your printer's plastic. The finished machine replaced the printed `Case Bottom Cover` with the acrylic tray and held the LEDs with tape instead of the `LED bridge` parts, so those parts are optional.
3. **Cut the tray.** Cut `Fit-check` first, then `Tray`, from 3 mm clear acrylic. Print the four board spacers.
4. **Build the stand.** Bolt the mast to the roof with four M3 × 20 bolts, washers and nuts. Slide the MG996R into the mast pocket from the front, shaft up, with its lead leaving through the notch at the back. Fix it with four M3 × 12 screws through its ears, and do not overtighten them because the plastic around the holes is thin. If the lead's rubber boot stops the servo from sliding in, take the servo case apart at its long screws, put the halves in from the front and back, and screw it together inside the pocket. Hold the servo lead to the back of the mast with the two harness clips (M3 × 10).
5. **Attach the arm.** Upload the `servo` profile and click **Center servo**. Lay the servo's cross horn flat on the rotating frame's drive pad with the long arms along the spine. Seat it on the shaft with the frame level, then drive one M3 × 12 screw with a washer through the frame into the shaft. Screw each plush hook on with two M3 × 12 screws.
6. **Fit the lights and front panel.** Press the four diffusers into the roof from below and fix an LED behind each one. Wire the LEDs as one chain to J4, going left, front, right, then back when viewed from above with the screen toward you. Mount the OLED in its bezel with the keeper, and screw the microphone, button, USB and power inserts behind their openings with M3 × 8 screws. Screw the roof to the shell with four M3 × 16 screws.
7. **Fill the tray.** Mount the board on the spacers with M3 screws and insulating washers. Fit the speaker cartridge and amplifier, leave some slack in every cable so the tray can be lowered for service, and screw the tray up into the four corner columns. Add rubber feet so the speaker can breathe.
8. **Hang the plush.** Put the plush's two loops over the hooks. Sew a little weight into the hem so the dress falls into place after each flip. The finished machine uses washers.
9. **Load the firmware.** Follow [Build and upload](#build-and-upload), calibrate your endpoints, then upload `full`. Upload over USB with the 5 V adapter unplugged, then run the machine on the adapter. The MG996R can briefly draw 2 A or more, so use a 5 V supply rated for about 3 A.

## Repository layout

| Path | Contents |
|---|---|
| [`castform_integration/`](castform_integration/) | The final firmware. One Arduino sketch builds the full machine and eight single-part bench tests. |
| [`scripts/`](scripts/) | `castform.py` installs the tools and builds or uploads firmware. Also contains the microphone recording and "Bless you!" clip tools. |
| [`ml/sneeze/`](ml/sneeze/) | Sneeze detector training, evaluation and export to C++ |
| [`tests/host/`](tests/host/) | A PC build of the on-board detector, checked against the Python model |
| [`hardware/`](hardware/) | Parts list, 3D-print and laser-cut files, the KiCad board, and the Fusion and STEP models. See [Build your own](#build-your-own). |
| [`docs/`](docs/) | README pictures and the three chime recordings |
| [`castform_v0/`](castform_v0/) | The earlier V0.2 prototype (servo and OLED over Wi-Fi). See [V0.2 reference](#v02-reference). |

## Build and upload

You need Python 3.8+ and [Arduino CLI](https://arduino.github.io/arduino-cli/1.3/installation/) in your path. Run these commands from the repository folder. On Windows, use `python` instead of `python3` and a `COM` port.

```sh
python3 scripts/castform.py deps          # pinned ESP32 core 3.3.5 and libraries
arduino-cli board list                    # find the XIAO's port
CASTFORM_PORT=/dev/cu.usbmodem101
python3 scripts/castform.py upload full "$CASTFORM_PORT"
```

`python3 scripts/castform.py build all` compiles every profile without a board attached. The profiles are `servo`, `button`, `oled`, `weather`, `audio`, `lighting`, `voice`, `sneeze` and `full`, and the demo machine runs `full`. Serial Monitor runs at **115200 baud** with a newline ending. Send `help` for the current profile's commands and `status` for its state.

The script uses the XIAO ESP32-S3's 8 MB flash and enables OPI PSRAM. For `voice`, it also flashes the ESP-SR speech models into the dedicated `model` partition. Each build produces `castform-<profile>.flash.bin` under `castform_integration/build/<profile>/`. Upload with the script so the saved calibration and weather cache stay in place when you switch profiles. [Seeed board setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/) · [Espressif speech recognition](https://github.com/espressif/esp-sr)

### Your own settings

Copy `castform_integration/local_config.example.h` to `castform_integration/local_config.h` and fill it in. Git ignores the copy, so your Wi-Fi details stay on your computer.

- Up to three 2.4 GHz Wi-Fi networks, tried in order. Use networks without a sign-in page.
- `CF_LATITUDE` and `CF_LONGITUDE` for your weather. The default is Cambridge, MA.
- `CF_PIXEL_COUNT`, the number of LEDs. The finished machine uses `4`.

### Calibrate the servo

The firmware starts at 1100 µs (Sunny) and 1500 µs (center) and 1900 µs (Rainy). These are safe unloaded starting points. Upload `servo`, then find and save your own endpoints on the control page (step 1 below). The finished machine used 530 µs for Sunny and 2470 µs for Rainy, but those values depend on how the arm sits on the servo horn.

## Rev B integration

Start with the component profiles below, then flash `full`. Each profile exercises the same component code as the combined build. The servo starts without PWM and waits for a command.

### Rev B connections

- **J2 servo** (MG996R in the final build) uses D0/GPIO1 for the PWM signal, with 5 V and common ground. Start with the arm and plush detached.
- **J6 physical button** connects D7/GPIO44 to ground when pressed.
- **J3 OLED** is a 128 × 64 SSD1306 at I²C address `0x3C`. SDA is D4/GPIO5, SCL is D5/GPIO6, and the header supplies 3.3 V and ground.
- **J4 addressable RGB lighting** takes DIN from D1/GPIO2 through the board resistor, with 5 V and ground. Set `CF_PIXEL_COUNT` to the number of GRB pixels. The default is one.
- **J5 MAX98357A amplifier** takes BCLK from D2/GPIO3, LRCLK from D3/GPIO4, and audio data from D6/GPIO43. Connect the speaker across the amplifier's two speaker outputs.
- **J9 external I²S microphone** shares BCLK and LRCLK with J5 and sends data to D8/GPIO7. Use the J9 3.3 V and ground pins. J9 pin 6 grounds the microphone's channel select for the left slot. [Adafruit microphone pinout](https://learn.adafruit.com/adafruit-i2s-mems-microphone-breakout/pinouts)

### Individual component tests

1. **`servo`**. Join the `Castform-XXXX` network printed on Serial Monitor and open `http://192.168.4.1`. Use the test passphrase `castform-test`. Click **Center servo** and verify 1500 µs. Move the pulse slider, then click **Send preview**. Find the endpoints, enter them, and click **Save endpoints**. Verify Sunny and Rainy use your chosen endpoints. With gradual motion checked, the commanded pulse should ramp toward the target. After a reset, confirm the endpoint values were retained and PWM waits for a command.
2. **`button`**. Tap J6 and check for one `short press: toggle` line. Hold it for at least 0.8 s and check for one `long press: auto` line. Hold J6 through reset and verify `J6 held at boot`. The full build uses that boot press to select AP mode.
3. **`oled`**. The screen should show Castform and Ready. Send `sunny`, `rainy` and `snow` in Serial Monitor a few times. The large mode label should change cleanly each time. The screen runs at 400 kHz I²C so each update takes about 25 ms. If it shows garbage or stays blank, set `kOledHz` back to `100000` in `castform_integration/peripherals.cpp` and upload again.
4. **`weather`**. Fill in `local_config.h` (see [Your own settings](#your-own-settings)) and upload again. Open the IP address printed on Serial Monitor. After the clock syncs, use **Fetch weather** and check for `Live`, a weather code and a timestamp. Click **Test offline** and confirm the same reading appears as `Cached`. **Resume fetching** should restore `Live` when the station can reach Open-Meteo. A first offline boot with an empty cache shows `Default · Sunny`. Send `wifi` for join and address diagnostics.
5. **`audio`**. The board plays Sunny and then Rainy once after it starts. Send `sunny`, `rainy` and `snow` and listen for the Grieg, Chopin and Tchaikovsky motifs. Each one should end in silence.
6. **`lighting`**. Send `sunny`, `rainy`, `snow` and `off`. Verify amber, blue, icy white, then dark across the configured pixel count.
7. **`voice`** (standalone test only). Check for `Voice ready` and that `Mic peak` rises when you speak. Say **Hi ESP**, wait for `wake word heard`, then say **Sunny**, **Rainy** or **Change form**. Verify the command on Serial Monitor. Do this with the J9 microphone connected and repeat each phrase.
8. **`sneeze`**. Follow steps 1–5 of the [Sneeze helper bench test](#bench-test).

### Full-system and power test

1. Flash `full` after the isolated checks pass. Confirm **Idle** on the OLED and **Servo waiting for a command** on the control page. The XIAO joins the first saved Wi-Fi network it can see and shows the network and address on the OLED. On networks that allow it, `http://castform.local/` also works. With no saved networks or a failed join it starts its own access point. To go straight to the access point for a demo, hold J6 while resetting.
2. Command Sunny and Rainy from the page and the button. The servo, screen, lighting and chime should follow the same state. Tap J6 to toggle, and hold J6 or click **Use automatic weather** to follow the weather. A manual command takes priority and exits automatic mode. The board fetches every 15 minutes when online, uses the last cached reading when offline, and falls back to Sunny if the cache is empty. Send `snow` to check the snow look without waiting for snow.
3. Use the calibrated endpoints and the validated 5 V supply on J1/J8. With the linkage detached for the first run, click **Run test** or send `load` over serial. This runs 12 alternating flips at 3 s intervals and queues a weather refresh when online. Track the load count, OLED, lighting, chimes, supply voltage, peak current and any resets. The Wi-Fi-only reading below 0.30 A is the comparison baseline.
4. Check **Stop test** or `stop` while a run is in progress. It cancels future cycles and stops the servo pulses immediately. After every move, the board stops sending pulses 0.5 s after the last step. Repeat the run in AP mode and check that J6, the page and the cached or default weather still work. The Sneeze helper stops listening during chimes, its own reply and servo motion, so a run should never make it say "Bless you!". `status` reports `loopGapMaxMs`, the longest gap between main-loop passes since boot. Compare it with a run after `sneeze off`.
5. If the board restarts during a flip, check the uptime and **Last reset** on the control page (`resetReason` in `/api/status`). A supply dip shows up as `POWERON`. The bulk capacitor across 5 V at the board fixed this in the final build.

### How the integration code works

- `castform_integration.ino` receives browser, button, serial and weather events (and voice events in the `voice` test profile). A command reaches the same form handler whichever input sent it. That handler sets a servo target, updates the selected form, and starts the light and sound effects.
- `peripherals.cpp` turns the requested pulse into a repeated 50 Hz signal. `loop()` advances the target a small step at a time and leaves time between steps for new input. The signal stops 0.5 s after the last step. The screen shows the form, the target pulse, and the network and address.
- `castform_network.cpp` tries the saved Wi-Fi networks in a background task, advertises `castform.local`, and asks Open-Meteo for a weather code. The main loop uses a completed reading and stores the code and timestamp in flash, so the cache and calibration survive a power cycle.
- `audio.cpp` uses one I²S bus for the shared Rev B clocks. Speaker samples go out on D6 from a speaker task that plays one sound at a time (chimes and "Bless you!"). `weather_chime.h` holds the three melodies. Samples from the microphone's left slot come in on D8 and go to the Sneeze helper (or, in the `voice` profile, to the offline speech model).
- `sneeze.cpp` runs the Sneeze helper's two tasks on core 0. One reads the microphone in 20 ms blocks. The other feeds the blocks to the detector in `sneeze_dsp.cpp` and asks the speaker task for "Bless you!". `sneeze_model_data.h` holds the trained network and its self-test data. The reply comes from `bless_you_clip_local.h` (your own recording, which Git ignores) when that file exists, and otherwise from the placeholder voice in `bless_you_clip.h`.
- `control_page.h` stores the control page in flash. Its JavaScript polls the board's `/api/status` and sends actions to `/api/command`. The response reports the pulse the XIAO is generating and its target, which you can compare with the actual movement at the bench.

## Sneeze helper

When someone in the room sneezes, Castform says **"Bless you!"** through its speaker about a second later, at about the loudness of its chimes. One sneeze is enough. It replies once per sneeze or burst of sneezes and then waits 6 s. It does nothing else: no flip and no change to the lights or screen. It runs in the `full` profile and in the `sneeze` bench profile.

Castform listens all the time, but all processing happens on the board. Nothing is stored or sent anywhere, except during `capture_audio.py`, which sends sound only over the USB cable to your computer.

It does not listen while Castform is chiming, speaking or flipping, or for a moment afterwards, so its own sounds and motor never set it off. If a flip starts during "Bless you!", the flip starts on time and the chime plays after the words finish (under 1.5 s).

### On, off and volume

- It is **on every time Castform starts**. Pause it with **Pause until restart** on the control page or `sneeze off`. Resume with **Resume listening**, `sneeze on` or a restart.
- `sneeze volume 1` to `10` sets the reply loudness. The default of 6 matches the chimes. The setting is saved across restarts.

### Serial commands

Open Serial Monitor at 115200 baud with a newline ending (`sneeze` and `full` profiles; `help` lists them).

| Command | What it does |
|---|---|
| `bless` | Plays "Bless you!" now (not counted as a reply). |
| `sneeze` | One-line state: listening or paused, threshold, volume and replies since start. |
| `sneeze off` / `sneeze on` | Pause until the next restart / resume. |
| `sneeze watch on` / `off` | Prints a line for each loud sound it checks, with its sneeze, cough and speech scores. |
| `sneeze threshold` / `sneeze threshold 0.85` | Shows / sets how sure it must be (0.10–0.99, saved). Higher means pickier. |
| `sneeze volume 6` | Reply loudness 1–10 (saved). |
| `sneeze defaults` | Resets threshold and volume. Servo and weather settings are unchanged. |
| `sneeze selftest` | Checks the model on the board: `Self-test PASS (model …)`. |
| `capture` | Explains how to record the microphone with `capture_audio.py` (`sneeze` profile only). |

When it replies, Serial Monitor shows `Bless you! (sneeze score 0.93)`. The rare line `Sneeze helper skipped a moment of sound because the board was busy` is harmless now and then. Report it if it repeats every minute.

In `full`, the control page's status line shows `Sneeze helper ready` or `unavailable`. A **Sneeze helper** card shows whether it is listening and how many replies it has made, with **Pause until restart** / **Resume listening** and **Play "Bless you!"** buttons. Threshold and volume can be changed only from Serial Monitor.

### How it works

`sneeze_dsp.cpp` turns each 20 ms of sound into 40 frequency bands. Every 200 ms, a small neural network (about 24,000 weights, trained in `ml/sneeze/`) scores the last second as sneeze, cough, other vocal sound, speech, music or background. It checks only sounds clearly louder than the room's background, and it replies when two checks in a row score above the threshold. The same calculation runs on a PC in `tests/host/`, where tests compare it with the Python training code clip by clip.

**PC results on recordings the model never trained on.** The default threshold of 0.85 keeps false replies rare at the cost of missing some sneezes. In a quiet room it replied to about half of the recorded sneezes and to none of 3,000 coughs, laughs, sighs, sniffs and throat clears. During continuous talking it made about one false reply per 3 hours. In a deliberately harsh mix (talking, music and hundreds of coughs and laughs per hour, with no quiet), it made about one per hour. At `sneeze threshold 0.90` it made no false replies during talking in the same test and caught about 4 in 10 sneezes.

<p align="center"><img src="docs/images/sneeze-windows.jpg" alt="Two spectrogram windows of the same sneeze, 200 ms apart" width="720"></p>

**In the finished machine.** Inside the closed case the microphone hears much less, so real sneezes score lower than on the PC. The two windows above are the same played-back sneeze 200 ms apart, which scored 0.254 and 0.445. The open-house demo used `sneeze threshold 0.12`. A low threshold like that catches more sneezes but can also reply to other sounds, so check it in your own room with `sneeze watch on`. Recordings of your own room made through Castform's microphone (see below) are the best way to improve it.

The model was trained with these datasets: [VocalSound](https://github.com/YuanGongND/vocalsound) (CC BY-SA 4.0), [MUSAN](https://www.openslr.org/17/) (see its licence files), [OpenSLR 28 room impulse responses and noises](https://www.openslr.org/28/) (Apache 2.0), and [ESC-50](https://github.com/karolpiczak/ESC-50) (CC BY-NC, used only for testing). The datasets are not included in this repository.

### Computer tools (run in the repository folder)

- **Record the room through Castform's microphone.** Upload `sneeze`, close Serial Monitor, then run `python3 scripts/capture_audio.py /dev/cu.usbmodem1101 --minutes 15`. It saves `recordings/room-YYYYMMDD-HHMM.wav` (never overwriting), keeps the computer awake, shows a level bar, and keeps what it recorded if the cable or board drops. If the cable came out, press the board's reset button before recording again. **Press Enter whenever someone sneezes**. The time goes into a `.marks.txt` file next to the recording. It needs pyserial (`python3 -m pip install pyserial`). Git ignores every `recordings/` folder.
- **Record an office baseline and phone playback.** `python3 scripts/record_office.py "$CASTFORM_PORT"` records a 60 s room baseline and then a separate take while you play sneezes from a phone.
- **Use your own "Bless you!".** Record a voice memo, then run `python3 scripts/make_clip.py ~/Desktop/bless-you.m4a`. It trims the clip, removes rumble, levels the voice to chime loudness, and writes `castform_integration/bless_you_clip_local.h` and a preview (`recordings/bless-you-preview.wav`). Upload `full` again afterwards. Git ignores that file, so your voice stays on your computer. The firmware uses it whenever it is present and otherwise falls back to a placeholder computer voice. Run it on each computer you build from.

<details>
<summary><b>What to record, and the full bench test</b></summary>

### What to record

- **About 1 hour of your room** in sessions of 15–30 minutes, with Castform where it will live while you study, chat, watch TV or play music. It teaches Castform what to ignore in your room. No sneezes are needed, but press Enter if one happens. Tell roommates first.
- **Your "Bless you!"**: 3–4 separate voice memos in a quiet room, phone 20–30 cm away, friendly voice. Pick the one you like for `make_clip.py`.

### Bench test

Each step reads **Do** → **Done when** → **If it goes wrong**. You make the two test tracks on the training PC with `python -m ml.sneeze.make_test_tracks --manifest <manifest.csv> --out recordings/test-tracks` and copy them to a phone. `test-sneezes.wav` has 20 held-out sneezes 10 s apart. `must-not-trigger.wav` has coughs, laughter, talking and music. They are not in Git because they contain dataset audio.

1. **Speaker.** Upload `audio`, send `sunny`, then `rainy`. → Two different chimes, then silence. → Check the J5 amplifier and speaker wires.
2. **Upload `sneeze`.** → `Sneeze helper: listening (threshold …, volume 6).` → `the microphone did not start`: check the J9 cable. `self-test failed`: rebuild and upload.
3. **Reply sound.** Send `bless`. → You hear "Bless you!". → Adjust with `sneeze volume`.
4. **Microphone.** Send `sneeze watch on`, clap once, then talk. → A `Heard (…)` line for the clap and for talking, nothing in a quiet room. Send `sneeze watch off`. → No lines at all: check J9.
5. **Test recording.** Close Serial Monitor, run `capture_audio.py` for 1 minute while talking, and play the file. → You hear yourself clearly. → Silent or crackly: report it before going on.
6. **Model check.** Send `sneeze selftest`. → `Self-test PASS`. → Rebuild and upload.
7. **Sneeze test.** Play `test-sneezes.wav` from a phone at full volume, 1.5 m from Castform. → Count the replies. The PC scores 13 of 20 when the track is fed in directly at 0.85, and the closed case hears less. → Too few: send `sneeze watch on`, play it again and note the scores. Lowering `sneeze threshold` catches more but risks more false replies.
8. **Real sneezes.** When they happen (acted ones count), note whether it replied.
9. **Must not trigger.** Play `must-not-trigger.wav`, then 10 real coughs at 1 m, 2 minutes of talking and laughing, and 5 minutes of TV or music. → No replies. → If it replies, raise `sneeze threshold` by 0.05 and repeat.
10. **Upload `full`.** → Sunny, Rainy, button tap and hold, the control page and Auto weather work as before, and the page shows the Sneeze helper card.
11. **Pause.** Click **Pause until restart** and play a few test sneezes. → No replies. Reset the board. → It is listening again.
12. **Load test with the helper on.** Run the full-system load test above, note `loopGapMaxMs` from `status`, then reset, send `sneeze off` and run it again. → 12/12 flips both times, no "Bless you!" during flips, no resets, and `loopGapMaxMs` about the same in both runs. Each flip's OLED update takes about 25 ms, so the number itself is not a pass mark.
13. **Your own voice** (any time). Run `make_clip.py`, listen to the preview, and upload `full` again.

</details>

## Tests

All nine firmware profiles build with the pinned toolchain, and the Python and host tests pass. To run the tests, install the training requirements, which include the Zig compiler used for the host build:

```sh
python3 -m pip install -r ml/requirements.txt
python3 -m pytest ml/sneeze/tests scripts/tests -q
python3 scripts/castform.py build all
```

`ml/requirements.txt` pins a CUDA build of PyTorch. On a computer without an NVIDIA GPU, install the matching CPU build of `torch` first.

## V0.2 reference

<details>
<summary>Degree-based prototype and its code walkthrough</summary>

Castform V0.2 runs on the Seeed Studio XIAO ESP32-S3. The board hosts the control page over its own Wi-Fi network. **Sunny** commands 0°, **Rainy** commands 180°, and the slider commands angles in 5° steps. The MS18 servo gets the command, and the OLED shows the mode and commanded angle.

### Upload and test on macOS

1. Use the Week 9 Castform bench wiring with the plush and linkage detached. The MS18 signal goes to **D0 (GPIO1)**, with the tested 5 V servo supply and a shared ground. The 128 × 64 SSD1306 OLED uses **D4 (GPIO5)** for SDA, **D5 (GPIO6)** for SCL, and address **0x3C**. Use the OLED power and ground from the Castform board.
2. In Arduino IDE, use **esp32 by Espressif Systems 3.3.5**. Its Boards Manager URL is `https://espressif.github.io/arduino-esp32/package_esp32_index.json`. In Library Manager, install **Adafruit SSD1306 2.5.15** and accept its dependencies. [Seeed XIAO ESP32-S3 setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/) · [Adafruit SSD1306 release](https://github.com/adafruit/Adafruit_SSD1306/releases/tag/2.5.15)
3. Copy the `castform_v0/` sketch folder to the Mac. Attach the XIAO's Wi-Fi antenna and connect it with a USB data cable. Open `castform_v0/castform_v0.ino`, select **XIAO_ESP32S3** and its USB serial port under **Tools > Port**, then click **Upload**. The servo is commanded to the center when the board starts.
4. Join **Castform** Wi-Fi with the test passphrase `castform-test` and open `http://192.168.4.1`. The page should start at **90°**, and the OLED should show **Manual** and **90 deg**. Try a small slider move, then click **Sunny** and **Rainy**. Check that the servo moves and that the OLED and page show the expected 0° and 180° commands.
5. Set **45°** and reload the page. The page and OLED should still show 45°. Reset the XIAO, rejoin Castform Wi-Fi if needed, and reload. The board should command 90° again.

Serial Monitor at 115200 baud shows the Wi-Fi address and reports OLED or PWM initialization errors. If the serial port is missing, hold **BOOT** while plugging in the USB data cable, release **BOOT**, and select the port that appears. [Seeed bootloader instructions](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/#bootloader-mode)

### How the V0.2 code works

- `castform_v0.ino` runs on the board. Arduino calls `setup()` once to start Wi-Fi, prepare the outputs, and register the web server's routes. It then calls `loop()` repeatedly. `server.handleClient()` checks for browser requests and calls the matching function. [Read the sketch](castform_v0/castform_v0.ino)
- `control_page.h` contains the page sent to the browser. HTML defines the buttons and slider, CSS controls how they look, and JavaScript sends the user's choices back to the board. The page lives in flash as part of the firmware. [Read the control page](castform_v0/control_page.h)

#### Follow a Sunny click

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

The slider shows your selection as you drag. It sends the new angle on release and on keyboard changes. If another choice arrives while a request is in flight, `sendAngle()` remembers the newest pending choice. The browser and OLED display the command sent to the servo, which you can compare with the physical angle during the bench test.

#### Why refresh keeps the angle and reset clears it

`commandedAngle` lives in RAM, the memory the board uses while running. Refreshing reloads the browser page and asks the still-running board for that value. Pressing **RESET** or unplugging and reconnecting USB power restarts the board, so the program starts again with `commandedAngle = 90` and sends the center command to the servo.

#### Build

With the Espressif 3.3.5 board package installed, run these commands from the repository folder.

```sh
arduino-cli lib install "Adafruit SSD1306@2.5.15"
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 castform_v0
```

</details>

## Credits and license

Made by [Xiangjian (Aaron) Zeng](https://aaronzeng-cmu.github.io/) for How to Make (Almost) Anything, Fall 2026. The full write-up is on the [final project page](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/final_project/index.html).

**Made with AI assistance.** This repository was built with Claude (Anthropic) and ChatGPT Codex (OpenAI). They wrote and reviewed much of the firmware, the sneeze model's training code and the tests. They also helped with the Fusion modeling and with debugging, and they prepared this README and the release. I built and tested the hardware and made the design decisions. My [AI usage log](https://pub.cba.mit.edu/863.26/xiangjian.aaron.zeng/ai_usage.html) lists the help week by week.

- The code and the design files in this repository are released under the [MIT License](LICENSE).
- The sneeze model was trained on the third-party datasets listed under [How it works](#how-it-works). Those datasets keep their own licences.
- The chimes are short synthesized motifs from public-domain works by Grieg, Chopin and Tchaikovsky. The placeholder "Bless you!" is a Windows text-to-speech voice.
- Castform and Pokémon are trademarks of Nintendo, Creatures Inc. and GAME FREAK inc. This is a personal fan project and is not affiliated with or endorsed by them.
