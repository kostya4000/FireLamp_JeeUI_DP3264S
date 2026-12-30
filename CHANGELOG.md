## 4.2.88
 - Fixed weather_service JSON parsing: `rawcdn.githack.com` (Cloudflare) returns
   `Transfer-Encoding: chunked`, and reading `HTTPClient::getStreamPtr()`
   directly fed chunk-size lines to ArduinoJson (parsed as a number, so the
   provider always failed). `httpGetJson()` now decodes the response through
   `HTTPClient::getString()` before parsing; the `nearest.json` coordinate
   index is read the same way, which also removes its 12-second stream wait.
 - weather_service branch lookup now probes up to 12 half-hour UTC slots
   (6 hours) because GitHub scheduled workflow runs can be delayed by hours;
   once a coordinates-resolved city id is found it is reused for older slots.
 - Verified on the lamp: with OpenWeatherMap disabled, WeatherClock fetched
   weather_service (provider 1, Исток → Арамиль) in ~4 s instead of staying on
   «Загрузка погоды...»; OpenWeatherMap restored as the primary provider.

## 4.2.87
 - Removed the RSS feed module added in v4.2.86 (reverted commit `43813dfa`):
   `src/modules/rss`, `T_rss`, the WebUI RSS page/module entry and `/rss.json`
   from module export/import and static HTTP config list are gone, returning
   the code to the v4.2.85 state (calendar holiday RSS stays).
 - Weather provider chain is now **OpenWeatherMap → weather_service →
   Open-Meteo** (wttr.in removed). The new second provider reads static JSON
   from **https://github.com/kostya4000/weather_service** (`api/v1/weather/
   <id>.json`: current conditions, today min/max and tomorrow forecast, WMO
   codes). Since the platform HTTP client has no TLS, data is fetched over
   plain HTTP from the service's per-half-hour branch mirrors
   (`rawcdn.githack.com/.../weather-data-YYYYMMDDHHMM/api/v1/...`, since
   githack caches paths immutably; firmware tries current + 2 previous UTC
   slots); the service workflow now publishes those branches plus
   `weather-data` and a compact `nearest.json` coordinate index.
   Firmware transliterates the configured Russian city name to the service's
   city id and, when no matching city file exists, resolves the nearest city
   to the saved `lat`/`lon` (up to 120 km), e.g. Исток → Арамиль.
   `WeatherData.provider` ids are 0 OpenWeatherMap, 1 weather_service,
   2 Open-Meteo; WebUI labels and README updated.

# Change Log

## 4.2.85
 - PixelClock **Cycle All Styles** (`style=9`): the rotation no longer restarts
   from the first style after the PixelClock overlay was hidden by a solo
   screen (Calendar / Lunar Clock / Weather clock). The `renderCycle()` code
   treated any rendering gap longer than 2 s as a config change and reset the
   style index and timer; now it re-parses/restarts only when the cycle config
   or `cycle_seconds` actually changes. Current style and elapsed time are
   preserved across periodic popups, so the cycle continues from where it
   stopped.
 - README notes this behavior in the Cycle All Styles description.

## 4.2.84
 - Periodic display interval for **Weather clock** and **Calendar** modules
   extended from 1–5 to **1–10 minutes** (module config clamps, shared
   auto-show loader, WebUI fields).
 - Auto popup scheduler (Weather clock / Calendar / Lunar) hardened for two
   modules: hides are processed before starts in a tick, at most one solo
   popup is started per tick, and no popup starts while another auto popup is
   still on screen; a second module due in the same tick is postponed by its
   interval. Removes overlapping/handoff races between two solo overlays when
   schedules with different intervals meet.
 - OmniCron module commands (Weather clock / Calendar / Lunar and other
   screen modules, presets) are now queued from the event-loop task and
   executed in the main loop task, avoiding TaskScheduler/module-list races;
   README documents non-overlapping 4-rule schedule for weather 2 min/15 s +
   Lunar Clock 3 min/15 s and recommends `module=1/0` instead of `show=...`.

## 4.2.83
 - OmniCron: fixed web/UI freeze and stopped clock seconds when saving task
   settings. The bundled CronoS library called FreeRTOS timer APIs with
   `portMAX_DELAY` while holding its mutex (and from the timer service task
   itself); under reloads the shared timer command queue could fill up and
   deadlock the timer task, leaving the main loop/TaskScheduler stuck. CronoS
   is now vendored locally (`lib/CronoS`) and patched to never block on timer
   commands and to call them without holding its mutex; reload/addTask/clear
   are deadlock-free.
 - OmniCron module fixes:
   - editing an existing active task now re-registers its commands
     (`show=...` etc. were lost after saving edits);
   - enabling a previously disabled task registers its commands;
   - deleting a task now persists `/omnicron.json` and reloads the scheduler;
   - disabled tasks are kept in the task list/file (instead of disappearing
     on load/save), so the six default examples stay visible and editable;
   - task list/actions are protected by a mutex against the timer task,
     eliminating data races during save/execute; malformed/missing fields are
     sanitized.
 - OmniCron UI/README: documented crontab format (5 or 6 fields, local time),
   task activity modes (`off` / always / lamp power on), commands and how to
   add/edit/delete/enable the module.

## 4.2.82
 - Calendar Lunar Clock: the blinking colon in the big clock now toggles
   once per second (1 s on / 1 s off, 2 s full cycle), matching the Clock and
   Flip Clock modules.

## 4.2.81
 - Calendar Lunar Clock: day-length digits (`6ч 42м`) shifted **2 px right**
   so they no longer touch/overlap the day-length sun icon (both pixel 3×5
   and built-in 5×8 fonts).
 - Calendar periodic popup stability (fixes frequent reboots with active
   Calendar/WeatherClock auto-display): holiday RSS and current-weather HTTP
   requests now run in a one-shot background task instead of the main
   loop/TaskScheduler task, so network stalls cannot block the lamp;
   Calendar weather config is read through the shared mutex-protected
   `weatherLoadConfig()` (no race with weather service/profile writes).
 - Calendar fetch retry logic: the holiday lookup is attempted once per day
   even when no holiday/fetch result is returned, and weather retry is
   limited to once per 15 minutes even after failures (previously every popup
   could issue blocking requests again).

## 4.2.80
 - Calendar Lunar Clock bottom row fine-tuned:
   - sunrise icon moved 3 px left, sunrise time 2 px left;
   - day-length cell borders (vertical separators) moved 2 px left;
   - day-length sun and blue/yellow 24h bar moved 1 px left;
   - sunset icon moved 1 px left, sunset time 1 px right;
   - sunrise and sunset times moved 2 px lower (y=49);
   - labels and day-length value re-centered for the shifted cells.

## 4.2.79
 - Weather clock: degree dots moved to the right of the last digit's ink
   (one-pixel gap) so they no longer merge with digits in any temperature
   readout.
 - Calendar Lunar Clock bottom row:
   - labels «Восход», «Длина»/«Длина дня» and «Закат» centered across their
     full cells;
   - sunrise/sunset sun icons and times moved lower (sun center y=50,
     horizon y=53, time y=47) so they do not overlap the centered labels;
   - middle day-length icon shifted left and day-length value centered in
     the middle cell.

## 4.2.78
 - Calendar: reverted the Tiny Simon font option and restored the built-in
   X11 5×8 (Cyrillic) text font (`text_font=0`) in the UI and renderer.
   Configs saved with the temporary Tiny Simon value `text_font=5` are mapped
   back to 5×8 on load. Weather clock degree dots and Lunar Clock moon
   animation from v4.2.77 are unchanged.

## 4.2.77
 - Weather clock: all temperature values (current big temperature, left
   current temp, min/max details, forecast rows/columns/tomorrow/day lines)
   now show a filled degree dot above the last digit as the Celsius degree
   mark (the old hollow degree circle in the big temperature was replaced).
 - Calendar text font: added **3×7 Tiny Simon (lat)** (`text_font=5`)
   replacing the built-in 5×8 option in the UI; Cyrillic/non-ASCII strings
   fall back to the native pixel 3×5 font. Legacy configs with `text_font=0`
   are migrated to Tiny Simon.
 - Lunar Clock: the large moon now has an animated wave/перелив on both the
   illuminated and dark sides (moving diagonal highlight waves, direction
   follows the phase side) while keeping the surface shade map; mini phase
   icons remain static.

## 4.2.76
 - Calendar module (`calendar`, month calendar and Lunar Clock) now uses the
   same solo-screen and periodic-popup behavior as WeatherClock:
   - while active it is rendered alone (`overlay_cb_t.solo`), hiding all
     other layers and the effect; on stop the previous layers return;
   - `auto_interval` 1..5 minutes and `auto_duration` 0..60 seconds
     (`0` = disabled) in the Calendar settings page;
   - solo overlays are selected from the overlay stack (last attached solo
     wins), so WeatherClock and Calendar can overlap cleanly and the previous
     solo screen is restored when the top one stops.
 - The periodic popup scheduler in ModuleManager is now generic for
   WeatherClock and Calendar (single 1 Hz task, no NVS writes for temporary
   popups).
 - OmniCron calendar control remains: `show=calendar` (month), `show=lunar`
   (Lunar Clock), or `calendar_mode=0/1` + `calendar=1`/`calendar=0`;
   `calendar_mode` selects the mode without turning the module on.

## 4.2.75
 - WeatherClock (`weatherclock`) now renders solo: while it is active, the
   compositor suppresses all other overlay layers and the effect, so only the
   weather screen is visible. On stop the previous layers/effect are restored
   without changing other modules' configuration or state.
   - display.hpp/cpp: added `setSoloOverlay(id)`; `show()` calls only that
     overlay callback and `hasOverlayBelow()` returns false so the weather
     screen renders opaque full-screen.
 - Added built-in periodic Weather clock popup settings in the module config:
   `auto_interval` 1..5 minutes and `auto_duration` 0..60 seconds
   (`0` disables the auto popup). A 1 Hz ModuleManager task temporarily starts
   the WeatherClock module from its stopped state, hides all other layers via
   solo mode, and stops it after the configured duration without NVS writes;
   manual enable via UI/OmniCron keeps it on and is not auto-hidden.
 - WeatherClock settings page: added "Периодический показ" with interval
   (1-5 min) and duration (0-60 s) fields.
 - OmniCron can also be used: `weatherclock=1` / `weatherclock=0` with two
   crontab rules (e.g. `0 */3 * * * *` and `15 */3 * * * *`); `show=weatherclock`
   remains available but stops other screen modules (existing behavior).

## 4.2.74
 - WeatherClock: fixed weather/forecast never becoming valid after the shared
   weather provider refactor (v4.2.71). `weatherFetch()` initialized
   `WeatherData` with `memset(..., 0)` and never set `out.valid = true`, so
   the Weather clock style kept showing "Fetching weather..." / "Weather not
   set up" instead of current conditions and forecast layouts. Now a
   successful provider fetch sets `valid = true`, restoring current weather,
   daily forecast rows/columns/tomorrow and 12-hour graph exactly as in
   v4.2.68.

## 4.2.73
 - Flip Clock module and standalone `flipclock` effect: colon blink slowed by
   2x (matches the clock overlay) — 1 s visible / 1 s hidden (2 s full cycle),
   using the shared `flipdraw::drawClock()` renderer. Calendar blink is
   unchanged.

## 4.2.72
 - Clock overlay (`clock`): slowed the blinking hours:minutes colon by 2x —
   now 1 second visible / 1 second hidden (2 s full cycle). Module tick is
   back to 1 Hz; the minutes:seconds colon stays static.
 - WeatherClock: fixed stale configuration cache. `fetchWeather()` now
   re-reads `/weather.json` on every fetch, and `weatherLoop()` also reloads
   it while idle/unconfigured. This makes auto-saved `city`/`lat`/`lon`
   (learned by the weather service from OpenWeatherMap) immediately available
   to an already-active WeatherClock module for the Open-Meteo and wttr.in
   fallback chain.
 - Shared weather config access is protected by a mutex, and
   `weatherPersistConfig()` writes to the profile index that supplied the
   credentials instead of always using `last_profile`.
 - wttr.in fallback now prefers exact cached coordinates (`lat,lon`) over a
   city name when they are available.
 - Verified all shared provider parsers (OpenWeatherMap, Open-Meteo by
   coordinates and geocoding, wttr.in) with mocked responses, including the
   normalized forecast/hourly data consumed by WeatherClock.

## 4.2.71
 - Clock overlay (`clock`): the hours:minutes colon now blinks at 1 Hz; the
   minutes:seconds colon (when seconds are enabled) stays static. The clock
   task ticks at 2 Hz and redraws on colon/second/minute changes.
 - Fixed effect worker runner self-termination race on effect switch: during
   `_spawn()` the worker pointer is reset under `_mtx`; the runner used to
   check it outside the mutex, could observe a transient `nullptr`, clear the
   display and delete itself. After that the effect stayed black while clock
   overlays kept rendering (the reported periodic "clock without effect" on
   OmniCron clock-profile switches). The runner now checks worker/status under
   `_mtx`; `start()`/`stop()` synchronize runner lifecycle with `_mtx`.
 - Weather service and WeatherClock now use a shared provider chain:
   OpenWeatherMap (API key + city id) -> Open-Meteo (coordinates or city
   geocoding) -> wttr.in. Weather text, forecast icon and WeatherClock data
   are normalized from the first successful provider.
 - Weather config (`/weather.json`) gained optional `city`, `lat`, `lon`
   fields (WebUI "Сервис погоды"). A successful OWM response remembers its
   coordinates and place name automatically for later fallback use.
 - Note: from the test lamp network plain-HTTP requests to Open-Meteo and
   wttr.in timed out (HTTPClient -11); OpenWeatherMap remained reachable.

## 4.2.70
 - Added official ESP32 4 MiB build (`env:esp32_4M`) without the S-PWM/LCD_CAM
   drivers: FM6373 (driver 7), DP3264S DMA/ring (drivers 8/9) are excluded;
   supported panels are WS2812 RMT and universal HUB75 I2S (drivers 0..5).
   Uses a 4 MiB partition layout with two 0x1C0000 OTA slots and 0x70000
   LittleFS (`extra/esp32_4MiB_1c.csv`).
 - HUB75 I2S now uses DMA double buffering with single-buffer fallback.
 - Release artifacts include S3 16 MiB, Huidu HD-WF2 16 MiB and classic
   ESP32 4 MiB images.

## 4.2.69
 - DP3264S DMA (driver 8): fixed periodic panel flicker introduced after
   v4.2.66. The 50 Hz compositor now runs on core 1 at effect-worker priority
   for the DP3264S DMA backend (same core/priority class as the LCD_CAM/GDMA
   builder/sender tasks and the pre-4.2.67 worker), avoiding concurrent
   PSRAM/cache contention with the continuous panel stream. FM6373 and other
   backends keep the separate core-0 compositor.
 - DP3264S DMA frame buffers `_user`, `_frame`, `_build_a` moved from PSRAM to
   internal RAM (and unused `_build_b` removed): lower PSRAM traffic, faster
   raster conversion/stream preparation, lower inter-frame gap.
 - Universal HUB75 I2S (drivers 0..5): enabled DMA double buffering and
   `flipDMABuffer()` after each frame; this removes periodic flicker on
   single-buffer pixel updates. Falls back to single buffering if RAM is too
   low (classic ESP32 without PSRAM).
 - Source can be built for classic ESP32 (4 MB) without the S-PWM/LCD_CAM
   drivers: FM6373/DP3264S backends are guarded to ESP32-S3, and main.cpp
   skips early LCD_CAM display startup on other targets.

## 4.2.68
 - Overlay callbacks no longer skip frames on lock contention. `display.show()`
   snapshots the overlay stack under its mutex and invokes callbacks without
   holding the stack lock; clock, date, PixelClock, WeatherClock, Calendar and
   TextQ callbacks now take their module lock blocking instead of `try_lock`.
   This removes periodic one-frame clock/overlay dropouts (and any resulting
   panel blink) while a clock module is updating its mask.
 - Scheduler hardening: effect worker and the 50 Hz compositor now do
   `vTaskDelay(1)` when a frame overruns its period instead of relying on
   `taskYIELD()` / immediate re-loop. Prevents IDLE task starvation and
   TASK_WDT resets on heavy frame loads (which show up as periodic panel
   blackouts/reboots, especially with clock overlays + effects).

## 4.2.67
 - Display composition rewritten: the effect working canvas is now always
   separate from the output canvas. Effects draw only into their own frame
   buffer; every output frame copies it to the engine buffer and draws
   overlays on that fresh copy. The old `canvasProtect` copy/flip hack is no
   longer used.
   - fixes overlay layers (clock, scrolling text, sensors, etc.) being baked
     into/smearing into effects and flickering on effects that keep persistent
     canvas state;
   - fixes torn/jerky scrolling text on double-buffered/heavy effects.
 - Added a fixed-rate 50 Hz display compositor task independent of the effect
   worker. The effect worker now publishes completed frames as snapshots;
   overlays are composed and submitted to the panel even while a heavy effect
   is still calculating or when `run()` skips a frame. Smooth scrolling and
   clock updates no longer depend on the effect's frame rate.
 - Applies to all panel backends (DP3264S DMA/ring, FM6373 DMA/bit-bang,
   generic HUB75 I2S, WS2812 RMT).

## 4.2.66
 - FM6373 driver 7: power off from the Effects page (and any other power-off
   path) now blanks the panel immediately instead of freezing the last frame.
   The FM6373 DMA stream only updates on a published snapshot, and
   `clear()`/`brightness(0)` did not push anything to the panel; added an
   immediate blank flag consumed by the DMA row generator (and the bit-bang
   FM6373 backend), cleared again when a fresh frame is published.
 - Second I2C bus: GPIO / I2C-1 pins and enable flag from `/gpio.json` are now
   initialized (Wire1) alongside I2C-0. Each local sensor (BME/BMP280,
   SHT/HTU/Si70xx, SGP30) and RTC (BM8563 / DS3231 / DS1307) has its own
   I2C bus selector (I2C-0 / I2C-1) in the WebUI and `/sensors.json`.
   Sensor and RTC drivers rewritten to accept an arbitrary `TwoWire*`
   (bus-aware BME280 adapter, compact SHT/HTU/Si70xx NOHOLD driver, SGP30
   bus parameter, custom BM8563/DS32xx drivers).
 - Long-term I2C reliability (sensors dropping after weeks in AP mode):
   - bus transactions use a 100 ms timeout and SHT/HTU/Si70xx use NOHOLD
     measurement commands (no SCL stretching that can lock the bus);
   - every sensor validates data/CRC/I2C result and goes offline on error;
     RTC is health-checked hourly;
   - SensorManager retries offline sensors every 15 s and, after an I2C
     error, performs a bus recovery (9 SCL clocks + STOP + re-init) and
     re-initializes all sensors/RTC on that bus.
 - Effects settings backup/restore like modules: `/api/modules/export` and
   `/api/modules/import` now also include `/gpio.json`,
   `/effects_idx.json` and per-effect `/eff/<effect>.json` preset files;
   added Export/Import buttons on the Effects page. Effect control changes
   autosave after 5 s and are flushed on lamp power off.
 - BME/BMP280 init tries both 0x76 and 0x77 addresses.

## 4.2.65
 - Flip Clock without seconds: HH:MM block is now centered as a whole
   (hours group + colon + minutes group) instead of pinning hours to the left
   edge and minutes to the right; small manual scales on 128x64 no longer
   leave a huge gap in the middle. Applies to both module and effect.
 - Flip Clock effect name: added `effNames.flipclock` to `ui.i18n.json`
   (RU «Перекидные часы», EN «Flip Clock») — the effect list no longer shows
   `undefined`.
 - Clock module profiles: `MAX_NUM_OF_PROFILES` = 12 (slots 0..11), WebUI
   select/clone limits updated to 0..11.
 - Power off: `Lamp::power(false)` now stops the effect engine, calls
   `display.clear()` and sets display brightness to 0 immediately; no
   dependency on the fade-out task/fadeEnd event, so the panel cannot stay
   frozen on the last frame.

## 4.2.64
 - Power off: `EffectWorker::stop()` now clears the display synchronously so
   turning the lamp off blanks the panel instead of leaving the last frame
   frozen (previously clearing happened only on the next runner tick).
 - Flip Clock module: added `scale` setting (0 = auto, 1..8);
   layout rewritten (`makeClockLayout`) and verified for 64x32:
   - auto scale 2x without seconds / 1x with seconds, manual scale clamped
     down to fit width and height;
   - 64x32 date row automatically bottom-anchored when `date_y=52` does not
     fit, and the date mask width is clamped to the panel width (prevents
     out-of-buffer writes);
   - shared renderer extracted into `flipclock_draw.{hpp,cpp}`
     (`ClockLayout`/`ClockState`/`makeClockLayout`/`updateClockState`/
     `drawClock`).
 - Flip Clock is now also a standalone effect `flipclock` (enum appended at
   the end, effect list size 17/names 52, `/eff/flipclock.json` preset,
   embedded controls manifest + WebUI `effControls.flipclock`): scale,
   pos_x, pos_y, seconds, use24h, blink_colon; renders on black background
   without date.
 - Clock module profiles: `MAX_NUM_OF_PROFILES` set to 11 (slots 0..10);
   WebUI profile/clone limits updated to 0..10.

## 4.2.63
 - Weather service icon: fixed wrong weather glyph mapping that drew a
   thunderstorm for winter snow:
   - snow (OpenWeatherMap 600..699) now uses glyph `0x36` (cloud with
     snowflakes) instead of `0x39` (single lightning/hail-like glyph);
   - overcast clouds (803/804) now use glyph `0x35` (cloud without
     precipitation) instead of `0x36`, which is the snow glyph;
   - verified the `u8g2_font_unifont_t_weather` glyph table: `0x37` drizzle,
     `0x38` rain, `0x3A` thunderstorm, `0x3B` wind/fog, `0x3C` tornado.

## 4.2.62
 - Equalizer: fixed periodic blinking / disappearing frames (reported with
   MAX4466 on ADC input):
   - `_draw()` used `try_lock()` and returned early when the microphone task
     held `_mtx`; the overlay frame was skipped, so the underlying effect was
     shown instead of the equalizer for that frame. At 50 FPS this caused
     repeated one-frame blackouts ("turns off and appears").
   - `_draw()` now copies band levels, peaks, raw bars and waveform into a
     `RenderData` snapshot under a very short lock and renders from the
     snapshot without holding `_mtx`;
   - `_process()` uses a blocking lock instead of `try_lock()`, so computed
     FFT frames are not discarded when a frame render happens.
   - minor code cleanup in all visualizer styles to use the snapshot.

## 4.2.61
 - Tetris clocks: blinking colon dots are now multicolored like Tetris pieces:
   - PixelClock Tetris style (clockStyle 8): both colon blocks use the seven
     `COL_TET_I..COL_TET_L` tetromino colors, upper/lower dots differ and the
     pair cycles every 500 ms;
   - TetrisClock overlay module and standalone `tetris` effect
     (`tetrisclock_draw.cpp`): blinking colon uses magenta/cyan/yellow/orange/
     green/red/blue tetromino palette, new pair on every blink.
 - Module profiles: increased `MAX_NUM_OF_PROFILES` 10 -> 21 (profiles 0..20);
   WebUI clone limit and profile number input accept 0..20; profile selector
   lists all 21 slots even for existing configs with only 10 stored, empty
   slots are named `profileN` and can be filled/cloned.
 - Weather service module: new `icon_mode` switch in WebUI («Что показывать
   иконкой»): 0 = icon for next 12 hours (previous behavior), 1 = tomorrow's
   daytime forecast icon (forecast slot nearest local tomorrow 12:00);
   both modes send the 16x16 weather/moon glyph to the configured icon stream.

## 4.2.60
 - Lunar Clock moon now matches the reference palette and shading:
   - four-tone color ramp sampled from the reference artwork: white-blue
     highlight `#e0f4fa` (RGB565 0xE7BF), light blue `#98bddf` (0x9DFC),
     crater blue `#3c5e85` (0x3AF0), dark navy shadow `#05111f` (0x0884)
     with subtle lighter shadow mottling (0x08A5);
   - 25×25 packed (2 bpp, 175 bytes) lunar surface brightness map reproduces
     craters/maria and limb highlights instead of the previous flat blue fill
     with a pure-white ring;
   - terminator edge softened over 2 px into light/crater blue;
   - mini phase icons use the same palette;
   - phase percentage text switches to the reference light blue;
   - previously `COL_MOON_LIGHT` (0xBEFF) was too saturated and flat and the
     dark side was too bright/blue, hence the visible color mismatch.

