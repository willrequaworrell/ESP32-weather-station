# First live Dashboard

The CrowPanel refreshes current weather, daily readings, coming hours, Tide Predictions, daylight, moon phase and local time directly. The [B1 Dashboard](../docs/dashboard/b1.png) puts sunrise, sunset and moon phase alongside four forecast slots on the 792 × 272 monochrome panel. No synthetic readings appear on the device.

`Updated` marks the last weather download that supplied a usable field, not a redraw, report timestamp or NOAA request. Before a useful weather download, the bare date/time is local display time. The center is for exceptions only. Without synchronized time the Dashboard withholds readings and HTTPS; a cold offline boot needs an SNTP sync before even saved predictions are safe to show.

## Unattended operation

- On boot or successful phone setup, the connected loading screen stays visible through clock synchronization and the first data fetch. The clock wait ends on disconnect or 60 seconds from startup loading (including Wi-Fi connection time); HTTPS has separate deadlines. If time arrives later the station refreshes automatically. Serial logs report startup Wi-Fi and clock milestones in milliseconds since boot and the duration of each refresh before drawing.
- `config::RefreshSeconds` defaults to 300 (60–3600). A five-minute weather check balances model cadence and wall-powered e-paper use. The panel redraws at most five minutes apart under normal conditions (sooner for shorter settings, provider deadlines, reconnection or initial synchronization), then sleeps its controller; the ESP32 stays awake. Attempts run serially; network waits can delay presentation. Each provider retries independently after 5, 10, 20, 40 then 60 minutes. Offline ticks don't spend retries.
- Age each current field by numeric Unix `current.time` with `current_units.time` set to `unixtime`; reject missing, malformed and future timestamps. Mark displayed current fields delayed at 30 minutes and replace them with dashes at 60 minutes. A partial response keeps valid earlier fields at their original report times. Daily fields are retained for today and tomorrow and selected by local date; forecast slots only reuse readings for the exact same timestamp. Keep weather in RAM only.
- Sakonnet predictions change slowly. Recheck every six hours or when coverage runs out. Keep showing overdue predictions as stale only with four hours of history, the full graph through its last sample, and both future turns. Save only the validated public samples, UTC turns and fetch epoch in one versioned, checksummed NVS blob (`coastal/predictions`, under 1 KiB). Bump the station/version tag on station, units, window or encoding changes. Ignore missing, damaged, future or exhausted records. Recompute all labels, marker and Tide Status after restart; never persist derived display values. Storage failure doesn't prevent RAM use.

## Provider contract

### Tide Predictions

