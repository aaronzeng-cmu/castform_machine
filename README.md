# Castform Machine

`castform_v0` is the Arduino prototype for the Seeed Studio XIAO ESP32-S3. In V0.1, the board creates its own Wi-Fi network and serves the Castform Control page. Sunny sets 0°, Rainy sets 180°, and the slider sets any 5° increment between them. These are simulated commands stored in RAM. The page shows the angle the board accepted, and a board reset restores 90°.

## Upload and test on macOS

1. Copy the entire `castform_v0/` folder to the Mac. In Arduino IDE settings, add `https://espressif.github.io/arduino-esp32/package_esp32_index.json` to Additional Boards Manager URLs. Install **esp32 by Espressif Systems**, version **3.3.5**. [Seeed XIAO ESP32-S3 setup](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/)
2. Attach the XIAO's Wi-Fi antenna and connect the board with a USB data cable. Open `castform_v0/castform_v0.ino`, select **XIAO_ESP32S3** and the board's USB serial port under **Tools > Port**, then click **Upload**.
3. Join **Castform** Wi-Fi using the test passphrase `castform-test`. Keep that network selected and open `http://192.168.4.1`. The board also prints its address in Serial Monitor at 115200 baud.
4. Confirm **Connected** and **90°** on a fresh boot. Click **Sunny**, click **Rainy**, then set the slider to **45°**. Look for **0°**, **180°**, and **45°** in **Commanded position**. Reload and check that the page still reads **45°**.

If the serial port is missing, hold **BOOT** while plugging in the USB data cable, release **BOOT**, and select the port that appears. [Seeed bootloader instructions](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/#bootloader-mode)

## Where to make changes

- [`castform_v0.ino`](castform_v0/castform_v0.ino) starts Wi-Fi, serves the page, and stores the test angle. `GET /api/position` reads it. `POST /api/position` accepts a URL-encoded `angle` field and returns the accepted angle as JSON.
- [`control_page.h`](castform_v0/control_page.h) holds the page served by the board. The slider sends a request when its value is committed. The commanded readout updates when the board replies.

## Build and verification

Arduino CLI 1.3.1 with Espressif core 3.3.5 builds the sketch for `esp32:esp32:XIAO_ESP32S3` using this command from the repository root.

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 castform_v0
```

The Windows build passed and produced `castform_v0/build/castform_v0.ino.merged.bin` in the local checkout. The browser controls passed in Chrome against a mock HTTP endpoint. The live AP and HTTP checks are pending on the XIAO.

## Milestone

Phase A.1 is the Wi-Fi and browser check above. Once it passes on the XIAO, V0.2 adds servo and OLED control for the individual weekly assignments. V0.3 adds endpoint calibration and gradual motion. The mechanical work follows with a manual flip test, then a check that the dress falls far enough to cover the inactive plush before the arms are designed. [Networking and Communications](https://academy.cba.mit.edu/classes/networking_communications/index.html) · [Interface and Application Programming](https://academy.cba.mit.edu/classes/interface_application_programming/index.html)
