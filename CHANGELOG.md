<!-- esp32-S3-ws4-caravan v1.2.1 -->
# Changelog

The version is set by `FW_VERSION` in `app.h` and shown in Settings → Device → About,
on the web page and in the first log line at every start. Every file carries it on its
first line; `python3 tools/set_version.py <version>` changes it everywhere. Every change
gets an entry, newest first.

Versions are numbered **1.MINOR.PATCH**: fixes raise the last number (1.0.1, 1.0.2 ...),
new features raise the middle one and reset the last (1.1.0, 1.2.0 ...).

## 1.2.1 — 2026-12-03

- **"Log memory, CPU and battery" is kept over a restart** (Settings → Device → Debug). It was
  switched off again at every start, so the `BATT:` lines for testing battery mode could not
  include a restart. Switching it on or off is now logged.
- **Battery mode on a charger or after starting on the battery**: the board now also sees it is
  running on the LiPo when there is no computer on the USB port. A 12V USB charger gives no
  signal, and a board started with the power button had never seen external power go, so it
  kept showing "12V". The battery is now judged by the median of the last minute's readings
  (they jump by up to 80 mV), checked every 5 s instead of 10: below 4.12 V with the charger
  idle means nothing is charging it, so it runs the board (on USB the charger tops it up again
  at about 4.1 V, and its status line then says charging); a fall of more than 0.06 V within
  three minutes counts too. A computer leaving the USB port still switches at once.
- The battery percentage and the banner use the same median, so they no longer jump about.
- Going onto the battery no longer logs "WiFi: connection lost, reconnecting": WiFi is switched
  off on purpose then, and the log and the WiFi card now say so.

## 1.2.0 — 2026-12-03

- **Weather tab without the clock**: the time and date are gone (the start page and the screen
  saver have them). In their place a 64 px weather symbol in its own colour, sun or moon by
  today's sunrise and sunset, with the description, high and low and feels-like beside it; a
  row with wind and its direction (N, NE ... in Swedish N, NO ...), humidity, and sunrise and
  sunset; and four day cards (today and three days ahead) with a 40 px symbol, high and low,
  rain in mm (blue when there is some) and the day's strongest wind.
- The weather request also asks Open-Meteo for the wind direction, each day's rain, strongest
  wind and its main direction. `/json` gains `code`, `is_day`, `wind_dir`, `sunrise`, `sunset`,
  and each forecast day `code`, `rain`, `wind`, `wind_dir`; the forecast now starts with today.
- **Web page**: the weather card shows the same symbols (drawn as small SVGs), the same row
  and the four day cards.
- **Power symbol** next to the WiFi signal on the start page and under the SOC bar on the
  screen saver: a flash and "12V" (`EXT_POWER_TEXT` in `app.h`) on external power, a battery
  and its charge in orange while on the LiPo, red below 20 %.
- `font_weather.c` now holds the symbols in 24, 40 and 64 px (`tools/gen_font_weather.py`).
- The screenshot tool has a `lipo` mode: the start page and screen saver as on the battery.

## 1.1.0 — 2026-12-03

From Waveshare's V4.0 schematic (now in their repository), an ESPHome issue about the touch chip
and an ESPHome board file for V4 (see BOARD_NOTES.md, "From the V4.0 schematic").

- **The power button works**: a double press switches the board off (on battery the power is
  cut; on USB power the board sleeps until the button is pressed again), a single press wakes
  the screen. The button is read on GPIO16.
- **The charger tells the board when it charges**: the ETA6098's status line (CH32 EXIO0) is
  read and shown in Settings → Device → Power ("Charger: charging / not charging"). While it
  says "charging" the board is never taken to be on battery, and a change to "charging" ends
  battery mode. The battery line in the performance log shows it too, with the power button.
- **An empty battery now switches the board off** (SYS_EN released) instead of deep sleep,
  which still drew current; the power button starts it again.
- **"Probe card" can no longer switch off a battery-powered board**: it used to try every
  expander bit, SYS_EN (the battery power switch) among them, and both directions. SYS_EN
  now always stays on, and chip select is tried on EXIO4 first, where the schematic has it.
- **Touch chip check at start**: the GT911's configuration is read after reset; if it came up
  empty (which leaves the screen without touch), it is reset again with Waveshare's timing
  (200 ms reset, 300 ms wait), up to twice.
