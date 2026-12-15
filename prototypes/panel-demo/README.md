# Physical dashboard prototype

Static, disposable firmware for the Elecrow CrowPanel ESP32 5.79-inch monochrome e-paper HMI. It renders `../coastal-rolling.svg` at 792 × 272 pixels, with a sample-data label, then puts the display controller to sleep. It does not use Wi-Fi or fetch live data. Revision H removes the tide-status badge, compacts the four forecast slots, enlarges the daylight readings and adds today's predicted peak UV index with its category. In production, the four forecast slots should roll forward in three-hour increments across midnight, and sunrise and sunset should stay on today until local midnight. The demo is a single static snapshot.

## Build on macOS

Tested with Arduino CLI 1.2.2, Espressif Arduino core 2.0.17, esptool 4.8.1, and Google Chrome installed in `/Applications`. From the repository root:

```sh
work=$(mktemp -d /tmp/fogland-panel.XXXXXX)
export ARDUINO_DIRECTORIES_DATA="$work/arduino-data"
export ARDUINO_DIRECTORIES_DOWNLOADS="$work/arduino-downloads"
export ARDUINO_DIRECTORIES_USER="$work/arduino-user"
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@2.0.17 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
python3 -m venv "$work/venv"
"$work/venv/bin/pip" install Pillow esptool==4.8.1
git clone https://github.com/Elecrow-RD/CrowPanel-ESP32-5.79-E-paper-HMI-Display-with-272-792.git "$work/vendor"
git -C "$work/vendor" checkout --detach 453aa9ec9ccb94bc0c91c81c68eaeef851317aee
mkdir "$work/panel-demo"
vendor="$work/vendor/example/arduino/Examples/5.79_Global_refresh"
for file in EPD.cpp EPD.h EPD_Init.cpp EPD_Init.h EPDfont.h spi.cpp spi.h; do
  cp "$vendor/$file" "$work/panel-demo/"
done
cp prototypes/panel-demo/panel-demo.ino "$work/panel-demo/"
"$work/venv/bin/python" prototypes/panel-demo/make_bitmap.py "$work/panel-demo"
arduino-cli compile --fqbn esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=default --output-dir "$work/build" "$work/panel-demo"
```

Inspect `$work/panel-demo/dashboard.png` before uploading. The driver maps the visible 792 columns to its 800-column framebuffer, accounting for the hidden gap between the two display controllers.

## Upload and recovery

The tested device has 8 MB flash, 8 MB PSRAM and an original application partition at `0x10000`. Its factory partition table differs from Arduino's `default_8MB`; keep the original partition table and bootloader for this demo. On another device, verify the partition layout first. Connect over USB and identify the port using `arduino-cli board list`.

For the first upload on December 9, 2026, a 512 KiB backup of the original flash starting at `0x0` was saved privately in `~/ESP32-weather-station-backups/`. The demo app occupied only `0x10000` through `0x59fff` (including sector rounding). The backup covers that entire region, not the whole flash. Keep the original backup; do not replace it with a backup of the demo firmware. For later builds, check that the app's sector-rounded end fits within the original backed-up range and application partition before writing. Higher baud rates failed during backup, so use 115200.

```sh
port=/dev/cu.usbserial-11230 # replace if the port changes
"$work/venv/bin/esptool.py" --chip esp32s3 --port "$port" --baud 115200 write_flash 0x10000 "$work/build/panel-demo.ino.bin"
```

To undo this specific first upload, extract exactly the app sectors from the saved original backup, then write them back at `0x10000` (do not erase the entire flash):

```sh
backup="$HOME/ESP32-weather-station-backups/crowpanel-before-prototype-region-20261209-135153.bin"
dd if="$backup" of="$work/original-app-region.bin" bs=4096 skip=16 count=74
"$work/venv/bin/esptool.py" --chip esp32s3 --port "$port" --baud 115200 write_flash 0x10000 "$work/original-app-region.bin"
```

The vendor repository also includes factory firmware and recovery instructions under `factory_firmware/` if a full factory restoration is needed.

## Verification

The demo compiled, flashed with matching hash, booted and emitted `Fogland demo: dashboard refresh complete` over serial at 115200 on December 9, 2026. The actual physical image and viewing-distance legibility still need human confirmation. The panel should retain the static picture after USB power is removed; live updates will need power and a network connection in the production application.