## 4.2.59
 - Calendar → Lunar Clock: animated top-right scenes (`lunar_scene`):
   - Moon + drifting clouds: accurate moon phase, twinkling stars, two cloud
     layers moving in opposite directions (cloud shape and star twinkle
     adapted from Weather clock);
   - Sunrise cycle (16 s): stars fade, horizon glow purple→red→orange→yellow,
     sun rises with rotating rays, drifting clouds, blue water with shimmering
     reflection; drawn in panel x=60..127,y=2..34;
   - Sunset cycle (16 s): reverse — sun descends and reddens, stars appear,
     reflection fades;
   - Auto mode: sunrise scene ±45 min around sunrise, sunset ±45 min around
     sunset, moon scene otherwise.
   - WebUI select «Анимация Lunar Clock»; calendar config key `lunar_scene`.

## 4.2.58
 - OmniCron can schedule any module/display screen, not just the clock:
   - new module command events `modWeatherClock`, `modCalendar`,
     `modCalendarMode`, `modFlipClock`, `modTetrisClock`, `modPixelClock`,
     `modMqttSensors`, `modNowPlaying`, `modEqualizer`, `modWeather`,
     `modSensors`, `modNarodmon`, `modAlarmClock`;
   - `show=<module>` (param 2) stops other full-screen/clock modules and
     starts the selected one; overlays stay active;
   - named commands supported: `show=weatherclock`, `show=lunar`,
     `show=calendar`, `calendar_mode=0/1`, `calendar=1/0`,
     `weatherclock=1/0`, etc.; numeric `evt=param` syntax remains;
   - Calendar module got runtime `setMode()` so `show=lunar` switches it to
     Lunar Clock without editing configuration;
   - replaced `std::istringstream` command parser with a small manual parser;
   - WebUI OmniCron task page lists available commands.