- The dimmest backlight steps stop at 247 (255 is fully off), as in the ESPHome V4 board file.
- Removed the SW6106 keep-alive: the V4.0 board has an ETA6098 charger and no SW6106.
- **README**: what's new in 1.1, a Power and battery section (battery mode, how the board knows it lost power, the power button, shutting down, the red LED), power notes from the V4.0 schematic and four new troubleshooting rows. Repeated paragraphs gathered into one Web page section.

## 1.0.2 — 2026-11-05

- Watchdog: the "battery monitor" step is split into its parts (the I2C read from the CH32
  chip, the USB check, writing the log line), so a restart message names the exact step.
  It restarted the board once with "stuck in 'battery monitor' for 30 s".
- An SD-card mount attempt (once a minute while the card is missing) no longer counts as a
  hang, and a log line that takes more than 2 s to reach the card is noted in /log.

## 1.0.1 — 2026-11-03

- **Unplugging USB-C goes straight onto the LiPo.** Battery mode used to start only after
  the cell voltage had fallen below 4.05 V twice (and never in the first two minutes), so
  with a full cell it could take a long time. It now starts at once when a computer's USB
  connection disappears, within about 20 s when a charger is pulled (the voltage drops
  clearly), and otherwise by the old rule. The cell is read every 10 s instead of 20 s.
  Power is back when a USB host appears or the voltage climbs clearly above the lowest it
  reached on the battery; a full cell reading 4.15 V no longer counts as "charging".
- **"Keep running on the battery" is on by default** (a board without a LiPo is not
  affected), so it survives a full reset.
- On the battery, Bluetooth scans every 6 minutes (the longest interval) instead of 5.
- The log says why the board went onto the battery and back.

## 1.0.0 — 2026-10-08 — first release

Everything below "Development builds" is in this release. New since the last build:

- **Start page: a weather symbol** top left, opposite the WiFi signal: sun or moon, clouds,
  rain, showers, snow, fog or thunder in its own colour, with the outside temperature. Night
  symbols follow today's sunrise and sunset (now fetched with the weather). The symbols are
  Font Awesome Free (`font_weather.c`, made by `tools/gen_font_weather.py`, about 4 kB).
- **Start page bottom bar: only the RuuviTags**, three columns with the temperature over the
  name. The outside temperature moved up beside the weather symbol and the relay count is gone;
  with no tags added the bar is hidden.
- **Settings cards fold.** Each card starts folded, showing only its heading with an arrow
  on the right; a tap on the heading opens it (and scrolls it into view), another tap folds
  it again. A Settings page is now a short list of headings instead of several screens.
  (`sections_start_open` in `ui_common.cpp`; the screenshot tool shows them open.)
- **Scan finds networks again when the saved one is out of range.** While the board kept
  trying to join a network that wasn't there (reason 201, "network not found", over and
  over), the radio was never free and Scan found nothing; only a full reset helped. A scan
  now stops those attempts first, and then the remembered networks are tried again.
- **WiFi remembers up to 5 networks** (home and the caravan, say). Each network that
  connects is remembered with its password, most recent first. At start, and a minute after
  a failed attempt or a lost connection, the board scans and joins the strongest remembered
  network in range. Picking a remembered network in Settings fills in its password, and
  **Leave** removes it. The list is kept in flash ("wifis") and in the settings backup; a
  board with only one saved network starts its list with that one.
- **A mistyped Victron key now shows as "Wrong key"** instead of nonsense values. The
  advertisement only carries the key's first byte, so a key right at the start but wrong
  further on decrypted to random numbers (an AC charger showing 7324 W at 60 V and 120 A,
  state Unknown). Three nonsense records in a row now mark the device "Wrong key", and the
  log says to check its encryption key.
- **WiFi finds routers on channel 12 and 13.** The board was in WiFi's "world safe"
  mode, which searches channels 1-11 properly, so a network on 12 or 13 (allowed in
  Sweden and the rest of Europe) never showed up. The country is now set to Sweden
  (`WIFI_COUNTRY` in `app.h`), giving channels 1-13.
  A WiFi scan now logs each network with its channel and signal, and how many are hidden.
- **Power tab: a History button** top right, opening the same history screen as tapping a
  tile (solar and consumption per hour or per day).
- Tested with NimBLE-Arduino 2.5.2 (fixes for connections and remote reads); the README
  now names it.
- README: GFX Library for Arduino 1.6 or later is now strongly recommended, with the memory
  measured on the board (104 kB free after WiFi instead of 45 kB), and what to do if the
  picture shifts with the smaller bounce buffers.
