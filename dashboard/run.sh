#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
if [[ "${1:-}" == screenshot ]]; then
  shift
  exec "${PYTHON:-python3}" dashboard/screenshot.py "$@"
fi
build="$root/.dashboard-build"
mkdir -p "$build"
chmod 700 "$build"
python=${PYTHON:-python3}
cli=${ARDUINO_CLI:-arduino-cli}

clone_at() {
  local url=$1 destination=$2 commit=$3
  if [[ ! -d "$destination/.git" ]]; then
    git clone -q "$url" "$destination"
  fi
  git -C "$destination" checkout -q --detach "$commit"
}

clone_at https://github.com/bblanchon/ArduinoJson.git "$build/ArduinoJson" 733bc4ee82630c88c0a619a883cd3a206efae977
"$python" dashboard/make_fonts.py "$build/fonts.h"

case "${1:-}" in
  test|preview)
    c++ -std=c++11 -Wall -Wextra -Werror -I dashboard dashboard/tests/recovery.cpp -o "$build/recovery-test"
    "$build/recovery-test"
    c++ -std=c++11 -Wall -Wextra -Werror -I dashboard dashboard/diagnostics.cpp dashboard/tests/diagnostics.cpp -o "$build/diagnostics-test"
    "$build/diagnostics-test"
    c++ -std=c++11 -Wall -Wextra -Werror -I dashboard dashboard/tests/wifi.cpp -o "$build/wifi-test"
    "$build/wifi-test"
    c++ -std=c++11 -Wall -Wextra -Werror -I dashboard dashboard/tests/setup.cpp -o "$build/setup-test"
    "$build/setup-test"
    output="$build"
    if [[ "$1" == preview ]]; then
      case "${2:-}" in
        '') : ;;
        --firmware) output="$build/firmware-preview"; mkdir -p "$output" ;;
        *) echo "Usage: $0 preview [--firmware]" >&2; exit 2 ;;
      esac
    fi
    c++ -std=c++11 -Wall -Wextra -Werror -I dashboard -I "$build" -I "$build/ArduinoJson/src" \
      dashboard/dashboard.cpp dashboard/tide.cpp dashboard/render.cpp dashboard/tests/refresh.cpp -o "$build/refresh-test"
    if [[ "$1" == test ]]; then
      "$build/refresh-test"
      c++ -std=c++11 -Wall -Wextra -Werror -I dashboard dashboard/tests/screenshot.cpp -o "$build/screenshot-test"
      PYTHONPATH=dashboard "$python" -B dashboard/tests/test_screenshot.py "$build/screenshot-test"
    else
      "$build/refresh-test" "$output/current.pbm" "$output/unavailable.pbm" "$output/snow.pbm" \
        "$output/evening.pbm" "$output/partial.pbm" "$output/summer.pbm" \
        "$output/rising.pbm" "$output/falling.pbm" "$output/crossing.pbm" \
        "$output/weather-stale.pbm" "$output/tides-stale.pbm" "$output/expired.pbm" "$output/startup.pbm"
      "$python" - "$output" <<'PY'
import sys
from pathlib import Path
from PIL import Image
for name in ("current", "unavailable", "snow", "evening", "partial", "summer", "rising", "falling", "crossing",
             "weather-stale", "tides-stale", "expired", "startup"):
    path = Path(sys.argv[1]) / name
    image = Image.open(path.with_suffix(".pbm"))
    assert image.size == (792, 272) and image.mode == "1"
    image.save(path.with_suffix(".png"))
    print(path.with_suffix(".png"))
