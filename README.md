# ESP32 Flight Tracker

A portable plane radar built on the Guition/Sunton JC3248W535 (ESP32-S3). It pulls live ADS-B data over Wi-Fi and draws a radar screen — with a rotating sweep, coastlines, runways, and aircraft trails; tap an aircraft to inspect its flight, or let the screen warn you when a squawk 7500/7600/7700 shows up. All it needs is Wi-Fi and a location.

The display is a 3.5" 480×320 landscape capacitive touchscreen and the firmware does everything on the ESP32 itself. On each refresh cycle (default 5 s) it queries the adsb.fi open-data API for aircraft around a configurable center point, dead-reckons their positions between fetches, and redraws the radar canvas with the coast, major-airport runways, altitude-colored markers, and position trails. Tapping an aircraft opens a detail page with altitude, speed, vertical rate, squawk, emergency state, and origin/destination pulled from adsbdb.com.

It is built on ESP-IDF with LVGL v9 and esp_wifi_manager. Once booted, connect to the `FlightTracker-Setup` access point, pick your network, and set the radar center and timezone in the settings menu. It advertises over mDNS and can be accessed by going to [http://flight-tracker.local](http://flight-tracker.local) in your browser.

This was written for [an XDA article](https://www.xda-developers.com/built-own-plane-radar-esp32-display-havent-opened-flightradar24/), then ported from its original board (WT32-SC01 Plus) onto the JC3248W535.

### Extras

- **Screen sleep**: dims the backlight off after a configurable idle timeout (never / 30s / 2min / 5min / 10min) and wakes instantly on touch. Settings → Screen sleep.
- **SD card** (optional, auto-detected — everything above still works with no card inserted):
  - A spotting logbook: one CSV row per first-seen aircraft each day, at `/sdcard/logs/YYYY-MM-DD.csv`.
  - A settings backup mirrored to `/sdcard/settings.json` on every change, restored automatically if NVS is ever empty (reflash, factory reset).
  - On-demand radar screenshots as BMP, from Settings → Radar screenshot (SD).

## Layout

- `components/board`: BSP for the JC3248W535 (AXS15231B QSPI combo LCD+touch, backlight, LVGL wiring).
- `components/ui`: LVGL screens — radar, list, detail, settings, diagnostics, setup.
- `components/adsb`: adsb.fi fetch and JSON parsing into the aircraft store.
- `components/routes`: cached origin/destination lookups from adsbdb.com.
- `components/datastore`: the thread-safe aircraft store and position trails.
- `components/net`: Wi-Fi (esp_wifi_manager), HTTPS client, SNTP, config web page.
- `components/app_settings`: NVS-backed settings (location, units, range, theme, sleep), mirrored to SD when a card is present.
- `components/sdlog`: optional microSD mount (SPI) + the spotting logbook.
- `components/flightdb`: ICAO type and airline name lookup tables.
- `components/coastline`, `components/runways`: embedded Natural Earth coastline and OurAirports runway databases.
- `components/util`: geo math and formatting helpers.
- `scripts/`: regenerate the coastline and runway C tables from upstream data.
- `main/`: entry point and the networking task (core 0; LVGL runs on core 1).

## Building

Requires [ESP-IDF v6.0](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/index.html). Then:

```
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor
```

Managed dependencies (`lvgl ^9.5`, `esp_lvgl_port ^2.8`, `esp_wifi_manager ^1.1`, `esp_lcd_axs15231b ^2.1`, and the rest) are pinned in `components/*/idf_component.yml` files and fetched automatically by `idf.py build`.

## First boot

Join the `FlightTracker-Setup` Wi-Fi access point and open `http://192.168.4.1/`. Enter your network credentials in the captive portal — nothing is hardcoded in source, credentials live only in the device's own NVS. Once connected, the radar appears at the default center (Amsterdam Schiphol); set your own latitude/longitude and UTC timezone offset at:

- on your LAN: `http://flight-tracker.local/settings`

## Hardware

Built for the Guition/Sunton JC3248W535 (ESP32-S3R8): a 3.5" 320×480 IPS panel with an AXS15231B combo LCD+capacitive-touch controller over a 4-wire QSPI bus, 8 MB octal PSRAM, 16 MB flash (factory + two OTA slots, layout in `partitions.csv`), and an onboard microSD slot (SPI, GPIO 10/11/12/13) used by `components/sdlog`.

Known quirks worth knowing if you're porting this further: the AXS15231B only supports full-refresh (no partial-window redraws on some batches) and no working hardware rotation, so the display runs LVGL's software rotation instead — and LVGL's own indev processing already rotates touch points to match, so the touch driver config must stay at the panel's native (portrait) resolution with identity swap/mirror flags, not the rotated one. See `components/board/src/board.c` for the working configuration if you hit either of these on a similar board.

## Regenerating the overlay data

`scripts/build_coastline_db.py` and `scripts/build_runway_db.py` download from Natural Earth and OurAirports respectively and rewrite the C tables under `components/coastline` and `components/runways`.