- **Settings scroll without opening the keyboard.** The keyboard opened as soon as a finger
  landed on a text field, also when the finger went on to scroll the page. It now opens
  only on a tap.
- **On the LiPo, Bluetooth keeps reading the sensors**: one scan every 5 minutes (5 s long,
  with the radio to itself since WiFi is off) instead of switching Bluetooth off, so Victron
  and RuuviTag values stay current. With Settings open it still scans every 10 s.
  Shelly and the battery BMS don't connect while on the LiPo.
- **Battery mode no longer looks switched off.** Going onto the LiPo dimmed the main screen
  to 10% directly, and nothing brought it back: touches went to the dark screen, so the
  board seemed dead until the screen saver happened to take over. It now shows the screen
  saver straight away (dim clock and the "Running on battery" banner); a tap brings the
  screen back at full brightness and it dims again after 30 s without touch.
- The Ruuvi tab on the display is called **Temp** (the full word doesn't fit beside the
  other tabs here; the mini, with fewer tabs, says Temperature), and with no tags added it
  says "No sensors added."
- **Settings → Device → Debug**, with the **Serial monitor** switch: off by default, and
  then only faults (errors and warnings) go to USB serial. Switched on, everything goes there
  as well. The web page's `/log` and the SD card log always get everything. The switch is
  saved and read first thing at start-up, so the boot lines follow it; ESP-IDF's own
  messages follow it too. **Log memory, CPU and battery** moved here from Power.