PY
    fi
    ;;
  build)
    umask 077
    if ! "$cli" version | awk '$2 == "Version:" && $3 == "1.2.2" {ok=1} END {exit !ok}'; then
      echo 'Firmware builds require Arduino CLI 1.2.2.' >&2
      exit 1
    fi
    if ! "$cli" core list | awk '$1 == "esp32:esp32" && $2 == "2.0.17" {ok=1} END {exit !ok}'; then
      echo 'Firmware builds require the installed esp32:esp32 core 2.0.17.' >&2
      exit 1
    fi
    clone_at https://github.com/Elecrow-RD/CrowPanel-ESP32-5.79-E-paper-HMI-Display-with-272-792.git \
      "$build/vendor" 453aa9ec9ccb94bc0c91c81c68eaeef851317aee
    clone_at https://github.com/ricmoo/QRCode.git "$build/QRCode" eafbde494979abc2445c363cc2602230bcbe299c
    case "${2:-}" in
      --example) target="$build/example"; config=dashboard/config.example.h ;;
      --example-dev) target="$build/example-dev"; config=dashboard/config.example.h ;;
      --dev) target="$build/dev"; config=dashboard/config.local.h ;;
      '') target="$build/configured"; config=dashboard/config.local.h ;;
      *) echo "Usage: $0 build [--example|--example-dev|--dev]" >&2; exit 2 ;;
    esac
    sketch="$target/dashboard"
    mkdir -p "$sketch"
    cp dashboard/tide.{h,cpp} dashboard/tide_graph.h "$sketch/"
    cp dashboard/dashboard.{ino,h,cpp} dashboard/render.{h,cpp} dashboard/saved_wifi.h \
      dashboard/{wifi_setup,home_button}.h dashboard/{setup_portal,wifi_store}.{h,cpp} "$build/fonts.h" "$sketch/"
    cp "$build/QRCode/src/"qrcode.{c,h} "$sketch/"
    cp dashboard/https.{h,cpp} dashboard/recovery.h "$sketch/"
    cp dashboard/diagnostics.{h,cpp} "$sketch/"
    version=$(git rev-parse --short=12 HEAD)
    if [[ -n $(git status --porcelain -- dashboard) ]]; then version="$version-dev"; fi
    printf '#pragma once\n#define FIRMWARE_VERSION "%s"\n' "$version" > "$sketch/firmware_version.h"
    if [[ "${2:-}" == --example-dev || "${2:-}" == --dev ]]; then
      echo '#define DEVELOPMENT_SCREENSHOT' >> "$sketch/firmware_version.h"
      cp dashboard/screenshot.h "$sketch/"
    fi
    cp "$config" "$sketch/config.local.h"
    vendor="$build/vendor/example/arduino/Examples/5.79_Global_refresh"
    for file in EPD.cpp EPD.h EPD_Init.cpp EPD_Init.h EPDfont.h spi.cpp spi.h; do
      cp "$vendor/$file" "$sketch/"
    done
    patch -s "$sketch/EPD_Init.cpp" < dashboard/panel-busy.patch
    curl -fsSL https://letsencrypt.org/certs/isrgrootx1.pem -o "$build/root-x1.pem"
    curl -fsSL https://letsencrypt.org/certs/isrg-root-x2.pem -o "$build/root-x2.pem"
    curl -fsSL https://cacerts.digicert.com/DigiCertGlobalRootG2.crt.pem -o "$build/tide.pem"
    (
      cd "$build"
      printf '%s\n' \
        '5d550643b6400d4341550a9b14aedd0b4fac33ae5deb7d8247b6b4f799c13306  tide.pem' \
        '22b557a27055b33606b6559f37703928d3e4ad79f110b407d04986e1843543d1  root-x1.pem' \
        'a13d881e11fe6df181b53841f9fa738a2d7ca9ae7be3d53c866f722b4242b013  root-x2.pem' | shasum -a 256 -c -
      {
        printf '#pragma once\nstatic const char WeatherRoots[] = R"PEM(\n'
        cat root-x1.pem root-x2.pem
        printf ')PEM";\nstatic const char TideRoot[] = R"PEM(\n'
        cat tide.pem
        printf ')PEM";\n'
      } > "$sketch/provider_roots.h"
    )
    "$cli" compile --fqbn esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=default \
      --library "$build/ArduinoJson" --build-path "$target/compile" --output-dir "$target/firmware" "$sketch"
    ;;
  *) echo "Usage: $0 test|preview [--firmware]|build [--example|--example-dev|--dev]|screenshot DEVICE OUTPUT.png" >&2; exit 2 ;;
esac