## 4.2.57
 - Date overlay positioning fixed (Clock / FlipClock / TetrisClock):
   - date is anchored by glyph top: Y position 0 + Y offset 0 starts at row 0
     with no artificial top padding;
   - mask height grows downward to max(configured h, topInset + fontHeight)
     so descenders/bottom are not clipped;
   - positive Y offset moves text down and extends the mask bottom (negative
     moves it up), matching the intuitive “смещение Y” control.
 - Added fontHeight() helper (U8g2 max_char_height byte 10).

## 4.2.56
 - Free memory / flash headroom (Wi-Fi stability):
   - Doom fire clock heat buffer (8 KiB) now allocated lazily from heap only
     when the Doom style is selected instead of living in .bss;
   - equalizer FFT/real/imag/samples buffers (6 KiB) allocated from heap only
     while the equalizer is running and freed on stop;
   - static RAM usage dropped from 79 796 to ~65 420 bytes (~14 KiB freed);
   - android-chrome-512x512.webp recompressed (64-colour, binary alpha,
     same 512x512) from 25.8 KiB to 5.3 KiB, freeing ~20 KiB flash; app
     binary now ~20 KiB below the app0 partition limit.

## 4.2.55
 - Date overlays no longer shift upward for fonts with descender padding:
   Clock, FlipClock and Tetris date masks compensate for `fontBottomPad()`
   when drawing (Clock date +1 px), restoring the historical on-screen Y
   position while keeping descenders visible. Clock time keeps the original
   baseline formula (`clk.h - shift`).
 - Text scroller queue fairness:
   - updating the currently displayed periodic message (duration >= 0) no
     longer pushes it to the front / restarts it; the new copy is queued at
     the back (and replaces any pending copy with the same id), so BME280
     updates every 20 s no longer starve other queued messages;
   - interval <= 0 is treated as “no pause” and picks the next message
     strictly in queue order; static permanent icons (duration < 0) still
     update immediately.
 - Flash trims in calendar (snow icon branch folded into overcast, phase
   label shortening) to keep S3 app image inside app0.