- License: Creative Commons Attribution-NonCommercial 4.0 (CC BY-NC 4.0), in
  `LICENSE.md`, the README, the main source files, Settings → Device → About and the web page,
  with a note that the code was written with the help of Claude (Anthropic's AI).
- The CPU is no longer slowed to 80 MHz under the screen saver or in battery mode, and
  the "Slow the CPU while the screen sleeps" switch is gone: the board froze (display and
  web page) soon after slowing down. The screen saver still dims the backlight.
- **The web server is new** (`web_http.cpp`), because the page loaded once and then
  stopped answering, and could freeze the display. Arduino's WebServer serves one
  connection at a time and waits on it: a browser's spare connection that sends nothing
  held it for 5 s, and a phone that went to sleep halfway through a reply for 10 s per
  piece. The new one handles six connections at once, only ever sends what the network
  takes without waiting, and drops connections that stall. When lwIP is short of memory
  for a moment it tries again instead of giving up (the first version did, and the page
  arrived cut off after 1436 bytes), and it lets the browser close the connection, so
  nothing still on its way is lost.
- **The web page is new**: one fixed file (`web_page.h`) that loads `/json` every 30 s and
  draws itself, so the board builds only a few kB of JSON per update instead of the whole
  page. It adapts to phone, tablet and PC, says when the board doesn't answer and keeps the
  last values, and pauses while the browser tab is hidden. `/json` has the charts' history
  and more fields; the old fields are unchanged. `tools/webpreview` runs it on a PC.
- Web page layout: cards fill the gaps in the grid instead of leaving holes, "Last 10
  minutes" takes the full width only with two or more charts.
- The web page follows the display's language (Settings → Device → Language): its texts
  come from the new `/lang` and the same `.po` files as the display (`tools/i18n.py` finds
  the page's `T("...")` texts), and `/json` sends the date, weather, Victron types and
  states and schedule days in it. The login, file list and log pages are translated too.
  Before, the page was English with a Swedish date and warnings.
- A watchdog: if the main loop (screen, web page and most services) stops for 30 s, the
  board restarts, and the first log lines after the restart say where it was stuck. A
  crash, brown-out or hardware watchdog reset is logged at start-up too.
- Renaming the web page (Settings → Connect → Web page) now also changes its address:
  "Cabby 620" is at `http://cabby-620.local/`, straight away and without a restart.
- The web page is now at **`http://caravan.local/`** (was `waveshare.local`), and its
  default title is "Caravan". A title you have set yourself is kept.
- The web page keeps working while the screen saver shows.
- WiFi modem sleep stays on. Turning it off while the web server ran (for faster `.local`
  answers) made the page load only now and then: WiFi and Bluetooth share the antenna, and
  without modem sleep Bluetooth cuts into WiFi traffic and packets are lost. Espressif calls
  modem sleep the essential prerequisite for running both.
- The web server keeps 12 kB of internal RAM free for WiFi: only ~35 kB is free with the
  display, WiFi and Bluetooth running, and replies sent at full speed could use the rest.
  It now sends two segments at a time, waits while memory is short, lets new connections
  wait while all six are busy (they got an error page before), and writes a line to the
  log once a minute when anything went wrong: stalled replies, send errors, or time spent
  waiting for memory or a free connection.
- `.local` keeps working for days: the board announces its name and address once a
  minute (with modem sleep it misses some of the questions, and phones and PCs keep an
  announcement for two minutes), starts mDNS again when WiFi comes back after a drop,
  and opens the web server's port again if it ever stops accepting connections. WiFi
  drops and reconnects are now in the log.
- Internal RAM no longer drains away: it fell from 32 kB to under 7 kB within an hour and
  the web page stopped. The Bluetooth scan ran without end, and NimBLE keeps every device
  still owing a scan response until a scan ends (phones change their address all the
  time, so in a busy place that list only grew). Low internal RAM is logged ("Memory:
  internal RAM low ..."), at most every 10 minutes, even without the performance log.
- **Update sensors** (Settings → Sensors) is now every 10 s to 6 minutes, 10 s by default
  (was continuously to every 10 s). Each scan listens for 3 s and starts with an empty
  list; between scans the radio is WiFi's alone. While Settings is open it scans every
  10 s so devices to add show up, and **Scan now** scans at once. Readings count as lost
  after three missed scans when that is longer than the usual limit, so a long interval
  doesn't show "No signal". An interval saved by an earlier build is not carried over.
- Every log line (`/log`, the card's `.log` file, USB serial) starts with the date and
  time, or the time since start ("+0:00:12") until the clock is set. The first lines after a
  restart showed UTC (the clock survives a restart, the local offset is loaded a moment
  later); they now show the time since start too.
- The web page updates every 30 s (was 5 s), and every 2 minutes once it has been left
  alone for 2 minutes: the sensors are read every 10 s at most, so faster updates only
  fetched the same numbers again, and each one is work for the board. **Update** (next to
  the status) updates at once and makes it quick again, as do switching something and
  coming back to the browser tab.
- The web page shows something at once: grey placeholder cards on the first visit, and on
  later visits the last values this browser saw, dimmed and marked with their time, until
  the board answers. The board sends the page compressed (8 kB instead of 22 kB), made by
  `tools/web_gz.py` from `web_page.h`; the build stops with a reminder if `web_page.h` has
  changed and the tool hasn't been run.
- The bottom of the web page is an **About** card, styled like the others but quieter:
  last update and the current update rate, the project, version, uptime and the log,
  files and JSON links, the source code, and the copyright and licence.
- With battery reading built in (`ENABLE_BMS 1`, off by default) and the battery out of
  reach, the board waits longer between connection
  attempts: 30 s, then 1, 2, 4, 8 and from then on 10 minutes (was every 30 s for ever). Each attempt holds
  Bluetooth memory for up to 8 s. Connect in Settings still tries at once.
- Bluetooth scans are passive except while Settings is open. An active scan asks every
  device for its scan response, and NimBLE keeps each one in internal RAM until it answers
  or the scan ends: in a building full of phones, TVs and headphones that is many kB for
  every scan, and free internal RAM fell to 1 kB. RuuviTags and Victron devices send their
  data in the advertisement itself, so nothing is lost; names (needed only to pick
  devices in Settings) come with the active scans while Settings is open.
- Shelly over Bluetooth recovers by itself: when the Shelly no longer knows the board
  (reset, or its paired list cleared), the board forgets its old pairing and pairs again
  (start pairing on the Shelly); before, it kept trying the old keys and could never pair
  again. Retries after failures wait at most 4 minutes (was up to 32). A read that stops
  moving for 40 s is ended (the log says at which step), so Shelly control can't hang.
- The Shelly task waits until Bluetooth is started: the pairing setup touched NimBLE before
  `NimBLEDevice::init()` and the board crashed at every start ("assert failed:
  npl_freertos_mutex_pend").
- Shelly over Bluetooth never got an answer: the two control characteristics (TX and RX
  control in the mongoose-os RPC profile) had their UUIDs swapped, so the request length
  went to the wrong one and the Shelly never saw a request. The answer's length is now
  also read when the Shelly doesn't notify it.
- Shelly over Bluetooth works with Shelly firmware 2.0 and later, which only answers
  paired devices: the board now pairs ("Just Works", no code) and encrypts the connection.
  Pair once: start Bluetooth pairing on the Shelly (app or web page: Bluetooth → Pair new
  device), then tap the Shelly card on the display within the 3 minutes. Until then the
  card says "Not paired - pair on the Shelly, then tap". Before, every read got no answer.
  Pairing and the RPC exchange follow esp32-shelly-ble-rpc: legacy "Just Works" pairing
  with bonding (with "secure connections" the link was encrypted but no bond was kept),
  MTU 517, writes with or without response as the characteristic allows, and the answer
  read until complete. Each connection logs what it got: "Shelly: secured, encrypted yes,
  bonded yes ...".
- Shelly over Bluetooth: after each read the services and characteristics found on the
  device are deleted again (NimBLE kept them in internal RAM), and the "Memory:" line also
  shows the change during Shelly Bluetooth reads.
- On/off switches show their state at a glance, on the display and the web page: the
  chosen half is green for On and grey for Off (was the same blue for both).
- Shelly tab: each card has a green (on) or grey (off) edge, the power figure is green
  while on, and the status line starts with ON or OFF; the cards are taller so the power
  figure no longer covers the status line. Settings → Shelly explains the pairing as it
  now works, and each added device shows how it is doing ("OK via Bluetooth"). A working
  Bluetooth connection is logged once, a failing one each time.
- **About 58 kB more internal RAM with GFX Library for Arduino 1.6 or later.** The display's
  bounce buffers (internal RAM the picture is fed from) were the biggest single user of it:
  GFX 1.5.3 always takes 40 lines, 2 × 38.4 kB. With 1.6 the firmware chooses 10 lines
  (`BOUNCE_LINES` in `board.cpp`, 2 × 9.6 kB, as in Espressif's own example). It works
  with either version: with 1.5.3 nothing changes, and the boot log says which applies.
- The firmware is now compiled before release with the ESP32 core 3.3.11, NimBLE-Arduino
  2.5.1, ArduinoJson 7.4.3, SensorLib 0.2.6, lvgl 8.4.0 and GFX Library 1.5.3 and 1.6.9.
- A "Memory:" line in the log every 10 minutes: free internal RAM, how it changed, and how
  much of that change happened during Bluetooth scans and battery connection attempts, to
  find what still uses up internal RAM over time.
- While the web server is receiving a request or sending a reply, the next Bluetooth scan
  waits (at most 20 s), so WiFi has the radio to itself during the transfer.
- With little internal RAM left, the web server now slows down (one segment at a time)
  instead of stopping, and only holds back below 6 kB.
- Version 1.0, with the version on the first line of every file and
  `tools/set_version.py` to change it everywhere.
- New README screenshots, rendered by the firmware's own UI code with LVGL on a PC
  (`tools/screenshots`), including Weather, Settings → Control, Debug and Swedish.
- Fix: the History chart labelled its 24 hourly bars -23h ... -17h; it now runs -23h ... now.
- History: the totals fit their boxes ("3.37 kWh" was cut off) and the scale on the left shows.
- Shelly: the power reading no longer overlaps the status line under it.
- Weather: fetched every hour while the screen is awake (was every 15 minutes, always),
  not at all while the screen saver is on, and straight away when the screen wakes if an
  update is due. A **Refresh** button under the forecast fetches it at once.

What 1.0 contains, in short: Home, Power (Victron), Ruuvi with 7-day history, Weather,
Battery (BMS, experimental), Shelly, Relays and Settings tabs; schedules; alarms; web page
with charts and JSON; SD card logging, CSV and settings backup; onboard LiPo battery mode;
starting screen; English and Swedish.

## Development builds

The builds before 1.0, newest first.

### dev 1.0.8 — 2026-10-08
- Reverts 1.0.7: mounting the SD card crashed the board. The SD code is back exactly as
  in 1.0.6 (SPI mount, with SD mode as a fallback). Everything else is 1.0.6.

### dev 1.0.7 — 2026-10-08 (withdrawn)
- Tried to bring back an SD card that stopped answering after a restart, by clocking
  extra bits before mounting. Mounting crashed the board, so 1.0.8 takes it out.

### dev 1.0.6 — 2026-10-08
- The Temp tab is now called **Ruuvi**.
- Each RuuviTag card has a chart of the last 7 days: the day's low in blue and high in
  orange (the colours of Victron VRM's charts), weekdays underneath, today on the right.
  The 7-day high and low are shown under the reading. The history is recorded whether
  or not the tab is open, follows the local day, and is kept in flash (saved at most
  every 30 minutes and at midnight), so it survives a restart without an SD card.
  It starts once the clock is set over NTP.
- The card shows the tag's battery and signal while it is heard, and how long it has
  been quiet otherwise.
- Fix: in Swedish, a, o-umlaut and a-ring showed as boxes on the real display. LVGL keeps
  the theme's font when only the font changes, so the translated font is now set on
  the screens and layers themselves.
- `tools/i18n.py update` brings the `.po` files in line with the code (like Poedit's
  Update from POT File); `python3 tools/i18n.py` now runs pot, update and build.

### dev 1.0.5 — 2026-10-08
- Language setting under Settings → Device → Language: English (default) or Swedish.
  Changing it restarts the board. Both are built in; no SD card needed.
- Translations are gettext `.po` files in `lang/` (edit with Poedit). `tools/i18n.py`
  makes the template `lang/caravan.pot` from the code and turns the `.po` files into
  `lang_tables.h`, which is compiled in. See `lang/README.md` to add a language.
- When translated, the built-in Montserrat fonts are swapped for ones that add the Latin-1
  letters (å ä ö é ü ñ ç ...), generated from the same Montserrat Medium TTF. English
  looks exactly as before.
- Swedish dates ("onsdag 8 oktober 2026"), weekday buttons in schedules and forecast days.
- The settings backup includes the language.

### dev 1.0.4 — 2026-10-08
- Home page: a WiFi indicator top right, with the WiFi symbol and four signal bars
  (green, yellow or red by strength; grey when not connected). Updated with the clock.

### dev 1.0.3 — 2026-10-07
- A starting screen, shown while the rest of the firmware comes up behind it.
  Text, size (20/28/32/48, the built-in Montserrat sizes), colour and how long it
  stays are set under Settings → Device → Starting screen, with a live preview.
  Defaults to CABBY in Cabby red for 5 seconds; 0 seconds skips it.

### dev 1.0.2 — 2026-10-07
- Schedules: the week now starts on Monday (bit 0 = Monday). Schedules saved before this
  are shifted by a day and need their days ticked again.
- The web page lists which days each schedule applies to.

### dev 1.0.1 — 2026-10-07

First version considered stable: everything below has run on the board.

**Pages**
- **Start**: clock between gradient battery and solar gauges, Time To Go, ten-minute
  graphs under each column, inside/outside temperature and relay count, warning banner.
- **Power**: battery in the middle, chargers left, AC side right, DC loads below,
  connections lit in each device's colour, ten-minute graphs inside the tiles.
  Tapping a tile opens the history (24 hours / 7 days).
- **Temp**: up to 3 named RuuviTags. **Weather**: current conditions and a 3-day forecast.
- **Shelly** and **Relays**: Off | On segmented controls; both hide themselves when
  switched off or when nothing is connected.
- **Settings**: four sub-tabs (Connect, Sensors, Control, Device).

**Power and battery**
- Runs on the onboard LiPo: radios off, screen at 10%, last readings kept, a
  "Running on battery" banner, soft shutdown at a threshold you set.
- SW6106 keep-alive, where the chip is fitted, so a light load can't switch the board off.
- WiFi modem sleep, CPU at 80 MHz while the screen sleeps, hidden tabs not redrawn.

**Switching**
- One schedule per relay and Shelly device, with days and a window that may cross midnight.
- Switching by hand holds until the next scheduled change.
- Shelly over WiFi (local HTTP RPC) or Bluetooth (BLE RPC), with failure reasons and backoff.

**Web page**: the same layout as the display, a 24-hour chart and three ten-minute graphs,
weather, Victron, relays, Shelly, schedules with override, board battery, and `/json`,
`/log` and `/files`. Streamed in pieces, so it costs about 1.6 kB rather than 12 kB.

**Storage and diagnostics**: TF card over SPI with a probe that finds the right mode,
log to Serial, memory and card, CSV measurements, settings backup and restore,
alarms with thresholds, performance log, version and environment check at boot.

### Earlier work (before versioning)

Split from Waveshare's `09_LVGL_Widgets` example into modules; Victron BLE Instant Readout,
RuuviTags, PCF8574 relays, weather and NTP, screen saver, web page with login.