Use NOAA CO-OPS **Sakonnet, RI (8450768)** at the ocean entrance to the same river as Fogland Beach. This is a regional forecast, not beach-specific timing or observed water level. The [station inventory](https://api.tidesandcurrents.noaa.gov/mdapi/prod/webapi/stations.json?type=tidepredictions) lists Sakonnet at 41.465, −71.1933. [Sakonnet](https://api.tidesandcurrents.noaa.gov/mdapi/prod/webapi/stations/8450768/tidepredoffsets.json) is a harmonic reference station; nearer [The Glen](https://api.tidesandcurrents.noaa.gov/mdapi/prod/webapi/stations/8451301/tidepredoffsets.json) is subordinate to Newport and only supplies high/low predictions. Using Sakonnet for both avoids mixing stations or fabricating intermediate heights. Changing weather coordinates does not move this station.

Verified December 15, 2026 against the [Data API](https://api.tidesandcurrents.noaa.gov/api/prod/) and these two public, keyless requests (responses saved as formatted JSON under `tests/`):

```sh
for interval in 15 hilo; do
  curl -fsS "https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?product=predictions&application=FoglandDashboard&begin_date=20261031%2018:00&range=48&datum=MLLW&station=8450768&time_zone=gmt&units=english&format=json&interval=$interval"
done
```

`predictions[].t` is UTC to the minute, `v` is feet relative to Mean Lower Low Water, and `type` is H or L for events. From 18:00 UTC the previous day, 48 hours give 193 quarter-hour samples including both endpoints and room for both next turns even late in the UTC day. The 18-hour plot joins samples, filling only elapsed forecasts. The event minute marks the turn; next times are strictly future. Local labels use the configured Eastern rules, with weekday for tomorrow and EDT/EST for repeated hours. Run `./dashboard/run.sh preview` to inspect `.dashboard-build/rising.png`, `falling.png` and `crossing.png` across the November clock change.

NOAA limits interval predictions to one year and high/low to ten years per query. It throttles by load rather than promising a fixed quota and recommends spacing calls. Two serial requests every six hours mean eight/day normally. The device caps each tide body at 12 KiB and uses the same timeouts as weather. The observed TLS chain ends at [DigiCert Global Root G2](https://cacerts.digicert.com/DigiCertGlobalRootG2.crt.pem); the build checks its SHA-256 before embedding it. Recheck the chain on TLS failures.

### Weather

Weather data by [Open-Meteo](https://open-meteo.com/), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The Dashboard rounds readings and converts conditions and lunar phase to icons.

Open-Meteo's [Forecast API](https://open-meteo.com/en/docs) meets the current and planned weather needs, without a key or backend for this personal household project. Verified against the primary documentation and a request at public test coordinates (not Home Location) on December 9, 2026:

- `GET https://api.open-meteo.com/v1/forecast` with `latitude`, `longitude`, `current=temperature_2m,weather_code,is_day,wind_speed_10m,wind_direction_10m`, `temperature_unit=fahrenheit`. The response contains `current_units.temperature_2m` (`°F`), and numeric `current.temperature_2m`, `weather_code` (WMO interpretation code), `is_day` (0/1). Current conditions are model-derived, based on 15-minute model data; not measurements at the house. The Dashboard rounds Fahrenheit to a whole degree and groups WMO codes into concise conditions and monochrome icons. Missing, invalid or unknown values are unavailable.
- The same request uses `wind_speed_unit=mph` (response `mp/h`), a 16-point wind-from compass, `daily=temperature_2m_max,temperature_2m_min,uv_index_max,sunrise,sunset,moon_phase`, `forecast_days=2` and `timezone=auto`. Open-Meteo selects the local zone from the Home Location coordinates; set the device’s POSIX `TimeZone` to match. Daily timestamps use Unix seconds. Match the local calendar day near noon to tolerate DST shifts, and convert sunrise and sunset at their actual instants. Sunrise and sunset both stay on the current local date until midnight. The optional `moon_phase` is a cycle fraction (0/1 new, 0.25 first quarter, 0.5 full, 0.75 last quarter), not illumination. Missing or invalid readings show a dash without affecting weather freshness. Peak UV is rounded before assigning risk (3 Moderate, 6 High, 8 Very high, 11 Extreme). Without synchronized time daily fields remain unavailable.
- The same request adds `hourly=temperature_2m,weather_code,is_day&timeformat=unixtime`. Match exact Unix timestamps every three elapsed hours from midnight Eastern Standard Time (05:00 UTC), strictly after refresh time. Local labels shift by one hour during daylight saving time without changing the underlying grid. Missing samples stay unavailable; `?` means the condition is unknown.
- [Pricing](https://open-meteo.com/en/pricing) and [terms](https://open-meteo.com/en/terms): free access for non-commercial use, up to 10,000 calls/day, no uptime guarantee. A default five-minute cadence is at most 288 requests/day under normal continuous operation, appropriate for current model data. Check current provider terms before changing cadence or using commercially.

### HTTPS and timeouts

The build verifies the checksums of [ISRG Root X1 and X2](https://letsencrypt.org/certificates/). On December 15, 2026, the host verified `api.open-meteo.com` through YE1 → Root YE cross-signed by X2 → X2, with a further cross-sign to X1. The firmware depends on the server supplying a chain to one of these anchors. A chain ending only at self-signed Root YE would fail closed. Before changing roots, inspect the served chain with `openssl s_client -connect api.open-meteo.com:443 -servername api.open-meteo.com -showcerts </dev/null`, verify the issuer's published roots and checksums, and retest on the device. Never disable certificate or hostname verification.

Reconnection can delay a scheduled refresh by up to 15 seconds per network (including rejected credentials). See **Stalls and recovery** for the HTTPS phase deadlines. The body cap is 4 KiB for weather and 12 KiB per NOAA response. Failures leave applicable cached data visible or show unavailable. Serial reports connectivity, HTTP failures, provider state and retry timing without coordinates, URLs, response bodies or credentials.

## Diagnostics and wall-power soak

Briefly press and release MENU to show Station diagnostics. Short-press again to return to the Dashboard. Holds of three seconds or longer do not open or close diagnostics; that gesture is reserved for setup (#19). The button is sampled while other work runs, but the screen changes when the current firmware operation yields (#24 covers bounded waits).

For the wall-power soak, photograph diagnostics at the start, at regular intervals (for example daily), after an outage and at the end. Return to the Dashboard between readings. Compare uptime and the firmware build ID first: a restart resets uptime, heap minimum and counters. With the same boot, compare free internal heap and the largest free internal block at similar points in the refresh cycle, watch for a falling minimum, and compare the last and maximum HTTPS durations and request counts by provider. The NOAA count includes each response requested (not each logical tide refresh). Panel counts exclude the initial clear and count Dashboard and diagnostics draws separately. There is no stored history: the photos are the trend record, no computer required.

Last Update shows the latest complete weather refresh and the latest validated NOAA prediction fetch (including a restored tide cache), not report age. Last time sync records the most recent SNTP notification since boot. The firmware update failure flag is an optional input for future update handling; no OTA is enabled. Diagnostics use only numeric measurements, build ID and fixed messages, never SSIDs, passwords, URLs or update error text.

On the device (#7 / #29), confirm MENU is the expected physical control, check short/long presses and return, photograph the panel for legibility, and compare snapshots during an outage and after recovery. Verify neither the photos nor serial capture disclose credentials.

## Configuration and build (macOS)

Reuse the toolchain from the [panel demo](../prototypes/panel-demo/README.md): Arduino CLI 1.2.2, ESP32 Arduino core 2.0.17 and Python. The script pins the same Elecrow vendor commit and ArduinoJson 7.4.2 (commit `733bc4ee82630c88c0a619a883cd3a206efae977`). It generates the font atlas from macOS Arial / Arial Bold (as in revision H) with Pillow 13.0.0. If using the existing isolated CLI install, export its `ARDUINO_DIRECTORIES_*` variables and set `ARDUINO_CLI` to the executable path.

Firmware builds reject other CLI or installed core versions. All modes check the generated atlas against the tested SHA-256 in `make_fonts.py` before writing it. If it differs, check the local fonts and Pillow version. Only update the digest after inspecting all previews and confirming panel legibility. Do not redistribute the fonts or generated atlas.

From the repository root:

```sh
python3 -m venv .dashboard-build/venv
.dashboard-build/venv/bin/pip install Pillow==13.0.0
export PYTHON="$PWD/.dashboard-build/venv/bin/python"
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@2.0.17 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
./dashboard/run.sh test
./dashboard/run.sh preview
./dashboard/run.sh build --example
```

`test` uses the real Dashboard refresh with synthetic weather, recorded NOAA responses and controlled clocks, with no provider requests. `preview` runs the same tests and writes native monochrome PNGs under `.dashboard-build/` through the firmware renderer, including `weather-stale.png`, `tides-stale.png`, `expired.png` and `startup.png`. Use `preview --firmware` for the same layout under `.dashboard-build/firmware-preview/`. Both modes use sample data marked Fixture; neither accesses the panel. The first invocation fetches pinned dependencies; subsequent host runs work offline. `build --example` compiles the actual network-enabled sketch using placeholder configuration, for verification only; do not upload it.

`./dashboard/run.sh build --example-dev` verifies the development build with placeholder configuration. `./dashboard/run.sh build --dev` uses `dashboard/config.local.h` and writes to `.dashboard-build/dev/firmware/`. All builds use the same layout. Plain `build` writes to a separate configured directory.

### USB screenshot (development builds only)

Install Pillow and pyserial in the Python environment used by `run.sh`. Close the serial monitor, then run `./dashboard/run.sh screenshot DEVICE .dashboard-build/screen.png` with the explicit USB serial device path. The command opens at 115200 baud, then deasserts RTS before DTR to avoid resetting the board on macOS. It does not scan ports.

The 792 × 272 monochrome PNG shows the last completed Dashboard, diagnostics or loading bitmap, not a new render or a photo of the panel. Wi-Fi setup blocks capture until a safe screen completes. Development firmware reserves two frames in PSRAM. Transfer normally takes about six seconds; unrelated log lines are ignored. On interruption, missing data or checksum failure, retry. The receiver times out after 15 seconds and writes only validated frames. Normal and `--example` firmware omit capture entirely.

Example and configured builds have separate sketches, compiler caches and outputs. `build --example` writes `.dashboard-build/example/firmware/dashboard.ino.bin` only for verification. The upload candidate is `.dashboard-build/configured/firmware/dashboard.ino.bin` after a successful configured build. Ignore any legacy `.dashboard-build/firmware/` output: it may contain an example image.

For a configured build:

```sh
umask 077
cp dashboard/config.example.h dashboard/config.local.h
# Edit config.local.h privately; do not paste the values into logs or issues.
./dashboard/run.sh build
```

Wi-Fi credentials are no longer firmware configuration. Remove legacy `WifiSsid` / `WifiPassword` or `WifiNetworks` declarations from older local configs before any configured build. The station stores one validated network in its `saved-wifi` NVS namespace, separate from firmware and the tide cache. An app-only update does not erase existing NVS. Multi-network management is tracked in #20.

With Saved Wi-Fi, the station reconnects on boot and retries after outages without opening Wi-Fi Setup. Hold MENU (GPIO 2) for three seconds to open setup. During setup, tap MENU or select Cancel setup on the phone to return to the previous network. Only a connection to the selected network with an assigned IP address replaces the one saved network. Internet access is not required. A rejected password or idle timeout leaves the saved entry unchanged.

### First-use iPhone verification (#7, outstanding)

The temporary network is named `Worrell Weather-` followed by eight random hex digits. After saving or canceling from the phone, the station serves a confirmation for five seconds before disconnecting the phone. MENU cancellation remains immediate. The panel shows startup progress during the first refresh. The setup screen uses ricmoo/QRCode, pinned by commit in `run.sh`; the portal itself has no external dependencies.

Use a station with empty Saved Wi-Fi and USB wall power. Do not erase a household's saved entry just to run the checklist.

1. Scan the panel QR with iPhone Camera, tap Join, and confirm the temporary network requires its displayed password. Note whether iOS opens the setup page automatically.
2. Test the fallback independently: join from Settings → Wi-Fi using the displayed name and password, then open `http://192.168.4.1/` in Safari. Confirm the page works without external resources.
3. Use a 2.4 GHz network you control and try a wrong password. After 15 seconds, check for a failure on both the panel and phone, with a scannable QR and retry available. Cancel and verify the prior connection returns without an uptime reset. Repeat with the other cancel control. Then retry with the correct password and confirm the Setup Network closes and the Dashboard replaces the setup screen. Repeat with the router's internet uplink unavailable, then restore internet and confirm the Dashboard recovers without repeating setup.
4. Power-cycle and confirm automatic reconnection without setup. Turn off the router and confirm setup does not start; restore it and check recovery.
   While the router is off, verify a three-second Home hold opens setup after any in-flight refresh or reconnect finishes. During a failed join, also check whether the ESP32's shared AP/station radio disconnects the iPhone when changing channels; if it does, rejoin the Setup Network and verify that the retry page is reachable.
5. With an empty station, leave setup idle for ten minutes and verify that the AP closes and the panel explains how to restart. Verify short press does not open setup, a three-second Home hold does, and a power cycle from this empty state opens it again. Also verify the hold while connected. Check QR readability and the manual text on the real panel; avoid sharing photos that show a live setup secret.

Wi-Fi selection never changes the Home Location. Set fixed latitude/longitude in decimal degrees, the public neighborhood-level `HomeLocation` label (short enough to fit the header), `TimeZone` as a POSIX TZ rule, and `RefreshSeconds` (60–86400). The default `EST5EDT,M3.2.0/2,M11.1.0/2` represents America/New_York with US daylight saving transitions. The device uses SNTP UTC and formats local time from the TZ rule. Use the provider's IANA timezone for future forecast queries. Do not commit `config.local.h`, the generated `.dashboard-build/` tree, firmware images, or compiler logs from a private build: the binary embeds configuration. Both paths are ignored; the build folder is owner-only. Build with `--example` for review and CI.

## Physical upload and recovery — orchestrator only

The sketch uses the pinned vendor driver and the demo's landscape rotation, mapping the native 792-column bitmap to the controller's 800-column buffer. After each successful refresh it sleeps the panel controller. Arduino's `default_8MB` setting is used only for compilation; **do not upload the generated bootloader or partition table**. The actual tested panel has its own factory layout, with the application starting at `0x10000`.

### Stalls and recovery (#24)

- The Dashboard worker owns Wi-Fi reconnect, setup, fetches, and panel I/O. A timer samples MENU. The Arduino loop monitors the worker heartbeat and samples MENU if the timer is unavailable.
- Per HTTPS request: target 10 seconds for connection (including TLS), 10 seconds for request write and response headers, and 15 seconds for the body. Deadlines do not slide when bytes trickle in. The pinned SDK can spend time in its synchronous DNS lookup or a connect poll before returning to the deadline check. Weather and NOAA use separate request budgets; NOAA may make two requests. A failed response cannot replace the last good data. No redirect or unverified TLS fallback is allowed.
- A panel transaction has a shared 10-second BUSY deadline. The driver aborts the transaction and retries through hardware reset on the next scheduled refresh. A panel timeout does not reset the ESP32.
- The Dashboard watchdog requests one restart after 180 seconds without a worker checkpoint. An RTC marker suppresses another application-watchdog restart until a cold boot or a checkpoint less than two seconds old after 10 minutes of uptime. If the worker hangs again before re-arming, it stays stopped rather than repeatedly rebooting. This does not replace the ESP32's built-in watchdogs or prove recovery from a system-wide failure. Ordinary timeouts count as completed work, not hangs.

Record controlled hardware results alongside #7 before declaring the station gift-ready. With a separate test build and public fixtures, stall each provider independently at connect, headers and body; check that the other provider still updates and controls stay responsive. Repeat with slow responses inside and across the budgets, and with Wi-Fi or internet down. Simulate BUSY held active, then released; check that refresh aborts without a reboot and that the next refresh redraws. Inject a yielding worker hang; check one restart, no repeated application restart if the hang persists, and re-arming after healthy uptime. Remove all fault injection before the wall-power soak. No hardware checks have been run for this change.

The network-enabled app is larger than the static demo, so the existing 512 KiB original backup is insufficient to recover the entire app write region. Before any upload:

1. Identify the actual USB port, chip, flash size and partition table using the read-only inspection workflow in the panel-demo documentation. Confirm the factory app partition offset and size from the device table, not Arduino's build maximum. Preserve the existing original backup.
2. Calculate the new application binary size and round it up to a 4096-byte sector boundary. Confirm that the entire range starting at the verified app offset fits the actual app partition. If not, stop; do not repartition.
3. Privately back up and verify the complete pre-upgrade 8 MB flash (or at least the entire sector-rounded write region plus bootloader and partition table). Use 115200 baud as in the demo, keep the backup off git, and verify its size/hash. Confirm recovery is possible before proceeding.
4. Only after the orchestrator authorizes physical acceptance, write **only** `.dashboard-build/configured/firmware/dashboard.ino.bin` at the verified app offset using the demo's `esptool.py ... write_flash` command. Never use a generic Arduino upload or erase-all. Restore the exact changed app sectors from the pre-upgrade backup at the same verified offset to undo the upload; the original demo backup can subsequently restore the original demo-modified sectors. Do not overwrite either backup.

Physical acceptance still needs the real configured build, successful Wi-Fi and provider access (including ESP32 TLS validation and complete chunked response reads), synchronized local time, correct panel geometry/legibility, a second automatic refresh, wall USB operation and recovery after network/power loss. No device is flashed by the scripts. The orchestrator owns these checks.