## 4.2.54
 - Lunar Clock: selected `text_font` is now applied (built-in 5x8 works in
   addition to pixel 3x5): date in compact built-in form (`Вт 16.12.26`),
   phase name/percent, bottom labels, sunrise/sunset times and day length
   use the built-in font; clock, moon disk, icons and day/night bar stay
   pixel. Built-in labels shorten to «Длина» where needed.
 - Removed Tiny Simon 3x7 (Latin) option due to S3 flash size; built-in
   font list is now pixel 3x5 / built-in 5x8 Cyrillic.
 - Flash savings: simplified weather icon variants, replaced chevron helpers
   with font glyphs, removed duplicate time formatting, simplified lunar date.

## 4.2.53
 - Calendar module: new `Lunar Clock` mode (`mode=1`) alongside the month
   calendar (`mode=0`):
   - big HH:MM clock and date with year; large pixel moon disk with phase
     terminator and blue shading; phase name + illumination percent; 5 mini
     phase icons with current highlighted;
   - bottom row: sunrise icon/time, day length (large yellow `6ч 42м`) with
     sun icon and 24h day/night bar (sunrise/sunset ticks), sunset icon/time;
   - local astronomy: moon phase/illumination from synodic month, NOAA
     sunrise/sunset/day length from `lat`/`lon` (defaults Moscow 55.75/37.62),
     timezone derived from local vs UTC time;
   - mode and coordinate controls in WebUI; calendar mode unchanged.

## 4.2.52
 - Calendar weather: red up / blue down arrows redrawn as proper 4x4 stepped
   pixel triangles (matching the reference shape) at x=37..40, aligned to
   high/low temperature rows; current temperature shifted 2 px left so both
   arrows have 1 px gaps on each side.

## 4.2.51
 - Calendar module: selectable text font (`text_font`):
   - 255 (default) — native pixel 3x5 font matching the reference board;
   - 0 — built-in X11 5x8 Cyrillic (U8g2 via lazy 600x8 mono canvas);
   - 5 — built-in Tiny Simon 3x7 Latin (falls back to pixel 3x5 on Russian
     text);
   - applies to month title, date line, weekday header and holiday ticker;
     clock/calendar/weather digits stay pixel for the fixed grid;
   - built-in title chevrons auto-hide when the title fills the header;
   - dropdown added to WebUI calendar settings.

## 4.2.50
 - Calendar module redrawn pixel-exactly to match the reference board
   (176x88 layout scaled to 128x64, 8/11):
   - left panel 53 px + solid divider at x=53 + right panel 74 px;
   - own compact 3x5 pixel font (ASCII + Cyrillic, uppercase 5 px, lowercase
     4 px) replaces U8g2 canvas masks for title, weekdays, date and ticker;
   - clock digits 10x17 at y=5, date y=25, solid separators y=32/50;
   - larger outlined weather cloud 17x9 + sun/moon, thin 4x9 current
     temperature, right-aligned 3x5 daily high/low with degree dots;
   - right panel: title with chevrons, weekday row, 3x5 dates in 10 px
     columns, week pitch 7 px (6 px for six-week months), blue rounded outline
     around today, 3x5 holiday ticker shown only when a holiday/manual text
     exists (blank otherwise);
   - date line default moved to y=25 (`date_pos_y`).

## 4.2.49
 - Calendar module redesigned as an information dashboard (calendar + clock +
   weather), matching the reference pixel board:
   - left panel: large 2x3 HH:MM clock, localised date line, OpenWeather
     current temperature + daily high/low arrows (from the Weather service
     `/weather.json` profile); bottom-left y>=50 stays free for MQTT sensors;
   - right panel: month/year title with decorative chevrons, localised
     weekday header, 5x7 day digits (weekends/holidays red, today outlined in
     blue), holiday ticker at the bottom;
   - removed obsolete `clock_type`, `swap_sides`, `full_calendar` options;
     date line is configured by `date_pos_x` / `date_pos_y` (defaults 0/23);
   - weather snapshot refreshes about every 15 min, RSS holiday daily, keeping
     the last good weather on transient HTTP errors.

## 4.2.48
 - Calendar module: new full-screen calendar mode (`full_calendar`, default on):
   calendar uses the whole 128 px width with 7 x 18 px columns and standard
   5x7 black digits on filled light/red tiles; top line shows month/year and
   current time (HH:MM), weekday headers below, bottom date/holiday ticker
   unchanged. Much more legible than the split 70 px grid.
 - Split mode (clock + calendar, clock types, swap_sides, date_x/date_y)
   remains available by disabling «Календарь во весь экран».

## 4.2.47
 - Calendar readability: restored filled day/header cells with black digits —
   light tiles (`0xFFFF`/`0xCE79`) for weekdays, bright red tiles
   (`0xF800`/`0xE000`) for weekends/holidays, green tile (`0x07E0`) for today,
   all with black 4×7 digits and black weekday labels
 - Flip clock in calendar made smaller: stacked 22×17 cards with 2× digits
   (10×14); when placed on the right (swap_sides) it is shifted down 12 px so
   the top area stays free for MQTT sensor overlay lines

## 4.2.46
 - Calendar module visibility and layout fixes:
   - high-contrast rendering everywhere: black backgrounds for flip cards and
     calendar cells, white/red digits on top (fixes invisible digits/weekdays
     caused by bright tile/card backgrounds); today cell keeps green/red fill
     with black digits
   - flip clock in calendar now stacked like the digital style: HH cards top
     row, MM cards bottom row, 24×24 black cards with thin border/hinge,
     3× digits (15×21) and flip animation
   - new `swap_sides` option: calendar left, clock right
   - new date/holiday line position controls `date_x` / `date_y`
   - calendar grid: dim lines under 4×7 digits, no filled tiles

## 4.2.45
 - Calendar visual redesign for readability:
   - month grid uses 4×7 digits (one row taller than before) inside 9×7 tiles
     with 1 px black gaps between columns and alternating dark backgrounds for
     even/odd weeks instead of grid lines crossing the glyphs
   - weekend/holiday cells and weekday headers (Сб/Вс) use dark red tile
     backgrounds with red text; today is a bright green/red tile with black
     digits
   - weekday header labels on separate tiles; cleaner table appearance

## 4.2.44
 - Calendar module fixes:
   - flip clock digits: glyph table moved from inline header variable to
     `src/flipclock_draw.cpp` (fixes missing digits in calendar/flip clock);
     mini flip digits drawn without restrictive clip
   - Tetris clock: `TetrisClock::draw_gfx/draw_fb` support separate vertical
     scale (`scale_y`); calendar uses 2×3 scaled mini clock drawn from the
     very top (cubes start at y=0, digits fully visible)
   - calendar grid/table: added visible 1px lines (`0x8410`) around 7×6 cells,
     dates switched to compact 4×6 digits inside 9×6 interior, today highlight
     fits inside cell
   - bottom holiday ticker now enters from the right edge and scrolls left

## 4.2.43
 - new module «Календарь на месяц с часами» (`calendar`): 128×64 screen with
   clock on the left (selectable: mini Flip Clock with flip animation,
   large stacked digital, mini Tetris), current month calendar on the right
   (4×7 digits, Mon–Sun), weekends/holidays marked red using production
   calendar data from calend.ru/work (2026–2027 embedded masks, other years
   weekends + fixed RF holidays), today highlighted green/red
 - bottom ticker line: today's holiday fetched from calend.ru RSS
   (`http://www.calend.ru/rss/today-holidays.rss`, first item matching today)
   or custom `holiday_text`, fallback localized date/weekday; long text scrolls
 - module registered in ModuleManager, WebUI, module backup/restore labels;
   date formatting helper shared (`date_format.hpp`); flip digit renderer
   extracted to shared `flipclock_draw.hpp`

## 4.2.42
 - Flip Clock: colon dots blink (~0.5 s on/off) with `blink_colon` option
   (default on)
 - Flip Clock: clock position controls `pos_x`/`pos_y` (−128..128, offset
   from screen center) shifting cards, digits and colon; date has its own
   `date_x`/`date_y`
 - Flip Clock: transparent background — full-screen fill removed, so the
   active effect stays visible around/between cards, behind colon and around
   date; `color_bg` now controls the card hinge line color

## 4.2.41
 - Flip Clock: added date line with the same settings as Tetris clock
   (`date_on` default on, `date_style` digits/text/custom, `date_fmt`,
   `date_font`, `date_color`, `date_x`/`date_y`, `date_xoff`/`date_yoff`,
   `date_mon`, `date_w`/`date_h`, `date_alpha`); localized RU/EN month and
   weekday names with Cyrillic font fallback, per-font baseline padding
 - Flip Clock cards shift/resize slightly when the date row is enabled
   (128×64: 26×36 without seconds, 17×32 with seconds; default date at y=52)
 - Date localization helper moved to shared `src/date_format.hpp` (used by
   both Tetris clock and Flip Clock)

## 4.2.40
 - new module «Перекидные часы / Flip Clock» (full-screen split-flap overlay
   in flipclock.online style): optional seconds (ЧЧ:ММ or ЧЧ:ММ:СС), 12/24h,
   digit/card/background RGB565 colors, flip animation (~360 ms), compact
   layout for 64×32; config in `/modules.json` (section `flipclock`), active
   state and config included in module settings export/import

## 4.2.39
 - Huidu/FM6373: clamp PCLK to 3.2 MHz on Huidu (4.2 MHz on S3); start LCD_CAM
   before Wi-Fi for all HUB75 drivers; Huidu build uses `flash_mode: dio`
   without `BOARD_HAS_PSRAM`; generic HUB75 driver uses read pin defaults
 - equalizer: cache I2S/ADC handles across stop/start, `try_lock` rendering,
   100 ms read timeouts and automatic stalled-input recovery; do not start
   inactive modules when opening settings or exporting configs
 - luma curve fix from upstream (brightness no longer drops to 2)
 - tetris effect: position X/Y controls; tetris module starts with empty effect,
   date text X/Y offsets and per-font baseline padding; combined manifest is
   embedded in firmware so new controls survive app-only OTA
 - clock module re-applies configured effect on start; PixelClock option
   `disable_txtscroll` suppresses text overlays
 - local sensors/RTC UI: enable checkboxes for each sensor/RTC, model selector
   (BM8563/DS32xx/DS1307, HTU/SHT/Si70xx auto-detect), temperature correction
 - module settings export/import JSON (including Now Playing NVS state)
 - OpenWeatherMap forecast icon (12h ahead, 16x16 U8g2 weather glyphs, moon
   phases) for text overlay streams

## 4.2.7
 - fix DP3264S: start the display after Wi-Fi again, as in 4.2.5; starting the
   bit-bang DP3264S driver before the Wi-Fi/PHY stack caused the left half of
   the panel to jump
 - early display start is now conditional: only FM6373 (driver 7) starts before
   Wi-Fi, because LCD_CAM must be initialised before the Wi-Fi/PHY stack

## 4.2.6
 - FM6373 128x64 (1/64 scan, TC7559KB) driver 7: LCD_CAM + GDMA backend, ~104 Hz
 - row engine rebuilt on GDMA `on_trans_eof` (one event per row) with a legacy
   `out_done` fallback; first two rows are preloaded before DMA start
 - snapshot of the canvas is swapped only at the frame boundary (atomic, no tearing)
 - 8x8 Bayer temporal dithering (64 phases) on the binary FM6373 panel
 - vertical alignment: `sy = (y + 63) & 63` (1 px up)
 - bus clock reduced to 4 MHz (3.3V -> 5V signal integrity); two RGB lanes
   carry adjacent rows y and y+1; GDMA ``eof_till_data_popped`` enabled
 - display starts before Wi-Fi (LCD_CAM must be initialised first)
 - 16 MB build: cover/OTA + microphone equalizer; 4 MB build: base feature set

## 4.2.0
 - revised workflows, added self-hosted runner for release builds
 - fix: button events edit was always saving first entry in a list (#199)
 - refined logging messages in many places
 - many fixes in cron module
 - static text layers
 - Эффекты нексус/матрица (#206)
 - Move all static html resources from FS to ROM data
 - buildfs fixes
 - fix webui bugs and weather message
 - narodmon: better error handling
 - bug in RNG intit
 - bump Arduino_GFX version with canvas nullptr checks
 - replaced some fonts as per Dina's req
 - fixed bugs in RTC module
 - activate Si70xx / SHT / HTU sensors (#215)

## 4.1.5
 - i2c gpios config moved from sensors.json to web section with fet
 - update huidu config
 - update embui lib
 - move FET control out of Lamp class
 - fix omnicron operation

## 4.1.4
fix ESP32-HUB75-MatrixPanel-DMA lib at v3.0.11
EffectFlock: draw via overlay
use color selectors instead of numeric inputs in WebUI
Adopt to EmbUI 4.3.0 API
OmniCron - отслеживание статуса панели
fix: random crashes when clearing screen buffer
fix UI bugs
   - поправлено отображение блоков выключателей
   - поправлены переключатели в демо


## 4.1.3
 - fix demo switch
 - resurrect effect Flock
 - resurrect effect noise3d
 - update EmbUI with some MQTT fixes

## 4.1.2
 - Fix: potential bootloop on wrong intitialization order
 - remove font awesome from cloudflare
 - Поддержка RTC часов
   - модуль BM8563
   - модули DS32xx
 - ModTextScroller::embui_send_msg - учитывать параметр `update` от входящих сообщений
 - Add SGP30 sensor support (untested)
 - Add Sht/sgp/sixx temp/humidity sensors
 - интеграция статических ресурсов в .ro область прошивки
 - отображение событий смены режимов энкодера на ТМ дисплее
 - небольшие правки для MP3 плеера
 


## 4.1.1
 - исправлено переключение эффектов энкодером на n шагов вперед/назад
 - i2c сенсоры - Bosch BMP/BME
 - вывод данных с сенсоров в бегущую строку
 - добавлен выключатель отображения времени восхода/заката в сервисе openweather
 - иcправлено удаление потоков бегущей строки через WebUI
 - использовать double buffer для некторых эффектов
 - EffectLiquidLamp - оптимизация
 - EffectMagma подобраны более удачные коэффициенты для движения искр
 - режим случайных контролов в Демо
 - EffectRadialFire - optimization
 - set default debug level to "info"
 - возвращение эффекта EffectWhirl
     - добавлено управление числом частиц
     - добавлено управление затуханием
     - добавлено управление скалированием
 - возвращен эффект EffectLiquidLamp
     - переработаны контролы
     - перевёрнута ось Y
     - фон не заливается цветом из палитры при значениях фильтра Шарра 0 и 1

## 4.1.0
 - бегущая строка переписана на множественные очереди
 - WebUI форма отправки сообщений в потоки
 - сообщение от WiFi бегущей строкой
 - OpenWeather вынесен в отдельный модуль
 - добавлен модуль НародМон
 - Редактирование/сохранение профилей оформления бегущей строки из WebUI
 - добавлены профили часов/текста от Dina
 - ressurect effect Comets

## 4.0.0
Обновлены вся базовая среда и окружение
 - Arduino Core 3.1x
 - ESP IDF 5.3
 - new toolchain and GCC
 - EmbUI 4.x with new API
 - ArduinoJson 7.x

именованные пресеты для модулей
 - пресеты получили имена, выбор пресета осуществляется через выпадающий список с именами
 - пресеты можно переименовывать
 - настройки текущего пресета можно клонировать в другой пресет

Полностью переписан код работы со списом эффектов, индекс используемых эффектов и пр.

Полностью переработана схема контролов для эффектов.
 - Используется отдельный манифест файл определяющий схему контролов для каждого эффекта.
 - Объект контрола основан на использовании скалированных значений где размерность "ручек" контрола может отличаться от диапазона
   выдаваемых значений для объекта эффекта. Подобная схема уже используется для яркости.
 - Объекты определяющие вид контролов для вебморды отвязан от кода контроллера и задаётся в джейсон файле подгружаемых данных
 - Возможно создание контролов в виде выпадающих списков, радио и пр.

Переписаны некторые эффекты, переработан код контролов, адаптированы под масштаб панелей

Пресеты настроек для эффектов, каждый эффект может иметь множество конфигураций

удален код генерации разных джейсонов для разных списов

Удалены некрасивые/неподдерживаемый/лишние эффекты со старыми типами контролов

Удален код работы микрофона, нет ресурсов на поддержку старого кода




## 3.8.1
+ update icons for buttons in UI objects
* bump platform package to 3.0.4
* fix: tm display does not display brightness change value when controlled via encoder Closes #127
* omnicron - multiple fixes
* Use Arduino Core 2.x for Huidu boards build
- remove WLED app discovery

## 3.8.0
+ планировщик OmniCron
+ Switch to Arduino Core 3.0.2 (Tasmota's)
+ lightweight Arduino_GFX lib
+ WebUI improvements
+ Widgets are replaced with unified "Module" classes

## 3.7.2
+ Add profile and configs for Huidu HD‐WF2 board
+ add release builder scritps for HD-WF2 boards
* change some default values for I2S
* fix garbage on profiles changes
* fix crashes on clock profiles switching
* some improvements for "Magma" effect
* some fixes in clock widget
* часы: дополнительные параметры наложения
   - в профиле часов теперь сохраняется номер эффекта оптимальный для профиля
   - в профиле часов доступен выбор алгоритма наложения
   - алгоритм наложения "Цветовая маска"
   - исправлены ошибки в реализации прозрачности
* weather city code is handled as integer instead of string


## 3.7.1
+ добавлены шрифты для часов разных размеров
+ настраиваемые размеры области под слои с часами/датой/строкой
   - размеры слоя для часов/строки задаются из UI,
   - можно задать область больше/меньше текста
   - дополнительно задается смещение курсора внутри области для формирования отступа/полей при необходимости для шрифтов с завитками/выступами
+ Профили конфигураций для виджетов
   - объект виджета может использовать несколько профилей конфигурации
   - по-умолчанию доступно 10 ячеек для сохранения конфигураций
   - переключение профиля из WebUI
   - подгрузка последнего сохраненного профиля при старте
*  Модифицированны эффекты "Огонь 2021", "Огонь 2012", ось У перевернута в соответсвии с ориентацией печати шрифтами
*  Effect Magma - invert Y axis
   - invert Y axis to match with GFX lib
   - make leapers bounce random a bit
*  Огонь 2012 передлека
   - эффект доведен состояния максимально приближенного к оригиналу от Mark Kriegsman
   - убрана излишняя "магия", ползунки регулируют вероятность искр и степень их затухания
*  bump to Tasmota core 2.0.18
   - fix NTP servers setup under EmbUI
*  fix some bugs in widgets
   - Виджет бегущей строки мог завершиться с ошибкой при деактивации
   - последующий интервал обновления погоды мог неверно устанавливаться при запуске виджета

## 3.7.0
+ Переход на облегченное ардуино ядро от Tasmota
  - значительно сокращен размер образа прошивки
  - use hacked HTTPClient lib that does not need mbedTLS and related code
+ Форматирование даты макросами std::strftime
+ Реализован стек слоёв для наложения на холст с использованием альфа-каналов
+ Часы/дата переделаны с использованием прозрачности в слоях
+ Реализована бегущая строка в слое для отображения погоды через сервис OpenWeather
+ Пайплайны для автосборки релизов и публикации бинарников на ГитХаб статик
+ Пайплайн-оповещение о релизах в Телеграмм
* правки в кукушке
* правки ссылок на странице управления


## 3.6.2
+ Код адаптирован под ArduinoJson 7
* fix: эффекты, у которых был отключен флаг "доступности для демо", всё равно выбирались в демо режиме
* реорганизованы настроки "другие"
  - Добавлен отдельный переключатель под "случайные параметры" в демо режиме
  - оптимизирована отрисовка страницы доп настроек
+ Функция "рассвет"/"закат"
  - "закат" - плавное затухание лампы/панели с привязкой к будильнику
  - "рассвет" - к будильнику привязывается структура запуска медленного повышения яркости
* rename 3 digit effect numbers to 2 digit
* fix crash when loading widget's configs

## 3.6.1 (2024-05-27)
* fix demo time save/restore
* fix displaying MP3 volume on TM1637 display
- Remove LinkedList dependency
* minor cleanup, readme update, links, etc...

## 3.6.0 (2024-05-13)
+ Factory firmware builds
  - on-demandfactory images builder CI pipeline
  - post_buildfactory.py based on Tasmota's builder will create full factory images
  - OTA images will also be collected and uploaded to artifacts
+ Microphone
  - force ADC resolution to 10 bit
  - move microphone gpio configuration to WebUI
  - block all mike operation if mike pin is undefined
+ PCNT HW accelerated Encoder
  библиотека энкодера заменена на ESP32Encoder с поддержкой аппаратного квадратурного декодра на PCNT движке esp32
  обработка энкодера полностью переписана и интегрированна с шиной сообщений в связке с "кнопкой"
  параметры энкодера настраиваются в живом режиме, поддерживаются 1х, 2х, 4х энкодеры
  переработата схема переключения эффектов с затуханием, работа фейдера отслеживается через шину событий
  оптимизированна схема переключения яркости при смене эффектов
  доработан экран тм для отображения громкости звука плеера и номера переключаемого эффекта
  WebUI settings for Encoder
+ Implement button lock checkbox
+ Most of the lamp's configuration variables moved to NVS
  - avoid useless config rewrites
+ Tabulated LOGs
+ Widgets manager that will handle creating/destructing widgets on-demand
+ Alarm clock
    Four alarms by default are availabe
    Each alarm could one of those types
     - one time
     - daily
     - workday
     - weekend
    Melody could be set per alarm
+ Cockoo/Talking clock
   - hour/half/quater notifications
   - selectable tunes for each notification interval
   - silent hours for Talking clock
* simplify fading, rework options saving
  - fader will be engaged only when panel's brightness is > FADE_LOWBRTFRACT
  - optimize lamp's flags save/restore to avoid useless rewrites on start
* Fix effect controls
  - Fix and simplify control selections
  - Removed dublicated speedFactor variables from effects controls
  - flatten mike flag options
* workaround race conditions in TaskScheduler
* Demo mode rework
  - simplify demo switching/saving, remove old enums for lamp normal/unnormal modes, etc...
  - rework timer control
  - avoid extra config rewrites on on power on
* Effects
   - EffectPuzzles - wrong row size calculation #70
   - EffectPuzzles add locking for resize
   - add locking for EffectCube2d
   - testris clock fix am/pm letters fall
   - fix TetrisClock crash in 12h mode
   - Oscillator run in demo mode when mike is disabled
* Clock widget
   - flickerless refresh using segmented area updates
   - other fonts, 3x5 font
   - chop off leading zero on small font
* DFPlayer adapter
   - fix various problems with start/stop tracks
* Other fixes
   - LEDDisplay fix crash when starting with blank configs
   - removed that Control 7 hack for enabling/disabling mike per effect
   - remove obsolete DS18B20 code
   - fix wrong value being published for power switch
- remove "sort" from effects configuration


## 3.5.0 (2024-02-27)
+ implement run-time configuration for address leds RGB color order option for WS2812, Closes #54
+ update windows batch installer
+ add font Awesome icons to UI buttons
+ reworked LOG macros, updated macro will allow to set severity level and component tag
* DFPlayer adapter
   - use forked DFMiniMp3 lib
   - keep cfg in json file
   - add effect track loop function
+ Button - reimplement button control
   - use new ESPAsyncButton library for button handling
   - implement event-based button<>lamp communication
   - implement UI configuration for button, gpio, logic level, etc...
   - implement UI configuration for button events, i.e. mapping actions to button events
   - implement UI configuration for button timings 
* Effects
   - removed rudiment "individual brightness" from effect configs
   - EffectFlags add control to randomly switch flags
   - fix TetrisClock orientation
   - исправлен эффект "Узоры" на широких экранах
   - fix fireworks running on large screens. Closes #47
+ TM1637 rework
   - tm's options are kept in a display.json file
   - modified 1637 driver to handle appended messages
   - TMDisplay class now handles events from a message bus
     - show IP on WiFi connect
     - show power On/Off
     - show Brightness change
     - tm display track brightness control from button events
+ Lamp class refactoring
   - replace EFFSWITCH enum with enum class effswitch_t
   - rename Lamp::effects member to Lamp::effwrkr
   - remove long obsolete sync_parameters()
   - rename overloaded Lamp::switcheffect to private Lamp::_switcheffect
+ add IPC to EmbUI.feeders event publisher
+ Implement ESP32 event loop bus for exchangind control messages between lamp's componets
   - control matrix MOSFET via event bus
   - power on/off events via event loop bus
   - brightness control events
   - effect switch events
- remove obsolete code
   - RTC module related libs and code
   - DS temp sensor related
   - E131 related code
   - remove MP3PLAYER define
   - remove obsolete ESP_USE_BUTTON define and related code
   - убрана кнопка "калибровка микрофона"
   - remove button actions from interfaces.cpp
   - remove old tm methood calls from encoder and rtc
   - alarm
   - events
   - gauge
   - some webui related code
   - code related to pending/current effect switching from EffectWorker
- Other
   - восстанавливать статус активности микрофона после перезагрузки. Closes #19
   - removed build_time define MIC_EFFECTS


## 3.4.0 (2023-12-01)
- Update EmbUI resources
- Update Builder scripts
- refactoring MQTT/HTTP API
   - make API for MQTT/HTTP compatible with WebSocket data messages format.
   - Integrate message exchange between APIs.
   - Removed obsolete code, i.e. sync_parameters(), http callback actions etc...
- refactoring code related to EmbUI API changes
   - deprecate old-style weak functions, replaced with assignable action handlers
   - sting literals refactoring to match EmbUI api change
   - major refactoring for interface function names, const literals, etc...
- avoid reboot on led stripe reconfig, when saving matrix config if gpio has not changed then avoid useless reboot
- external devices
   - removed TM1637_CLOCK define from config files, tm1637 suport is built-in by default, module is enabled if it's pins are defined through webui config
- WebUI
   - implement WebUI configuration page for HUB75 parameters setup
   - add tiled configuration setup for ws2812 matrixes
   - run-time switch between ws2812 and HUB75 panel output
   - hide obsolete functionality "Text", "Events"
   - removed "Кол-во файлов в папке MP3" setting from UI
+ HUB75 panels output
   - implement HUB75 backend engine for HUB75 panels via HUB75-I2S-DMA lib
   - hub75 configuration via API
   - add NO_CIE1931 option for HUB75 I2S lib
+ LedFB libarary
   -  implement LEDDisplay class
      output device access is now hidden behind LEDDisplay class,
      which provides methods to access canvas/overlay as memory-backed buffers.
      Output device specific implementation and overlay mixing is of no dependency on other components.
   - OverlayEngine class that manages canvas buffer binding to end device and overlay operations such as allocation, blending, back-buffering
   - introduce 'persistence' flag for effect indicating that it uses canvas buffer as pixel data storage and it should persist on ovelay operations (using back-buffer for this)
   - add support for LedTiles transformations.
      - Led matrixes or stripes of same topology could be combined into tiles
      - same kind of topology transformations supported for tiles as for Led stripe
- reworkied "Drawing" feature using OverlayEngine, simplified packet data structures for pixel data
- segregate effect calculation into sepparate Taks
   - a Task is created on-demand to run effect calculations and render result via OverlayEngine
- Effects fixes
   - Noise3dMap::fillNoise was using wrong x,y mapping
   - refactoring for EffectRadialFire, make it dimension agnostic
   - removed old "Clock Effect"
   - EffectPacific removed static vars, fixed color application
   - EffectSinusoid3 clear buffer on load
   - EffectBBalls limit num of balls to panel width
   - 3DNoise effect running on non-square panels
   - EffectComet runnning on non sq pane
   - EffectRingsLock - fix crashing when running on panel, some internal restructuring
   - EffectNoise crash on non rectangular canvas
   - EffectMaze was crashing on non-rect canvas
   - EffectBBalls changing number of balls could crash some times
   - refine EffectSmokeballs
     - максимальное число огней оганиченно ширина/4
     - огни бегают по всей ширине широкоформатной матрицы
     - добавлен контрол высоты огней
     - мелкие оптимизации
   - EffectLiquidLamp fix sporadic crashes on filter change
- platformio.ini - update libs definitions, set SemVers for known external libs


## 3.3.0 (2023-08-24)
- removed lamp configurations editor
- adjust UI related code to match EmbUI BAPI changes
- removed 8266 legacy - F() macro, FPSTR macro, PROGMEM
- fader changes
  - adjust lower fader brightness with FADE_LOWBRTFRACT parameter,
  - fixed brightness for fast fading
- use run-time tunable for save/restore on/off/demo state on power-up, Closes #24
- fix fire2018 dependence on 'brightness' variable, Closes #28
- reworked brightness control, add luma curves lib
   - removed Global/Individual brightness for effects, using only Global brightness from now on
   - ignore first "special" control for brightness in the code
   - introduce selectable luma curve correction for brightness, applies globally, could be overriden per each effect config
   - adjusted API/actions to work with global brightness only
   - brightness could be scaled to any range, i.e. 0%-100%, or 1-20 (default)
- includes alignment
- tm1637 fix for blinking dots
- add thread safety WA for effect switching via '<<','>>' UI buttons
- fix race condition in EffectShadows
- DFPlayer - fix crash on start with undefined pins
- LAMP power ON/OFF consistency
  - EffectWorker will reset active effect on switch-on
  - LAMP object will force-wipe the matrix when shutting OFF
    - when led fader is done
    - when switch-off without fader
    - when LAMP::frameShow() has been called but lamp is no state for drawing anything (it fixes issues with leftover artifacts when not using fader)
    - when LAMP::effectsTick() ended up in a no rerun state for effectsTimer scheduler
- fix potential out-of-bound access crash in GradientPaletteList::[] operator
- implement EffectWorker::switchEffect
    - regression when switching effects without fader
    - controls settings were not saved on switch
    - sometimes lamp crashed on switch
    - removed EffectCalc::pre_init()
    - replaced several similar methods for delayed effect switching with a single EffectWorker::switchEffect()
- all in a run-time matrix configuration
    - настройка вывода подключения матрицы из WebUI
    - настройка размеров матрицы из WebUI
    - настройка ориентации/топологии матрицы из WebUI
- LedFB - implement run-time topology transformation
- other fixes
    * fixed crash when accessin non-existing speedfactor control on empty controls list
    * fixed wrong loading of controls for non-fading effect switch
    * fix potential issue with dirty sleds buffer
    * fix argument reodreding Noise3dMap::lxy()
- rework drawing feature
    - adopted drawing functionality for my framework (js and mcu code)
    - drastically simplified backend side code, removed strings deserialization, parsing and processing
    - removed extra actions for drawing, using one callback for all data
    - adjusted front-end code to do most string conversion and serialize formatted data for backend
- implement additional 404 handler for WLED that does not break Captive Portal detection
- bye bye 8266!


## 3.2.0 (2023-07-18)
last release branch with esp8266 support

- disable WLED announce for 8266 (it crashes in sys context if adding MDNS announce for wled), won't fix
- annouce manifest for WLED mobile app
- removed most of _remote_action::RA* calls based on variadics and pointers, it's UB in C++
   reimplemented remote_action features with templated functions and EmbUI callback injection,
   making data/events flow in proper way reusing registered actions for WebUI
- rework AUX pin control actions, made it run-time ping configurable
- fix LOG macro warnings
- removed ace_editor from FS
- remove code related to WHITE_LAMP_MODE
- fix tm display dots blink


## v3.1.1 (2023-05-29)
 - исправлена сборка с TM1637 display
 - для энкодера упрощены вызовы из обработчика прерываний, длинные операции вынесены в loop()
 - fix issue with incorrect brightness on effect save
 - fix FIre2018 - last column is always off
 - fix in EffectMaze
 - EffectPuzzles random fix
 - fixed an issue buffer switch if effect tries to clear canvas on initialization
 - EffectBBalls - aligh balls
 - fix boolean controls

## v3.1.0 (2023-05-16)
 - исправлены проблемы сборки под обновленный фреймворк есп32 и платформу есп32 v6.1.7
 - введен класс кадрового CRGB буфера абстрагирующий топологию и тип устройства вывода
   - буфер допускает привязку/отвязку от FastLED, копирование, атомарный обмен и общие операции над RGB массивом
   - методы обращения к буферу и транляции под топологию матрицы из EffectMath упразднены в пользу работы через LedFB
   - буфера лампы под слои текста/рисовалки переведены на использование экземпляров LedFB, часть операций копирования заменена атомарной заменой
   - убраны флаги зеркалирования из объекта лампы, топология определяеся конфигурацией буфера
 - изменения в коде эффектов
   - множество эффектов переработанно с использованием структур сущностей и стандартных контейнеров
   - оптимизация использования памяти для эффектов
      - для части эффектов убраны излишние буфера и промежуточное копирование
      - эффекты с переменным числом объектов, вместе с изменением числа сущностей растет/уменьшается их контейнер вместо использования фиксированных массивов
   - промежуточные двумерные массивы для эффектов унифицированы в абстрактный шаблон Vector2D
   - переработаны эффекты на основе Noise3D Map
     - Noise3D Map выделен в отдельный класс с собственным буфером
     - унифицирован метод регенерации шума
   - переработан класс Boid и зависимые от него эффекты, убраны зависимость от статических макросов WIDTH/HEIGHT, добавлен контейнер для объектов стаи
   - все эффекты переведены на работу через фреймбуфер
      - убраны зависимости от макросов WIDTH/HEIGHT
      - убраны зависимости от статических констант/макросов производных WIDTH/HEIGHT
      - убраны все прямые обращения к глобальному экземпляру класса FastLED
   - весь код кроме объекта LedFB избавлен от зависимости на статические макросы WIDTH/HEIGHT и их производные

## v3.0.0 (2023-04-07) первый выпуск проекта после форка
 - добавлена http/mqtt команда для регулировки яркости лампы в процентах 0-100
 - добавлена http/mqtt команда для регулировки громкости мп3 плеера
 - добавлен класс Effcfg для управления конфигурацией эффектов, упразднены операции с создание тяжелых экземпляров класса EffectWorker при копировании конфигураций эффектов, работе затухания и пр.
 - раскрыто системное меню по-умолчанию, упразднена опция сборки 'SHOWSYSCONFIG'
 - при сборке с плеером настройки DFPlayer'а всегда показываются в WebUI, независимо от того подключен ли плеер
 - значики микрофона и нумерация эффектов в списках включена по-умолчанию, убрана опция, поозволяющая отключать эти символы
 - реализована буферизованная запись при генерации кеш-файлов и индекса на ФС
 - значительное ускорение процедур генерации кеш-файлов и индекса на ФС
 - упраздены кривые схемы и разнобой с медленной/быстрой/отложенной генерацией файлов списков эффектов, используется один унифицированный генератор
 - переработана схема подрузки конфигурации и переключения эффектов, устранены дублирующие вызовы, оптимизированна работа с файлами
 - реализовано корректное кеширование списков эффектов на стороне браузера, устранены излишние подгрузки в случае если списки не изменялись
 - переработан класс реализующий плавное изменение яркости
 - оптимизирована mqtt публикация, в случае если нет подключения с серверу, попытки публикации отменяются
 - оптимизированы классы GradientPaletteList, GradientPalette
 - удалена поддержка протокола ArduinoOTA, успользуется обновление через http
 - влит код из репозитория andy040670 примерно от 2021 года, устранены ошибки сборки
 - переработаны списки контролов UIControl
    - указатели заменены на smartpointers, реализованы конструкторы копирования, глубокие копии списков, устранение утечек памяти, ошибки работы с памятью, висячие указатели
 - к репозиторию настроена CI сборка
 - переработаны скрипты установки/сборки для windows (спасибо andy040670)
    - добавлены переменные для путей к репозиториям и зависимостям
    - убрана зависимость от внешней утилиты wget.exe
 - реструктуризация кода, файлов, сторонних бибилиотек
    - некоторые сторонние библиотеки убраны из репозитория и заменены внешними зависимостями
    - переименованы констатны TCONST_00XX, CMD_* в человекочитаемый вид
    - переименованы множество имен переменных, классов, макросов в соответсвии с общепринятым стилем
    - переработаны заголовочные файлы, перенесены определения и декларации в соответсвии с логической принадлежностью файлов, код методов перенесен в соответствующие cpp файлы
    - переработаны инклюды заголовочных файлов в соответсвии с минимально необходимыми зависимостями
    - из репозитория удалены посторонние бинарные файлы
 - исправлены множество ошибкок в коде работы с эффектами - вылеты за границы массивов, деление на ноль, утечки и излишний расход памяти, оптимизация циклов и т.п.
    - EffectSplashBals
    - EffectOsc
    - EffectLeapers
    - EffectPicasso
    - EffectMagma
    - EffectNexus
    - EffectLiquidLamp
    - EffectPicasso
    - EffectSmokeballs
    - EffectBBalls
    - EffectMaze
    - EffectWrain
    - Puzzle
    - EffectSmokeballs
    - EffectPolarL
    - EffectPacific
    - EffectStarShips
    - EffectFire2021
    - EffectCube2d
    - EffectPopcorn
    - EffectPuzzles
    - EffectRadialFire
    - EffectWcolor
    - new Effect - Tetris Clock