# FireLamp_JeeUI — техническое руководство по исходникам

> Учебный разбор upstream-проекта **[vortigont/FireLamp_JeeUI](https://github.com/vortigont/FireLamp_JeeUI)**
> (ветка `master`, версия `4.2.x`, на момент анализа commit `df02d7a1`).
> Цель файла — дать целостную карту проекта: как он собран, как запускается, как
> взаимодействуют Lamp / Display / EffectWorker / ModuleManager / EmbUI, где и в
> каком формате лежат все JSON-конфиги и настройки NVS, какие есть устройства и
> как добавлять новые эффекты, модули и элементы управления.
>
> В конце есть отдельный раздел про наш форк **DP3264S / FM6373**
> (`kostya4000/FireLamp_JeeUI_DP3264S`) — что там отличается и почему.

---

## Оглавление

1. [Обзор проекта и зависимостей](#1-обзор-проекта-и-зависимостей)
2. [Сборка, прошивка, образы](#2-сборка-прошивка-образы)
3. [Запуск: `setup()`, `loop()`, задачи, события](#3-запуск-setup-loop-задачи-события)
4. [Ядро: `Lamp`](#4-ядро-lamp)
5. [Дисплей: `LEDDisplay`, `display.json`, overlay](#5-дисплей-leddisplay-displayjson-overlay)
6. [Эффекты: `EffectWorker`, `EffectCalc`, JSON-конфиги](#6-эффекты-effectworker-effectcalc-json-конфиги)
7. [Модули: `ModuleManager`, `GenericModule`, 7 модулей](#7-модули-modulemanager-genericmodule-7-модулей)
8. [Периферия: TM1637, кнопка/энкодер, DFPlayer, GPIO](#8-периферия-tm1637-кнопкаэнкодер-dfplayer-gpio)
9. [WebUI: EmbUI, `ui.json`, шаблоны, actions, HTTP](#9-webui-embui-uijson-шаблоны-actions-http)
10. [Файловая система и NVS: сводные таблицы](#10-файловая-система-и-nvs-сводные-таблицы)
11. [Как расширять проект](#11-как-расширять-проект)
12. [Подводные камни и диагностика](#12-подводные-камни-и-диагностика)
13. [Наш форк DP3264S / FM6373](#13-наш-форк-dp3264s--fm6373)

---

## 1. Обзор проекта и зависимостей

### 1.1 Концепция

FireLamp_JeeUI — прошивка для ESP32/ESP32-S3, превращающая контроллер в универсальный
движок адресных LED-матриц/лент (WS2812 через RMT/FastLED) и RGB-панелей HUB75
(Wi-Fi информер, «огненная лампа», часы, бегущая строка, будильник).

Главный принцип — **всё конфигурируется во время работы через WebUI**, без
пересборки под конкретную плату:

- тип экрана, размеры, пины, частота, тайлинг — `/display.json`;
- кнопка/энкодер/события — `/benc.json`;
- TM1637 — секция `tm1637` в `/display.json`;
- DFPlayer MP3 — `/dfplayer.json`;
- GPIO (FET питания панели, I2C) — `/gpio.json`;
- эффекты — `/eff/<effect>.json` + манифест `/eff/controls.json`;
- список/флаги эффектов — `/effects_idx.json`;
- модули — `/clock.json`, `/txtscroll.json`, `/sensors.json`, `/omnicron.json`,
  `/weather.json`, `/narodmon.json`, `/modules.json`;
- общие настройки лампы и флаги — NVS namespace `lamp`;
- включённость модулей — NVS namespace `module`.

### 1.2 Ключевые библиотеки

Из `platformio.ini`:

| Библиотека | Назначение |
|---|---|
| **EmbUI** (`vortigont/EmbUI ~4.3.4`) | WebUI-фреймворк: WebSocket/HTTP сервер, описание интерфейса через JSON, actions, `ui.json`, Mustache-шаблоны |
| **LedFB** (`vortigont/LedFB`) | шаблонный LED-фреймбуфер и 2D-канвас `LedFB<CRGB>`, `LedFB_GFX` |
| **ESP32-HUB75-MatrixPanel-I2S-DMA** (`3.0.15`) | HUB75-бэкенд по умолчанию (`ESP32HUB75_DisplayEngine`) |
| **FastLED** | WS2812/RMT-бэкенд и палитры |
| **U8g2** | шрифты для текста/часов (25 шрифтов в `src/fonts.h`) |
| **Arduino_Canvas_Mono** (из Arduino_GFX) | монохромный канвас-маска для текста поверх эффекта |
| **luma** (`lib/luma`) | кривые коррекции яркости (`binary`, `linear`, `cie1931`, `exponent`, `sine`, `square`) |
| **ESPAsyncButton** (`ESPAsyncButton`) | асинхронные события кнопки (click, longPress, autoRepeat, multiClick, encoder) |
| **ESP32Encoder** (`madhephaestus/ESP32Encoder`) | PCNT-энкодер |
| **DFMiniMp3** (`vortigont/DFMiniMp3`) | DFPlayer Mini |
| **TM1637** (`vortigont/TM1637`) | доп. 7-сегментный дисплей |
| **CronoS** (`vortigont/CronoS`) | планировщик задач с cron-синтаксисом (модуль OmniCron) |
| **esp32-flashz** | OTA-обновление с распаковкой gzip/zlib «на лету» (`-DFZ_WITH_ASYNCSRV -DFZ_NOHTTPCLIENT`) |
| BME280 / SGP30 / HTU2xD & Si70xx / BM8563 / uRTCLib | датчики и RTC |

Глобальные build flags (`[flags]` в `platformio.ini`):

```
-DNETWORK_EVENTS_MUTEX
-DCONFIG_ASYNC_TCP_STACK_SIZE=8192
-DFZ_WITH_ASYNCSRV -DFZ_NOHTTPCLIENT -DNO_GLOBAL_UPDATE
-DLEDFB_WITH_HUB75_I2S -DNO_GFX -DNO_CIE1931
-DESP32_ARDUINO_NO_RGB_BUILTIN
-DEMBUI_IDPREFIX='"FireLamp"'
```

Опционально: `-DMAX_FPS=50` (по умолчанию тоже 50), `-DLAMP_DEBUG_LEVEL=...`
(0/1 error, 2 warning, 3 info, 4 debug, 5 verbose; для сборки без отладки
можно 0/1, `main.h` задаёт версию `LAMPFW_VERSION_*`).

### 1.3 Платформа

`platform = https://github.com/tasmota/platform-espressif32/releases/download/2026.05.50/platform-espressif32.zip`
— Tasmota Arduino Core 3.3.8 / ESP-IDF 5.5.4. В `[env]` задано:

```ini
framework = arduino
board_build.filesystem = littlefs
board_build.littlefs_version = 2.0
```

> **Важно**: `board_build.littlefs_version = 2.0` критично. Бандловый
> `mklittlefs` 4.0 из PlatformIO умеет писать образы on-disk версии 2.1, которые
> Arduino LittleFS этой платформы **не монтирует** — прошивка молча
> форматирует раздел и теряет все конфиги. Подробнее в разделе 12.

---

## 2. Сборка, прошивка, образы

### 2.1 Окружения PlatformIO

`platformio.ini`:

| env | Плата / особенности | Разделы |
|---|---|---|
| `esp32` (default) | `wemos_d1_mini32`, ESP32, 4 МБ | `extra/esp32_4MiB.csv` |
| `esp32debug` | то же + debug-логи | `extra/esp32_4MiB.csv` |
| `esp32S3` | `lolin_s3`, ESP32-S3 | `extra/esp32_4MiB.csv` |
| `esp32S3_16MiB` | ESP32-S3 + 16 МБ | `extra/default_16MB.csv` |
| `huidu_hdwf2` | плата Huidu HD-WF2 (файл `boards/huidu_hd_wf2.json`), ESP32-S3 8 МБ | `extra/default_8MB.csv` |

`huidu_hd_wf2.json` задаёт флаги:

```
-DARDUINO_HUIDU_HD_WF2 -DBOARD_HAS_PSRAM
-DARDUINO_USB_MODE=1 -DARDUINO_RUNNING_CORE=1 -DARDUINO_EVENT_RUNNING_CORE=1
-DARDUINO_USB_CDC_ON_BOOT=1
```

CI-окружения (`ci_envs.ini`, подключается через `extra_configs`):

| env | Что делает |
|---|---|
| `esp32_4M` | `esp32` + `post_buildfactory.py` |
| `esp32_16M` | `esp32thing_plus` + `default_16MB.csv` + factory |
| `esp32S3_4M` | `esp32S3` + factory |
| `esp32S3_16M` | `esp32S3_16MiB` + factory |
| `hdwf2` | `huidu_hdwf2` + `extra/post_add_hdwf2_configs.py` + factory |

Скрипты `user_*.ini` в корне подхватываются автоматически и не перезаписываются
при обновлении репозитория (удобно для личных env).

#### Файлы разделов

- `extra/esp32_4MiB.csv` — nvs `0x9000/0x5000`, otadata `0xe000/0x2000`,
  app0 `0x10000/0x190000`, app1 `0x1a0000/0x190000`, spiffs `0x330000/0xd0000`.
- `extra/default_8MB.csv` — app0 `0x10000/0x1b0000`, app1 `0x1c0000/0x1b0000`,
  spiffs `0x370000/0x490000`.
- `extra/default_16MB.csv` — app0 `0x10000/0x1b0000`, app1 `0x1c0000/0x1b0000`,
  spiffs `0x370000/0xc90000`.
- `extra/esp32s3_8MB.csv`, `extra/esp32_4MiB_noota.csv`, `extra/noota.csv`,
  `extra/esp32c3_4MiB.csv` — альтернативные варианты.

Название раздела для FS — `spiffs` (исторически), но файловая система — **LittleFS**.

### 2.2 Скрипты сборки (`extra/`)

1. **`pre_embedres.py`** (pre-build скрипт, вызывается перед сборкой).
   - Сжимает (zopfli, если установлен, иначе gzip) перечисленные в `in_gz_files`
     ресурсы в `embed/*.gz`:
     `resources/html/index.html`, `js/ui.json`, `js/ui.i18n.json`, `js/infrmr.js`,
     `css/style.css`, `css/style_dark.css`, `css/style_light.css`.
   - Генерирует `embed/embed.h` с `extern const uint8_t ..._start[]/_end[]`
     для всех embed-файлов и константой `__BUILD_TSTAMP` (timestamp).
   - Остальные файлы (`embui.js.gz`, `ui_embui*.json.gz`, `pure.css.gz`,
     `menu*.webp`, `lodash.js.gz`, `tz.json.gz`, иконки и т.п.) лежат в
     репозитории уже сжатыми или подключаются как embed_files в `platformio.ini`.

2. **`post_buildfactory.py`** (post-build).
   - Собирает LittleFS-образ из `data/` в `.pio/build/<env>/littlefs.bin`
     через `mklittlefs -c data -s <SPIFFS size>`.
   - Вызывает `esptool merge-bin` и создаёт
     `.pio/build/<env>/factory.<env>.bin`:
     `bootloader` @ `0x0`, `partitions.bin` @ `0x8000`, `boot_app0.bin` @ `0xe000`,
     `<PROGNAME>.bin` @ `app0` (`0x10000`), `littlefs.bin` @ `spiffs offset`.
   - Переименовывает приложение в `.pio/build/<env>/firmware.<env>.bin`.
   - Если `UPLOAD_PROTOCOL == esptool`, подменяет `UPLOADCMD` на запись
     приложения+FS по указанным адресам.

3. **`post_add_hdwf2_configs.py`** — перед сборкой `littlefs.bin` временно
   копирует `profiles/hu-wf2/*.json` в `data/`, а после — удаляет их и делает
   `git reset --hard HEAD` (внимание: сбрасывает незакоммиченные правки).

4. **`post_flashz.py`** — пример OTA-загрузки: `pio run -e ota -t upload`
   отправляет `.bin` HTTP POST на `upload_port` (`http://firelamp/update`) с
   полем `img=fw|fs`, при `upload_flags = mode_z` сжимает zlib и отправляет
   `firmware.bin.zz`. Со стороны устройства это принимает `esp32-flashz` +
   EmbUI `/update`.

### 2.3 Команды

```bash
# собрать прошивку (без FS) для env
pio run -e esp32

# собрать LittleFS-образ из data/
pio run -e esp32 -t buildfs

# прошить прошивку и FS (с пересборкой)
pio run -e esp32 -t upload
pio run -e esp32 -t uploadfs

# после pio run (upload) появляются:
#   .pio/build/<env>/firmware.<env>.bin   — приложение (offset 0x10000)
#   .pio/build/<env>/factory.<env>.bin    — полный образ (offset 0x0)
#   .pio/build/<env>/littlefs.bin         — FS-образ (offset spiffs)
```

Ручная прошивка полного образа:

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 460800 write_flash 0x0 factory.<env>.bin
# только приложение (OTA/без потери LittleFS) — по адресу 0x10000 (app0)
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 460800 write_flash 0x10000 firmware.<env>.bin
```

Важно: `factory.<env>.bin` содержит LittleFS, во время прошивки он перезаписывает
раздел FS (конфиги в FS пользователя будут потеряны; NVS в factory-образе не
содержится и обычно остаётся нетронутым, если не стирать весь flash).

### 2.4 GitHub Actions

В `.github/workflows/`:

- `pio_build.yml` — CI-сборка/проверка;
- `builder_factory.yml` — собирает `factory.*.bin` и `firmware.*.bin` для
  матрицы env (`esp32_4M`, `esp32_16M`, `esp32S3_4M`, `esp32S3_16M`), загружает
  артефакты;
- `release_maker_runner.yml` — ручной workflow: сборка env и загрузка
  `firmware_<ref>.zip` / `factory_<ref>.zip` в draft GitHub Release и на
  GH Pages `vortigont/ESPWebFlasher/FireLamp/bin` (нужны секреты);
- `mk_release_assets.yml`, `tg_cust_rel_msg.yml`, `tg_rel_notify.yml`,
  `mk_tst.yml`, `gh_pub.yml_` — вспомогательные/тестовые.

---

## 3. Запуск: `setup()`, `loop()`, задачи, события

### 3.1 `main.cpp`: `setup()`

Порядок вызовов (важен!):

```cpp
void setup() {
    // 1. Serial / USB-CDC (если ARDUINO_USB_CDC_ON_BOOT==1, ждём 2 с)
    // 2. Запуск собственной шины событий
    evt::start();
    // 3. Статические HTTP-обработчики встроенных ресурсов
    set_static_http_handlers();
    // 4. EmbUI: загрузка конфига, Wi-Fi, сервисы, WebUI
    embui.begin();
    embui.setPubInterval(30);
    // 5. Регистрация actions/настроек лампы и дисплея
    embui_actions_register();
    // 6. Читает /display.json и создаёт LED-движок и канвас
    display.start();
    // 7. Периферия (читает /display.json -> tm1637, /benc.json, /dfplayer.json)
    tm1637_setup();
    button_cfg_load();
    dfplayer_cfg_load();
    // 8. Инициализация лампы: NVS, эффекты, демо, подписка на LAMP_SET_EVENTS
    myLamp.lamp_init();
    // 9. Публикация событий LAMP_CHANGE_EVENTS в EmbUI feeders (WebSocket/MQTT)
    esp_event_handler_instance_register_with(evt::get_hndlr(),
        LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, event_publisher, NULL, NULL);
    // 10. GPIO-контроллер (FET, I2C) — /gpio.json
    gpio_ctl.start();
    // 11. Модули: старт сохранённых в NVS module и регистрация их handlers
    zookeeper.start();
    zookeeper.setHandlers();
}
```

`loop()` минималистичен:

```cpp
void loop() {
    embui.handle();
    vTaskDelay(1);
}
```

> Почти вся логика — в отдельных задачах FreeRTOS и в event loop. `display.start()`
> должен вызываться **до** `myLamp.lamp_init()` (Lamp/EffectWorker берут канвас
> из `display`). `embui.begin()` идёт до `display.start()` в upstream; в нашем
> форке FM6373 инициализируется раньше Wi-Fi (см. раздел 13).

### 3.2 Задачи и таймеры

- **`evt_loop`** (`evt::start()` в `src/evtloop.cpp`):
  `esp_event_loop_create`: очередь 8, приоритет 1, стек 4096 (5120 при
  `LAMP_DEBUG_LEVEL`), ядро `ARDUINO_RUNNING_CORE`.
  Все события кидаются через `esp_event_post_to(evt::get_hndlr(), ...)` с
  `portMAX_DELAY` (макросы `EVT_POST`, `EVT_POST_DATA`).
- **`EFF_WRKR`** (`EffectWorker::_start_runner()`):
  `xTaskCreatePinnedToCore`, стек 1536 (2048 с `LAMP_DEBUG_LEVEL`),
  приоритет `tskIDLE_PRIORITY+1`, ядро `CONFIG_ARDUINO_RUNNING_CORE`
  (на плате Huidu — 1). Кадр расчитывается раз в `1000/MAX_FPS` мс (50 fps =
  20 мс); используется `xTaskDelayUntil`.
- **TaskScheduler `ts`** + **CronoS** — периодические задачи (`Task`-объекты):
  эффект-воркер, `MP3PlayerController` (poll раз в 100 мс), модули
  (`ClockModule`, `AlarmClock`, `ModTextSource`, `ModWeatherSource`,
  `ModNarodMonSource`, `SensorManager` — раз в секунду / раз в interval),
  отложенные задачи (автосохранение `EffConfiguration`, перезагрузка через 5 с,
  демо-таймер `demoTask`, `LEDFader`).
- **PCNT_Encoder** — свой FreeRTOS-таймер на 250 мс, опрашивает счётчик и шлёт
  события `EBTN_ENC_EVENTS`.
- **AsyncWebServer / AsyncTCP / AsyncUDP / DNSServer / MQTT** —EmbUI.
- **LEDDisplay engine** — вывод на панель (в upstream HUB75 DMA работает в
  своём прерывании/DMA; в форке — отдельные задачи Builder/Sender).

### 3.3 Шина событий

`evtloop.h` объявляет 4 базы событий + две от кнопок:

| База | Назначение |
|---|---|
| `LAMP_SET_EVENTS` | команды на изменение состояния (set-команды) |
| `LAMP_GET_EVENTS` | запросы состояния (на них публикуется `LAMP_STATE_EVENTS`) |
| `LAMP_STATE_EVENTS` | публикация состояния (текущий запрос/ответ) |
| `LAMP_CHANGE_EVENTS` | уведомления об изменении (на них реагируют UI, кнопки, MP3, модули) |
| `EBTN_EVENTS`, `EBTN_ENC_EVENTS` | события кнопки и энкодера (из ESPAsyncButton) |

Основные ID — `enum class evt::lamp_t : int32_t`:

| Диапазон | События |
|---|---|
| 10–14 | `pwr=10`, `pwron`, `pwroff`, `pwrtoggle`, `pwronengine` |
| 20–25 | `brightness=20`, `brightness_nofade`, `brightness_lcurve`, `brightness_scale`, `brightness_step`, `gradualFade` |
| 30–34 | `effSwitchTo=30`, `effSwitchNext`, `effSwitchPrev`, `effSwitchRnd`, `effSwitchStep` |
| 40–44 | `mp3vol=40`, `mp3volstep`, `mp3mute`, `mp3unmute`, `mp3state` |
| 50–52 | `cockoo=50`, `alarmTrigger`, `alarmStop` |
| 60–61 | `demo=60`, `demoTimer` |
| 100–102 | `btnLock=100`, `btnUnLock`, `btnLockState` |
| 110 | `encoderMode` |
| 250–253 | `modClk=250`, `modClkPreset`, `modTxtScroller`, `modTxtScrollerPreset` |
| 1000–1001 | `fadeStart=1000`, `fadeEnd` |

Кто на что подписан:

| Обработчик | Базы | Что делает |
|---|---|---|
| `Lamp::event_hndlr` | все 4 (`ESP_EVENT_ANY_BASE`, `ANY_ID`) | `SET` → команды; `GET` → отвечает в `STATE`; `STATE`/`CHANGE` → завершение фейда (`fadeEnd`) |
| `event_publisher` (`interface_actions.cpp`) | `LAMP_CHANGE_EVENTS` | публикует в EmbUI feeders `dev_pwrswitch`, `dev_brightness`, `dev_brtscale` и т.д. |
| `EffectWorker` (`_start_runner`/`Lamp` события) | `LAMP_SET_EVENTS` обрабатывает `Lamp`; переключение эффекта шлёт `LAMP_CHANGE_EVENTS:effSwitchTo` | уведомление MP3 и внешних модулей |
| `ModuleManager::_cmdEventHandler` | `LAMP_SET_EVENTS` | `modClk`, `modClkPreset`, `modTxtScroller`, `modTxtScrollerPreset` |
| `ButtonEventHandler` | `EBTN_EVENTS`, `EBTN_ENC_EVENTS`, `LAMP_CHANGE/SET/STATE` | кнопка/энкодер → `LAMP_SET_EVENTS`; знает `pwron/pwroff`, `btnLock/btnUnLock`, `alarmTrigger` |
| `GPIO_Controller` | `LAMP_CHANGE_EVENTS` | `pwron` → включает FET панели, `pwroff` → выключает |
| `ClockModule` | `LAMP_CHANGE_EVENTS` и `LAMP_STATE_EVENTS` | `pwron` включает отрисовку, `pwroff` выключает |
| `AlarmClock` | `LAMP_CHANGE_EVENTS` (`fadeEnd`) | ждёт завершения фейда заката |
| `ModWeatherSource`/`ModNarodMonSource` | не подписаны на события (работают по таймеру) | — |
| `OmniCron` | `LAMP_CHANGE_EVENTS`, `LAMP_STATE_EVENTS` | отслеживает питание, выполняет cron-задачи |
| `MP3PlayerController` | `LAMP_CHANGE`, `LAMP_SET`, `LAMP_GET` | `effSwitchTo` (треки эффектов), `cockoo`, `alarmTrigger`, `alarmStop`, `mp3vol*`, `mp3mute*`, `pwroff` (stop) |

Макросы:

```cpp
EVT_POST(base, id)                                   // без данных
EVT_POST_DATA(base, id, ptr, size)                   // с данными (копируются в очередь)
```

Данные для `SET`-команд — указатель на значение:
`int`/`int32_t`/`uint32_t`, `evt::gradual_fade_t`, строка/указатель не
передаются (для строк используют другие каналы).

---

## 4. Ядро: `Lamp`

`src/lamp.h`, `src/lamp.cpp`. Глобальный экземпляр: `Lamp myLamp;`.

### 4.1 Состояние

```cpp
struct LampFlags {            // битовое поле, сохраняется как uint32_t
  restoreState:1;             // восстанавливать сост. при включении
  pwrState:1;                 // было включено
  fadeEffects:1;              // плавное переключение/яркость
  demoMode:1;                 // демо
  demoRndOrderSwitching:1;    // случайный порядок эффектов в демо
  demoRndEffControls:1;       // случайные настройки эффектов в демо
  reserved6:1;
  wipeOnEffChange:1;          // очищать экран при смене эффекта
  ... reserved ...
  initialized:1;              // только runtime, в NVS не пишется
};
union LampFlagsPack { uint32_t pack; LampFlags flag; ... };
```

- `opts` — сохраняемые флаги (из NVS).
- `vopts` — текущие runtime-флаги (`pwrState`, `demoMode` и т.д.).
- `_brightnessScale` (по умолчанию 20) — шкала яркости (`dev_brtscale`).
- `_curve` — кривая luma (`cie1931` по умолчанию).
- `globalBrightness` — целевая яркость в единицах шкалы (`0.._brightnessScale`).
- `demoTime` — период смены эффектов в демо (по умолчанию 60 с).

### 4.2 NVS namespace `lamp`

| Ключ | Тип | Что хранит |
|---|---|---|
| `lampFlags` | uint32 | `opts.pack` |
| `bright` | uint8 | `globalBrightness` |
| `dev_brtscale` | uint8 | `_brightnessScale` |
| `DemoTime` | uint32 | `demoTime` (секунды) |
| `eff_idx` | uint32 | последний эффект (сохраняется только когда не демо) |
| `dev_btnlock` | bool | блокировка кнопки (`ButtonEventHandler`) |
| `mp3vol` | int8/uint8 | громкость DFPlayer |
| `mp3mute` | bool | немой режим DFPlayer |

(Константы объявлены в `src/char_const.h`; ключи `T_drawing`, `T_encoder` и т.п.
существуют как строки, но фактически конфиги устройств сейчас лежат в JSON на FS.)

### 4.3 `lamp_init()`

1. Регистрирует EmbUI actions `demoOn`, `demoRndCtrls`, `demoRndOrder`.
2. `effwrkr.embui_register()` — actions управления эффектами.
3. `_events_subsribe()` — подписка на все базы.
4. Читает NVS `lamp`: `lampFlags`, `bright`, `dev_brtscale`, `DemoTime`.
5. `_brightness(0, true)` — выставляет 0.
6. `effwrkr.loadIndex()` — список эффектов + `/effects_idx.json`.
7. Если в NVS есть `eff_idx`, переключает эффект (`_switcheffect(num, false, eff)`).
8. Если `fadeEffects` — ставит `fadeState = 1` (плавное появление).
9. Если `restoreState == false` — на этом всё (лампа остаётся выключенной).
10. Иначе восстанавливает `demoMode`, создаёт `demoTask`, при `pwrState`
    вызывает `power(true)`.

### 4.4 Управление питанием, яркостью, демо

- **`power(bool)`**: включает/выключает движок эффектов (`effectsTimer`),
  перезапускает `demoTask`; при выключении с `fadeEffects` запускает
  `LEDFader->fadelight(0, FADE_TIME)` и по завершении (событие `fadeEnd`)
  выключает эффекты и шлёт `LAMP_CHANGE_EVENTS:pwroff`.
- **Яркость**: `setBrightness(tgtbrt, fade)` — если задан fade (или он в
  пресете `fade_t::preset`), использует `LEDFader`; иначе сразу применяет.
  Маппинг: `luma::curveMap(_curve, brt, 255, _brightnessScale)` в `_brightness`,
  обратный — `curveUnMap`. Результат пишется в `display.brightness()` и NVS
  `bright`.
- **`LEDFader`**: синглтон, шагает яркость по таймеру, по завершении шлёт
  `LAMP_STATE_EVENTS:fadeEnd`.
- **Демо**: `setDemoMode(bool)`; `demoNext()` → `switcheffect(next|rnd)`
  (в зависимости от `demoRndOrderSwitching`); `demoTask` периодический.
- **`switchEffect`**: `Lamp::_switcheffect(effswitch_t, fade, eff)`: если нужен
  fade — плавное гашение (ниже `FADE_LOWBRTFRACT` доли шкалы затухание
  пропускается), затем `EffectWorker::switchEffect` и плавное зажигание.
- **`gradualFade(evt::gradual_fade_t{fromB,toB,duration})`** — неблокирующее
  изменение яркости (для рассвета/заката/будильника).
- **`switcheffect` при переключении эффекта** в не-демо режиме сохраняет
  `eff_idx` в NVS.

---

## 5. Дисплей: `LEDDisplay`, `display.json`, overlay

`src/display.hpp`, `src/display.cpp`. Глобальный объект `LEDDisplay display;`.

### 5.1 Модель

```
LEDDisplay
 ├─ _etype: engine_t { ws2812 = 0, hub75 = 1 }
 ├─ _canvas: LedFB<CRGB>            — пиксельный буфер эффекта
 ├─ _gfx: LedFB_GFX                 — 2D-API для канваса
 ├─ _dengine: DisplayEngine<CRGB>   — бэкенд вывода
 ├─ tiles: LedTiles                 — трансформация раскладки (только ws2812)
 └─ _stack: list<overlay_cb_t>      — стек оверлеев (часы, текст)
```

- `_canvas` и `_gfx` создаются один раз при старте движка.
- `overlay_cb_t { id; function<void(LedFB_GFX*)> callback; }` — каждый оверлей
  (ClockModule, TextQRenderer) добавляет/удаляет callback через
  `display.attachOverlay()/detachOverlay(id)`.
- `display.show()`:
  1. при включённом double buffer (`_use_db`) копирует front → back;
  2. по очереди вызывает callback'и всех оверлеев — они рисуют поверх канваса
     через `drawBitmap_bgfade`, `drawBitmap_alphablend`, `drawBitmap_scale_colors`;
  3. `_dengine->show()` — отправляет буфер в панель/ленту;
  4. при double buffer делает flip.
- `canvasProtect(bool)` включает/выключает double buffer движка (`_use_db`).

### 5.2 `display.json`

Читается в `LEDDisplay::start()` через `embuifs::deserializeFile(doc, "/display.json")`.
Корневая структура:

```json
{
  "dtype": 1,
  "ws2812": { ... },
  "hub75":  { ... },
  "tm1637": { ... }
}
```

- `dtype` = **0** — WS2812/RMT, **1** — HUB75. Если `dtype` отсутствует или не 1,
  запускается ws2812-ветка.
- Если `/display.json` отсутствует/битый — `display.start()` возвращает `false`,
  движок не стартует. В upstream в `data/` его нет: файл создаётся при первом
  сохранении параметров экрана в WebUI (или положите вручную).
- `tm1637_setup()` читает этот же файл, секцию `tm1637`.

#### Секция `ws2812`

Использует `LedTiles` (`tiles`, `tileLayout`) и `ESP32RMTDisplayEngine` +
FastLED (color order, лимит тока). Ключи:

| Ключ | Смысл |
|---|---|
| `mx_gpio` | GPIO данных матрицы/ленты (-1 = выключено) |
| `col_order` | порядок цветов: 0=RGB, 1=RBG, 2=GRB, 3=GBR, 4=BRG, 5=BGR |
| `CLmt` | лимит тока FastLED, мА (по умолчанию 2500) |
| `width`, `height` | размер одной плитки (w×h) |
| `wcnt`, `hcnt` | число плиток по X/Y |
| `snake`, `vertical`, `vflip`, `hflip` | раскладка внутри плитки (змейка, вертикальная, зеркала) |
| `tsnake`, `tvertical`, `tvflip`, `thflip` | раскладка плиток в каскаде |

`set_ledstrip` (EmbUI action `display_ws2812`) сохраняет секцию и, если
нужно, перезагружает контроллер (смена GPIO/движка → `ESP.restart()` через 5 с).
`LEDDisplay::updateStripeLayout()` на лету меняет раскладку/размер без рестарта.

#### Секция `hub75`

Конфигурирует `HUB75_I2S_CFG` (библиотека `ESP32-HUB75-MatrixPanel-I2S-DMA`):

| Ключ | Смысл |
|---|---|
| `width`, `height` | размер панели |
| `R1,G1,B1,R2,G2,B2` | GPIO данных (верхний/нижний ряд) |
| `A,B,C,D,E` | GPIO адресов строк (E может быть -1) |
| `CLK`, `LAT`, `OE` | управляющие GPIO |
| `driver` | драйвер (`shift_driver`, enum HUB75_I2S_CFG): 0=generic, 1=FM6124, 2=FM6126A, 3=ICN2038S, 4=MBI5124, 5=DP3246_SM5368 (в форке добавлен DP3264S/FM6373) |
| `clkrate` | частота I2S clock (по умолчанию 8 000 000 Гц) |
| `clkphase` | фаза CLK (bool) |
| `colordpth` | глубина цвета (по умолчанию 6 бит) |
| `minrr` | минимальная частота обновления, Гц (по умолчанию 60) |
| `latblank` | затенение LAT (по умолчанию 2) |

`set_hub75` (action `display_hub75`) сохраняет секцию и **всегда планирует
перезагрузку через 5 секунд**. Для изменения HUB75-конфига нужен рестарт.

#### Секция `tm1637`

| Ключ | Смысл |
|---|---|
| `enabled` | включить доп. дисплей |
| `CLK`, `data` | GPIO CLK и DIO |
| `brtOn`, `brtOff` | яркость при включённой/выключенной лампе (0 — погасить) |
| `clk12h` | 12-часовой формат |
| `lzero` | ведущий ноль в часах |

`tm1637_configure()` вызывается при старте и при сохранении (`getset_tm1637`),
создаёт/удаляет объект `TMDisplay`, настраивает яркость/формат; `tm1637->init()`.

### 5.3 Другие методы

- `brightness(uint8_t)` / `brightness()` — яркость бэкенда (для HUB75 хранит
  `_brt`, для WS2812 — `FastLED.getBrightness()`).
- `setCurrentLimit()`, `setGPIO()`, `getGPIO()`, `setColorOrder()`,
  `getColorOrder()`, `getCanvas()`, `clear()`, `getLayout()`.
- `print_stripe_cfg()` — лог раскладки.

---

## 6. Эффекты: `EffectWorker`, `EffectCalc`, JSON-конфиги

### 6.1 Перечисление и таблицы

`src/effects_types.h`:

```cpp
enum class effect_t : uint32_t { empty = 0, whitelight, colors, attractor, balls, bouncingballs, ... whirls };
```

- **Порядок enum менять нельзя** — численные значения сохраняются в NVS
  (`lamp/eff_idx`), в `/effects_idx.json`, в конфигах других модулей
  (`eff_idx`, `sunrise_eff`, `dusk_eff`). Новые эффекты можно только
  **добавлять в конец** enum.
- `fw_effects_nameindex` — массив из 50 строковых имён (`"empty"`, `"bouncingballs"`, ...),
  **индекс обязан совпадать с enum** `effect_t` по порядку. Используется для имён
  файлов `/eff/<name>.json` и логов.
- `fw_effects_index` — массив из **15** эффектов, доступных по умолчанию (их
  загружает `_load_default_fweff_list()`):

  ```
  empty, bouncingballs, fireveil, fire2012, liquidlamp, magma, metaballs,
  nexus, picassoBalls, picassoShapes, radialfire, smokeballs, whirls, noise3d, flock
  ```

  Остальные эффекты присутствуют в `effect_t` и `_spawn`-маппинге, но не
  попадают в список, пока не будут добавлены в `fw_effects_index` (или
  добавлены в `/effects_idx.json`, однако `loadIndex()` умеет только обновлять
  флаги/кривую уже существующих в списке записей, а не добавлять новые).
  `empty` всегда индекс 0, на него есть fallback.

### 6.2 `EffectCalc` — базовый класс эффекта

```cpp
class EffectCalc {
protected:
  LedFB<CRGB>* fb;         // канвас
  const bool _canvasProtect;// эффект использует fb между кадрами (не чистить)
  int32_t speed{1}, scale{1};
  const TProgmemRGBPalette16* curPalette;
  std::vector<const TProgmemRGBPalette16*> palettes; // 23 палитры из palettesload()
public:
  virtual void load() {}            // однократная инициализация
  virtual bool run() = 0;           // true — был отрисован кадр (нужен display.show()), false — пропуск
  bool dryrun();                    // вероятностный пропуск кадра (speed)
  virtual void palettesload();      // заполняет palettes
  virtual void setControl(size_t idx, int32_t value);
};
```

Базовый `setControl(idx, value)` умеет: `0` — `speed`, `1` — `scale`, далее
эффекты переопределяют его под свои палитры/параметры (`pallete`, `fade`,
`blur`, `color`, ...). В `EffectWorker::applyControls()` при загрузке/смене
пресета для каждого контрола вызывается `worker->setControl(idx, getScaledVal())`.

Классы эффектов определены преимущественно в `src/effects.h` / `src/effects.cpp`
(плюс математика в `effectmath.*`, палитры в `color_palette.*`).

### 6.3 `EffectsListItem_t` и `EffectWorker`

```cpp
struct eff_flags_t { bool hidden:1; bool disabledInDemo:1; };
struct EffectsListItem_t {
  effect_t eid;
  eff_flags_t flags;
  luma::curve curve;
  const char* getLbl() const; // = fw_effects_nameindex[eid]
};
```

`EffectWorker` (в `Lamp::effwrkr`) хранит:

- `effects` — `std::vector<EffectsListItem_t>` (список из `effects_idx.json`/fw);
- `_effItem` — текущий элемент списка;
- `_effCfg` — `EffConfiguration` текущего эффекта (контролы + пресеты);
- `worker` — `std::unique_ptr<EffectCalc>` — расчётчик текущего эффекта;
- `_runnerTask_h` — задача `EFF_WRKR`;
- мьютекс `_mtx`.

**Поток кадра** (`_runnerHndlr`):

```
каждые 20 мс (MAX_FPS=50), xTaskDelayUntil
  if (!worker || !_status) -> очистить, удалить задачу
  if (!lock.try_lock()) continue
  if (worker->run()) {
      lock.unlock();
      display.show();       // канвас -> оверлеи -> движок
  } else lock.unlock();
```

**`_spawn(eid, rnd_ctrls)`**: создаёт новый `EffectCalc` по `effect_t`
(огромный `switch` в `effectworker.cpp`; неизвестные → `EffectNone`), сбрасывает
старый, вызывает `load()`, при необходимости `loadEffconfig(eid)`,
`applyControls()` / `applyRandomControls()`; по завершении шлёт
`LAMP_CHANGE_EVENTS:effSwitchTo` с `uint32_t eid`.

Методы API: `loadIndex()`, `start()`, `stop()`, `reset()`, `switchEffect()`,
`switchEffectPreset(idx)`, `applyControls()`, `applyRandomControls()`,
`setControlValue(idx, v)`, `setLumaCurve()`, `getNext()`, `getPrev()`,
`getEffIndexByOffset(step)`, `getNextEffIndexForDemo(rnd)`, `embui_publish()`.

### 6.4 `/effects_idx.json` — индекс и флаги эффектов

Файл в LittleFS, путь `F_effects_idx = "/effects_idx.json"`.

```json
[
  { "idx": 0,  "label": "empty",         "hidden": false, "demoDisabled": false, "luma": 2 },
  { "idx": 5,  "label": "bouncingballs", "hidden": false, "demoDisabled": false, "luma": 2 },
  { "idx": 15, "label": "fireveil",      "hidden": false, "demoDisabled": false, "luma": 2 }
]
```

- `idx` — числовой `effect_t` (он же `eid`);
- `label` — человекочитаемое имя (из `fw_effects_nameindex`);
- `hidden` — скрыть из списка выбора WebUI (нельзя выбрать);
- `demoDisabled` — не участвует в демо-режиме;
- `luma` — номер кривой luma для эффекта (`luma::curve`).

`loadIndex()`:

1. Строит список из `fw_effects_index` (15 элементов).
2. Если `/effects_idx.json` нет — создаёт его (`makeIndexFileFromList()`).
3. Если есть — для каждого элемента обновляет `hidden`, `demoDisabled`, `luma`
   у совпадающих по `eid` записей; если размер массива не совпадает с длиной
   списка — перезаписывает файл.
4. `makeIndexFileFromList()` сохраняет текущий список.

> Файл **не** является способом добавить новый эффект в список: код ищет
> только совпадения с уже загруженным списком. Для добавления — правьте
> `fw_effects_index` и прошивку.

### 6.5 `/eff/controls.json` — манифест контролов

Общий манифест для всех эффектов, лежит в `/eff/controls.json`:

```json
{
  "fireveil": {
    "ctrls": [
      {"label": "speed",   "smin": 1,  "smax": 400},
      {"label": "effect",  "min": 0,   "max": 5},
      {"label": "shift",   "value": 0, "min": -10, "max": 10, "smin": -200, "smax": 200},
      {"label": "color",   "min": 0,   "max": 32,  "smin": 0,  "smax": 255},
      {"label": "smooth",  "smin": 1,  "smax": 20},
      {"label": "blur",    "value": 0, "min": 0,  "smax": 50},
      {"label": "amp",     "smin": -15, "smax": 15},
      {"label": "nsmooth", "smin": 100, "smax": 255}
    ]
  }
}
```

Поля одного контрола:

| Поле | По умолчанию | Смысл |
|---|---|---|
| `label` | `ctrl<idx>` | имя контрола (ключ в `/eff/<effect>.json`) |
| `value` | середина `[min,max]` (если вне диапазона) | начальное/дефолтное **сырое** значение |
| `min`, `max` | 1, 10 | диапазон сырого значения (хранится в JSON и в UI) |
| `smin`, `smax` | = min, max (если равны) | диапазон, в который масштабируется сырое значение для эффекта |

`EffectControl::setVal(v)` клампит `v` в `[min,max]`; `getScaledVal()` =
`map(v, min, max, smin, smax)`. То есть WebUI и JSON оперируют «сырыми»
единицами (`0..10` и т.п.), а `EffectCalc::setControl` получает уже
масштабированное значение.

В `data/eff/controls.json` есть схемы для 16 имён: `empty`, `bouncingballs`,
`fire2012`, `fireveil`, `liquidlamp`, `magma`, `metaballs`, `nexus`,
`picassoBalls`, `picassoShapes`, `radialfire`, `smokeballs`, `whirls`,
`noise3d`, `flock`, `attractor` (последний в `fw_effects_index` по умолчанию не
входит).

### 6.6 `/eff/<effect>.json` — пресеты и значения

Путь: `/eff/` + `fw_effects_nameindex[eid]` + `.json`. Пример
(`data/eff/fireveil.json`):

```json
{
  "last_profile": 0,
  "profiles": [
    {
      "label": "profile0",
      "ctrls": {
        "speed": 3, "effect": 2, "shift": 0, "color": 3,
        "smooth": 1, "blur": 0, "amp": 7, "nsmooth": 2
      }
    },
    {
      "label": "Радужный огонь",
      "ctrls": { "speed": 5, "effect": 3, "nspeed": 5, "color": 3,
                 "smooth": 2, "blur": 1, "amp": 8, "nsmooth": 9 }
    }
  ]
}
```

- `last_profile` — индекс активного пресета;
- `profiles[]` — до `MAX_NUM_OF_CTRL_PROFILES = 10` пресетов;
- `profiles[i].label` — имя пресета;
- `profiles[i].ctrls` — объект «имя контрола → сырое значение».

Особенности кода:

- При загрузке `_switchPreset()` обходит `ctrls` **в порядке ключей** и
  присваивает значения по номеру контрола (`_controls.at(i)`), а не по имени.
  При сохранении ключи пишутся в том же порядке, что и контролы манифеста.
  Поэтому порядок полей в объекте `ctrls` лучше держать соответствующим
  манифесту (ArduinoJson сохраняет порядок вставки).
- Если файла пресета нет — контролы остаются со значениями по умолчанию из
  манифеста; файл создаётся при изменении контролов/пресета.
- Изменение контрола вызывает `EffConfiguration::autosave()` — отложенное
  сохранение через `CFG_AUTOSAVE_TIMEOUT = 60 000` мс (одиночная задача `tConfigSave`,
  при повторных изменениях перезапускается). Форс-сохранение — при смене
  эффекта/пресета, удалении/переименовании/клонировании пресета, в деструкторе.
- Максимум 10 пресетов; пресет с индексом 0 удалить нельзя; клонирование
  создаёт новый пресет в конце.

EmbUI actions эффектов (`EffectWorker::embui_register()`):

| Action | Назначение |
|---|---|
| `eff_sw_next` / `eff_sw_prev` | переключить эффект на следующий/предыдущий (обрабатывает `interface_actions.cpp:effect_switch`) |
| `eff_sw_idx` (и любое другое `eff_sw_*`, кроме next/prev) | `effect_switch` берёт `data` как номер эффекта; отдельного обработчика `eff_sw_rnd` в `effect_switch` нет — случайное переключение работает через события кнопки/крона (`effSwitchRnd`) |
| `eff_control_<N>` | установить контрол №N текущего эффекта (сырое значение) |
| `eff_ctrls` | повторно опубликовать значения контролов текущего эффекта |
| `eff_preset` | переключить пресет по `data["eff_preset"]`, затем опубликовать контролы |
| `eff_preset_lbl` | переименовать текущий пресет (`data["label"]` / `data["eff_preset_lbl"]`) |
| `eff_preset_new` | клонировать текущий пресет |
| `eff_preset_remove` | удалить текущий пресет (кроме 0) |

Публикация значений (`EffConfiguration::embui_control_vals`): `eff_sw_idx` (eid),
`eff_control_0..N` (сырые значения), `eff_preset` (индекс). `mkEmbUIpage`:

1. `uidata_pick("lampui.effControls.<effectLabel>")` — берёт из `ui.json` блок
   контролов конкретного эффекта;
2. `interf->json_frame_jscall("mk_eff_profile_list")` с `{Effect: label, idx: preset}`
   — JS строит список пресетов;
3. публикует значения.

Изменение контрола из UI → action `eff_control_N` → `EffectWorker::setControlValue` →
`EffConfiguration::setValue` (масштабирует) → `EffectCalc::setControl` →
`autosave()`.

### 6.7 Смена эффекта

Источники: `eff_sw_next/prev/rnd` (WebUI), кнопка/энкодер (`LAMP_SET_EVENTS:effSwitchNext/Prev/Rnd/To/Step`),
CronoS-friendly `evt::lamp_t::effSwitchTo`, `mod_clock` (`eff_idx`), `demoNext()`,
MP3 (`effSwitchTo` → трек эффекта), прямой `myLamp.switcheffect`.

Цепочка: `Lamp::switcheffect` → (опц. fade out) → `EffectWorker::switchEffect(eid)` →
`_spawn(eid)` → `loadEffconfig` (манифест + пресет) → `applyControls` →
`EffectCalc::setControl` → `LAMP_CHANGE_EVENTS:effSwitchTo` → `display.show()` в
воркере.

---

## 7. Модули: `ModuleManager`, `GenericModule`, 7 модулей

### 7.1 Общая архитектура

`src/modules/mod_manager.*`. Глобальный менеджер: `ModuleManager zookeeper;`.

```
ModuleManager
 └─ std::list<std::unique_ptr<GenericModule>> _modules
       ├─ ClockModule        (label "clock",      GenericModuleProfiles)
       ├─ AlarmClock       (label "alrmclock",  GenericModule)
       ├─ ModTextDisplay   (label "txtscroll",  GenericModule, false)
       ├─ OmniCron         (label "omnicron",   GenericModule, false)
       ├─ ModWeatherSource (label "weather",    GenericModuleProfiles)
       ├─ ModNarodMonSource(label "narodmon",   GenericModule, false)
       └─ SensorManager    (label "sensors",    GenericModule, false)
```

`wdg_list` в `mod_manager.cpp` — список известных меток:
`alrmclock, clock, narodmon, omnicron, txtscroll, weather, sensors`.

#### `GenericModule`

Абстрактный базовый класс. Конструктор:
`GenericModule(const char* label, bool default_cfg_file = true)`.

- `label` — уникальное имя модуля (оно же ключ NVS и имя файла/секции).
- `_def_config = true` — конфиг модуля хранится **в общем `/modules.json`**
  под ключом `label`;
- `_def_config = false` — конфиг хранится в **собственном файле `/<label>.json`**
  (корневой объект — сам конфиг модуля).

Виртуальные методы, которые реализует наследник:

```cpp
virtual void generate_cfg(JsonVariant cfg) const = 0; // сохранить/отдать конфиг
virtual void load_cfg(JsonVariantConst cfg) = 0;      // применить конфиг
virtual void start() = 0;                             // запустить таймер/подсистему
virtual void stop() = 0;                              // остановить
virtual void mkEmbUIpage(Interface*, JsonVariantConst, const char*); // страница
virtual void switchPreset(int32_t value, bool keepcurrent = false);
virtual uint32_t getCurrentProfileNum() const;
virtual uint32_t profilesAvailable() const;
virtual void setPresetLabel(const char* lbl);
virtual void mkEmbUI_preset(Interface*);
virtual size_t mkProfilesIndex(JsonArray arr);
```

- `load()` — читает файл (`mkFileName()`: `/modules.json` или `/<label>.json`),
  выбирает `doc[label]` (для `_def_config`) или весь `doc`, вызывает
  `load_cfg(cfg)` и `start()`.
- `save()` — читает файл, обновляет соответствующую секцию/весь документ через
  `generate_cfg()`, сериализует обратно.
- `setConfig(cfg)` — `load_cfg(cfg)` + `save()`.
- `getConfig(obj)` — `generate_cfg(obj)`.
- `mkFileName()`:
  - `_def_config == true` → `"/modules.json"`;
  - `false` → `"/" + label + ".json"`.

#### `GenericModuleProfiles`

Наследник с поддержкой профилей: `GenericModuleProfiles(label)` всегда
вызывает `GenericModule(label, false)` — т.е. файл `/<label>.json`.

Формат файла профильного модуля:

```json
{
  "last_profile": 1,
  "profiles": [
    { "label": "profile0", "cfg": { ... } },
    { "label": "Имя",      "cfg": { ... } }
  ]
}
```

- `load()` вызывает `switchPreset(-1)` (загружает `last_profile`);
- `save()` записывает `generate_cfg()` в `profiles[_profilenum].cfg`,
  обновляет `label` и `last_profile`; массив дополняется пустыми объектами до
  `MAX_NUM_OF_PROFILES = 10`;
- `switchPreset(idx, keepcurrent)`: если `idx < 0` или вне диапазона —
  берётся `last_profile`; `keepcurrent=true` — только меняет индекс без
  перезагрузки (используется при клонировании);
- `setPresetLabel(lbl)` — переименование;
- `mkProfilesIndex(arr)` — формирует для UI массив `{label, value}`;
  `mkEmbUI_preset` — публикует select с id `set_modpreset_<label>`.

#### `ModuleManager`

- **NVS namespace `module`**: ключ = `label` модуля, значение uint32 ≠ 0 —
  модуль включён. При загрузке `start()` без аргумента читает флаги для всех
  `wdg_list` и спавнит включённые.
- **`start(label)`**: если `label == nullptr` — загрузить все включённые; иначе
  спавнить указанный модуль. `stop(label)` — удалить инстанс и **стереть ключ
  из NVS**.
- **`_spawn(label)`**: создаёт нужный класс (`if/else` по строке),
  вызывает `w->load()`, кладёт в `_modules`, пишет `handle->set_item(label, 1)`.
- **EmbUI handlers** (`setHandlers()`):
  - `ui_page_modules` — страница списка модулей (`lampui.pages.modules_list`),
    публикует `set_modstate_<label> = true` для запущенных;
  - `set_modstate_<label>` (`A_set_mod_state = "set_modstate_*"`) —
    `_set_module_state`: `start(label)` / `stop(label)`;
  - `ui_page_module_<label>` (`T_ui_page_module_mask = "ui_page_module_*"`) —
    `_make_embui_page`: если инстанса нет — `_spawn`, затем `mkEmbUIpage()`;
  - `set_modcfg_<label>` (`A_set_mod_cfg = "set_modcfg_*"`) — `setConfig`;
  - `set_modpreset_<label>` (`A_set_mod_preset = "set_modpreset_*"`) —
    `switchPreset`, затем публикация конфига;
  - `set_modpresetname` — переименовать пресет (`data: {module, modpreset_lbl}`);
  - `set_modpresetclone` — клонировать текущий конфиг в указанный пресет
    (`data: {module, modpreset_clone}`).
- **События** `LAMP_SET_EVENTS`: `modClk` (0/1 — start/stop clock),
  `modClkPreset` (idx или -1 — случайный пресет), `modTxtScroller`,
  `modTxtScrollerPreset`.
- `getModulePtr(label)` — вернуть `GenericModule*` (используется weather/narodmon/
  sensors для доступа к `txtscroll`).
- `getConfig`/`setConfig` по label (могут спавнить модуль).

> Побочный эффект: открытие страницы `ui_page_module_<label>` (или запрос
> конфига) для не запущенного модуля вызывает `_spawn`, который стартует модуль и
> пишет `label=1` в NVS. Т.е. «заглянуть в настройки» = включить модуль.

---

### 7.2 Модуль `clock` (часы/дата поверх эффекта)

- Класс: `ClockModule : GenericModuleProfiles, Task`.
- Файл: `/clock.json`, `last_profile`, `profiles[].label`, `profiles[].cfg`.
- Задача: `Task` с интервалом 1 с; рисует два оверлея (`clk.cb.id`,
  `date.cb.id`) через `display.attachOverlay()`.
- Реакция на питание: `pwron` → `enable()`, `redraw=true`; `pwroff` → `stop()`
  (disable); при старте посылает `LAMP_GET_EVENTS:pwr` для выяснения статуса.
- Пресеты берутся из `data/clock.json` (10 профилей) или `/clock.json` на FS.

Ключи `cfg` (все в профиле):

| Ключ | Смысл |
|---|---|
| `x1pos`, `y1pos` | позиция поля часов (левый верхний угол) |
| `clkw`, `clkh` | размер поля часов (w×h) |
| `mixer` | алгоритм наложения: 0 = `bgfade` (затенение фона), 1 = `alphablend`, 2 = `color_scale` (цветовая маска) |
| `x1offset`, `y1offset` | смещение базовой линии (baseline_shift_x/y) шрифта часов |
| `font1` | индекс шрифта часов (0..24, массив `fonts` U8g2) |
| `font2` | индекс шрифта секунд |
| `seconds` | показывать секунды |
| `clk12h` | 12-часовой формат |
| `color1` | цвет текста часов, RGB565 (16 бит, напр. 65535 = белый) |
| `color2` | цвет фона (для `mixer` 1/2) |
| `alpha_t` | прозрачность текста (0..255) |
| `alpha_b` | прозрачность/затенение фона (0..255) |
| `eff_idx` | если > -1 — при загрузке конфига переключить эффект на этот номер |
| `date` | показывать дату (второй оверлей) |
| `x2pos`, `y2pos` | позиция даты |
| `datew`, `dateh` | размер поля даты |
| `x2offset`, `y2offset` | смещение базовой линии даты |
| `color3` | цвет текста даты (RGB565) |
| `alpha_b2` | затенение фона даты (0..255) |
| `font3` | индекс шрифта даты |
| `datefmt` | формат `strftime` (по умолчанию `%F`; в data: `%d %a %b`, `%d  %a  %b`, `%d/%m`, `%d - %a - %b`) |

При каждом тике `moduleRunner()` получает локальное время (`localtime`),
перерисовывает маску часов/даты; при смене даты/коррекции времени ставит
`redraw`. Отрисовка текста идёт в монохромный `Arduino_Canvas_Mono`
(`_textmask_clk`, `_textmask_date`), а колбэк оверлея выводит маску на экран с
выбранным `mixer`.

UI-страница: `lampui.pages.module.clock` (собирается в `ui.json`), в разделе
`mod_clock_time` и `mod_clock_date`. Действия: `set_modcfg_clock` (сохранить
текущий пресет через `ModuleManager`), `set_modpreset_clock`,
`set_modpresetname`, `set_modpresetclone`, стандартные.

### 7.3 Модуль `alrmclock` (будильник, кукушка, рассвет/закат)

- Класс: `AlarmClock : GenericModule, Task`.
- Файл: **`/modules.json`**, секция `"alrmclock"` (т.к. `_def_config = true`).
- Задача: 1 раз в секунду; плюс подписан на `LAMP_CHANGE_EVENTS` (ждёт
  `fadeEnd`).
- Файла в `data/` по умолчанию нет — секция создаётся при сохранении настроек.

Схема `alrmclock` (по `load_cfg`/`generate_cfg`):

```json
{
  "cockoo_hr": 0,       // часовая кукушка: 0 = выкл, иначе трек/команда
  "cockoo_hhr": 0,      // получасовая кукушка (30 мин)
  "quarter": 0,         // кукушка на 15/45 минутах
  "on": 0,              // час начала окна кукушки
  "off": 24,            // час окончания окна кукушки
  "event": [
    {
      "active": false,
      "type": 0,             // 0 onetime, 1 daily, 2 workdays, 3 weekends
      "hr": 7, "min": 0,
      "snd": 1,              // номер мелодии (трек DFPlayer)
      "riseOn": false,       // рассвет вкл?
      "startBr": 1,          // начальная яркость
      "endBr": 20,           // конечная яркость
      "offset": 0,           // за сколько минут до будильника начинать рассвет
      "duration": 10,        // длительность рассвета, мин
      "eff_idx": 0,          // эффект на рассвете (V_effect_idx = "eff_idx")
      "duskOn": false,       // закат вкл?
      "duskPrwOff": false,   // выключать лампу после заката
      "duskStartBr": 20,
      "duskEndBr": 1,
      "duskDuration": 10,
      "duskEff": 0           // эффект на закате
    }
  ]
}
```

В коде массив `std::array<AlarmCfg, 4> _alarms` (4 будильника); при загрузке
читаются `event[0..3]`.

Поведение:

- `cockoo_hr` — часовая кукушка (0 = выкл; иначе значение-трек/команда,
  шлётся в `LAMP_CHANGE_EVENTS:cockoo` в 00 минут); `cockoo_hhr` — получасовая
  (30 минут); `quarter` — на 15/45 минутах; `on`/`off` — окно часов, в котором
  работает кукушка (по умолчанию `on=0`, `off=24`).
- при совпадении времени будильника генерируется `LAMP_CHANGE_EVENTS:alarmTrigger`
  с номером трека (MP3 играет мелодию, кнопка может отменить);
- рассвет: за `offset` минут до будильника запускает `effSwitchTo` (если
  `eff_idx`), `pwronengine` и `gradualFade{startBr, endBr, duration*60000}`;
- закат: при срабатывании `duskOn` (в момент будильника) шлёт `alarmTrigger`
  (если `snd` != 0), переключает эффект `duskEff` и запускает
  `gradualFade{duskStartBr, duskEndBr, duskDuration*60000}`; по `fadeEnd`, если
  `duskPrwOff`, выключает лампу (`pwroff`);
- кукушка: `cockoo_hr`, `cockoo_hhr`, `quarter` → события
  `LAMP_CHANGE_EVENTS:cockoo` с параметром (1 — говорящие часы, иначе номер
  трека);
- обрабатывает `alarmStop`/`alarmTrigger`.

EmbUI actions: `set_mod_alrm` — `setAlarmItem(data)` (данные формы будильника,
`idx`), плюс стандартные `set_modcfg_alrmclock` и т.д. Страница строится
`mkEmbUIpage()`: `lampui.pages.module.alrmclock` + `lampui.sections.mod_alarm.hdr`
+ `lampui.sections.mod_alarm.item` ×4 + `json_frame_jscall("alarm_items_load")`
с конфигом. JS-функции `alarm_items_load` и `alarm_item_set` объявлены в
`infrmr.js`.

### 7.4 Модуль `txtscroll` (бегущая строка / статический текст)

- Класс: `ModTextDisplay : GenericModule`.
- Файл: `/txtscroll.json` (`GenericModule(T_txtscroll, false)`).
- Не является Task: рендереры (`TextQScroller`, `TextQStatic`) вешают свои
  колбэки на `display.attachOverlay()`; их `render()` вызывается из
  `display.show()` в задаче эффектов.
- `ModTextDisplay` управляет списком `std::list<std::unique_ptr<TextQRenderer>> _renders`,
  очередями сообщений и WiFi-событием (опционально).

Схема `/txtscroll.json`:

```json
{
  "wifi": true,
  "stream_id": 0,
  "scrollers": [
    {
      "active": true,
      "stream_id": 1,
      "descr": "Бегунок 128х64 низ",
      "profile": 3,
      "type": 0,                 // 0 = бегущая строка, 1 = статический текст
      "messages": [
        {"cnt": 1, "msg": "Добро пожаловать!"},
        {"cnt": 1, "msg": "Присоединяйтесь...", "interval": 0, "duration": 0, "id": 0}
      ]
    }
  ],
  "profiles": [
    {
      "label": "9x16 pxplusibmvga9 (cyr)",
      "cfg": {
        "width": 128, "height": 14,
        "x1pos": 0, "y1pos": 50,
        "font1": 2, "offset": 3,
        "color1": 65535, "alpha_b": 255,
        "rate": 35,
        "halign": 0, "valign": 0   // только для type=1 (static)
      }
    }
  ]
}
```

Поля:

- `wifi` — отправлять в указанный поток (`stream_id`) сообщение о подключении
  к Wi-Fi (`ARDUINO_EVENT_WIFI_STA_GOT_IP`: SSID + IP, id `0xdeadbeef`, чтобы
  не засорять очередь);
- `scrollers[]`:
  - `active` — создавать/показывать поток при загрузке;
  - `stream_id` — уникальный ID (0 запрещён для адресации; потоки ищутся по
    нему; при запросе без ID = первый);
  - `descr` — имя потока в UI;
  - `profile` — индекс в `profiles[]`;
  - `type` — 0 `TextQScroller`, 1 `TextQStatic`;
  - `messages[]` — очередь сообщений: `msg`, `cnt` (сколько раз показать:
    `>0` раз, `0` — выбросить, `-1` — бесконечно), `interval` (мин. интервал
    между повторами, сек), `duration` (сек: для static — время показа по
    умолчанию 5 с, для scroller — минимальное время прокрутки), `id` (уникальный
    ID сообщения для `updateMSG`; 0 — без ID);
- `profiles[]`: `label` + `cfg`:
  - `width`, `height` — размер блока (монохромного канваса-маски);
  - `x1pos`, `y1pos` — позиция блока на экране;
  - `font1` — индекс шрифта (U8g2, см. `src/fonts.h`; UI-список `fonts_txt` —
    подмножество);
  - `offset` — смещение базовой линии (baseline_shift_y);
  - `color1` — цвет текста RGB565;
  - `alpha_b` — прозрачность/затенение фона (0..255);
  - `rate` — скорость прокрутки, пикс/сек (для scroller; по умолчанию 10);
  - `halign`, `valign` — выравнивание статического текста: `0` — центр,
    `<0` — отступ от левого/верхнего края, `>0` — отступ от правого/нижнего
    края (см. `TextQStatic::_draw_text_on_canvas`).

> В `data/txtscroll.json` у некоторых профилей встречается ключ `font_txt` —
> он **не читается** кодом (`load_cfg` использует `font1`); UI-элемент
> `fonts_txt` мапится в `font1` через `merge`.

Рендер текста: `TextQRenderer::load_cfg` создаёт `Arduino_Canvas_Mono(w,h)`,
`start()` вешает колбэк `render_cb`, `render()` рисует маску и выводит через
`drawBitmap_bgfade`. `TextQScroller` сдвигает текст со скоростью `rate` пикс/с
(в upstream на `millis()`, в нашем форке — синхронизировано с frame clock
панели). `TextQStatic` рисует один раз и держит `duration` (по умолчанию 5 с),
затем `requeue_counter()` (уменьшает `cnt`, возвращает в очередь при
необходимости).

EmbUI actions модуля:

| Action | Назначение |
|---|---|
| `set_mod_txtscroll_generic` | обновить `wifi`/`stream_id` в конфиге и применить |
| `set_mod_txtscroll_streamcfg` | добавить/обновить scroller (`stream_id`, `active`, `descr`, `profile`, `type`, `messages`), сохранить в `/txtscroll.json`, пересоздать инстанс при `active` |
| `set_mod_txtscroll_scroll_rm` | удалить scroller по `stream_id` (и из файла) |
| `set_mod_txtscroll_send` | поставить сообщение в очередь: `text`, `cnt`, `interval`, `duration`, `id`, `stream_id`, `update`, `prepend` |
| `set_mod_txtscroll_profile_apply` | применить `cfg` профиля к активному инстансу потока |
| `set_mod_txtscroll_profile_save` | сохранить `profile.cfg`/`profile.label` в `profiles[idx]` (idx из `scroller.profile`), обновить запись потока и применить |

Страница: `lampui.pages.module.txtscroll` + `json_frame_jscall("txtscroller_mk_page_main")`.
JS-функции `txtscroller_*` в `infrmr.js` подгружают сам `/txtscroll.json` по HTTP
(`fetch('/txtscroll.json')`) и динамически строят список потоков/формы
редактирования.

Как в проект попадают сообщения:

- `ModTextDisplay::enqueueMSG` / `updateMSG(msg, stream_id, ...)` — вызывают
  модули `weather`, `narodmon`, `sensors` (через `zookeeper.getModulePtr(T_txtscroll)`);
- событие `cockoo`/`alarmTrigger` — MP3, не текст;
- WiFi — см. выше;
- UI/HTTP action `set_mod_txtscroll_send`;
- стартовая очередь `messages[]` из профиля потока.

### 7.5 Модуль `omnicron` (планировщик CronoS)

- Класс: `OmniCron : GenericModule`.
- Файл: `/omnicron.json` (`GenericModule(T_omnicron, false)`).
- Задача: `CronoS _cronos` (внутри собственный таймер/задачи), плюс
  `OmniCron` подписан на `LAMP_CHANGE_EVENTS`/`LAMP_STATE_EVENTS` для
  отслеживания питания (в выключенном состоянии задачи не выполняются, кроме
  разрешённых? В коде перед выполнением проверяется `_device_pwr`/ожидание
  `pwron`).

Схема `/omnicron.json`:

```json
{
  "event": [
    {
      "active": true,
      "descr": "Случайные часы каждые 30 мин, с 6 до 23",
      "crontab": "0 */30 6-23 * * *",
      "cmd": "251=-1,20=6"
    }
  ]
}
```

- `crontab` — синтаксис CronoS: `sec min hour day-of-month month day-of-week`.
  Поддерживаются `*`, списки через запятую, диапазоны `a-b`, шаги `*/n`,
  имена дней (пример: `0 0 9 * * SUN,SAT`), `W` для будней (из примеров
  `data/omnicron.json`).
- `cmd` — список команд через запятую вида `<id>=<arg>`:
  - `<id>` — числовой `evt::lamp_t` (например, `10` = `pwr`, `20` = `brightness`,
    `30` = `effSwitchTo`, `40` = `mp3vol`, `50` = `cockoo`, `251` = `modClkPreset`,
    `252` = `modTxtScroller`);
  - `<arg>` — целое значение (для `-1` и отрицательных поддерживается разбор
    парсером `_parse_actions`).
  - Каждая пара превращается в отложенное событие `LAMP_SET_EVENTS` с
    `int32_t arg`; выполняется только когда лампа включена (в коде проверка
    `_device_pwr`, ожидание события `pwron`).
- В `_cmdEventHandler`/`_lmpChEventHandler` отслеживается включение/выключение;
  `_cron_callback` запускает события; `_task_set`/`_task_get`/`_task_remove`
  управляют задачами через EmbUI.

EmbUI actions:

- `get_mod_omnicron_task` — получить задачу `idx` и открыть форму
  `lampui.pages.module.omnicron_task`;
- `set_mod_omnicron_task` — сохранить/создать задачу (`active`, `descr`,
  `crontab`, `cmd`, `idx`);
- `set_mod_omnicron_task_rm` — удалить задачу.

Страница: `lampui.pages.module.omnicron`, JS `omnicron_tasks_load` (в `infrmr.js`)
строит список задач, а форма редактирования — `lampui.pages.module.omnicron_task`.

### 7.6 Модуль `weather` (OpenWeatherMap)

- Класс: `ModWeatherSource : GenericModuleProfiles, Task`.
- Файл: `/weather.json` (профили, `last_profile`, `profiles[].cfg`).
- Задача: периодический `Task` (интервал `refresh` часов), при `load_cfg()`
  `enableIfNot(); forceNextIteration();`.

Поля `cfg`:

| Ключ | Смысл |
|---|---|
| `cityid` | ID города OpenWeatherMap (число) |
| `apikey` | API-ключ OpenWeatherMap (строка; если пуст/нет — запросы отключаются) |
| `refresh` | период обновления, **часы** (по умолчанию 1; в коде `* 3600000` мс) |
| `destination` | `stream_id` бегущей строки, куда отправлять сообщение |
| `repeat` | `cnt` для сообщения (`-1` — бесконечно; по умолчанию -1) |
| `interval` | `interval` сообщения, сек |
| `sunrise` | добавлять восход/закат в текст |

Запрос:

```
http://api.openweathermap.org/data/2.5/weather?units=metric&lang=ru&id=<cityid>&APPID=<apikey>
```

Формируется строка вида `<city>: <описание> +<temp>°C, Влажность: N%, Ветер: <направление> <скорость> м/с[, Восход: HH:MM, Закат: HH:MM]`,
затем `ModTextDisplay::updateMSG` в поток `destination` (по eid/`stream_id`).

Зависит от запущенного `txtscroll` (`zookeeper.getModulePtr(T_txtscroll)`); при
его отсутствии — предупреждение и выход. Если нет Wi-Fi/API-ключа — не шлёт.
При ошибке предусмотрен повтор (`_weathercfg.retry`).

### 7.7 Модуль `narodmon` (API narodmon.ru)

- Класс: `ModNarodMonSource : GenericModule, Task`.
- Файл: `/narodmon.json` (`_def_config = false`).
- Задача: `Task` с интервалом `refresh` минут (по умолчанию 10).

Поля `cfg`:

| Ключ | Смысл |
|---|---|
| `apikey` | API-ключ NarodMon |
| `sensor_id` | ID сенсора/устройства (`id`) |
| `lang` | язык ответа (`ru`/`en`; по умолчанию `en`) |
| `refresh` | период, **минуты** (по умолчанию 10; `* 60000` мс) |
| `destination` | `stream_id` текстового потока |
| `repeat` | `cnt` сообщения (по умолчанию -1) |
| `interval` | `interval`, сек |

Отправляет POST на `http://narodmon.ru/api` JSON:

```json
{"cmd":"sensorsOnDevice","api_key":"<apikey>","id":"<sensor_id>","lang":"<lang>","uuid":"<random>"}
```

Ответ парсит: имя устройства + список `sensors` (имя, значение, единица) →
склеивает строку → `updateMSG(msg, destination, true)` (prepend=true, т.е. в
начало очереди). Аналогично weather нужен запущенный `txtscroll`.

### 7.8 Модуль `sensors` (локальные датчики I2C)

- Класс: `SensorManager : GenericModule, Task`.
- Файл: `/sensors.json` (`_def_config = false`).
- Задача: раз в секунду `_poll_sensors()`; каждый сенсор внутри проверяет свой
  `publish_rate`/`poll_rate` и при необходимости делает `poll()`.

Схема `/sensors.json`:

```json
{
  "i2c": { "sda": -1, "scl": -1 },
  "sensors": [
    {
      "type": "Bosch_BMx",
      "id": 119,
      "enabled": false,
      "descr": "Комната",
      "publish_rate": 20,
      "destination": 0
    },
    {
      "type": "SGP30",
      "id": 88,
      "enabled": false,
      "descr": "воздух"
    },
    {
      "type": "Si70xx",
      "id": 64,
      "model": 0,
      "enabled": false,
      "descr": "Комната",
      "publish_rate": 30,
      "destination": 0
    },
    {
      "type": "RTC",
      "model": 1,
      "id": 81,
      "enabled": false,
      "descr": "RTC Clock"
    }
  ]
}
```

Поддерживаемые `type` (строки):

| `type` | Класс | Датчик / что делает |
|---|---|---|
| `Bosch_BMx` | `Sensor_Bosch` | BME280/BMP280; читает t, давление (mmHg), влажность (для BME); шлёт в поток `destination` `"<descr> Температура: ...°С, Атмосферное давление: ...mmHg[, Влажность: ...%]"` раз в `publish_rate` сек (по умолчанию 10) |
| `SGP30` | `Sensor_SGP` | газовый датчик eCO2/TVOC; опрашивается раз в секунду, публикует `"<descr> eCO2: Nppm, TVOC: Nppb"` не чаще `publish_rate` сек (по умолчанию 10) |
| `Si70xx` | `Sensor_SiSHT` | Si70xx/SHT/HTU2xD; `model`: 0=HTU2xD (default), 1=SHT2x, 2=SI700x, 3=SI701x, 4=SI702x; шлёт t/влажность раз в `publish_rate` сек (default 10) |
| `RTC` | `RTC_Clock` | модуль часов RTC (BM8563 модель 0, DS3231 модель 1, DS1307 модель 2); при инициализации синхронизирует системное время с UTC RTC (если системное отстаёт/расходится) и может обновлять RTC из системного времени (раз в секунду/по условию); в текстовый поток ничего не публикует (`poll()` — sync) |

Общие ключи сенсора: `type`, `id` (используется как ID сообщения/случайный), `enabled`,
`descr` (префикс текста), `publish_rate` (сек), `destination` (stream_id потока
`txtscroll`), `model` (для Si70xx/RTC).

Особенности:

- I2C-шина инициализируется **не здесь**, а в `GPIO_Controller::setup_gpios()`
  по `/gpio.json` (секция `i2c0.sda/scl` через `Wire.setPins` + `Wire.begin()`).
  Поле `"i2c"` в `sensors.json` присутствует в примерных данных, но
  `SensorManager::load_cfg` его **не читает** (устаревшее/зарезервированное).
  В `components.cpp` читается только `i2c0`; `i2c1` не реализован.
- Сенсоры с `enabled: false` пропускаются.
- Если `init()` не удался — объект отбрасывается (не попадает в `_sensors`).
- Сообщения отправляются через `updateMSG` в `txtscroll` (по `destination`),
  т.е. текстовый слой должен быть запущен.

---

## 8. Периферия: TM1637, кнопка/энкодер, DFPlayer, GPIO

### 8.1 TM1637

Уже описан в 5.2 (секция `tm1637` в `/display.json`). Вызовы:
`tm1637_setup()` при старте; `getset_tm1637` (EmbUI action `set_display_tm1637`)
при сохранении формы настроек; при этом вызывается `tm1637_configure(cfg)`.

### 8.2 Кнопка и энкодер: `/benc.json`

Читается в `button_cfg_load()` (вызывается в `setup()` после `display.start()`).

Схема:

```json
{
  "btn_events": [
    {"enabled": true, "btn_event": 2, "lamp_event": 13},
    {"enabled": true, "onpwr": true, "btn_event": 6, "lamp_event": 31, "clicks": 2},
    {"enabled": true, "onpwr": true, "btn_event": 5, "lamp_event": 24, "arg": 1},
    {"enabled": false, "btn_event": 3, "lamp_event": 30, "arg": 1}
  ],
  "btn_cfg": {
    "enabled": false,
    "gpio": -1,
    "logicL": 0,
    "debounce": true,
    "lpresst": 750,
    "mclickt": 750
  },
  "encoder": {
    "Active": false,
    "A": -1,
    "B": -1,
    "pull": true,
    "enctype": 1
  }
}
```

`btn_cfg`:

| Ключ | Смысл |
|---|---|
| `enabled` | включить кнопку |
| `gpio` | GPIO кнопки (-1 — выключено) |
| `logicL` | активный логический уровень (false/0 — LOW, true/1 — HIGH) |
| `debounce` | антидребезг |
| `lpresst` | длительность long press, мс |
| `mclickt` | окно multi-click, мс |

`encoder`:

| Ключ | Смысл |
|---|---|
| `Active` | включить энкодер (кнопка становится кнопкой энкодера: доступны press/release, а `longPress`/`autoRepeat` отключаются; см. `button_configure_gpio`) |
| `A`, `B` | GPIO энкодера |
| `pull` | внутренняя подтяжка к Vcc |
| `enctype` | 1=Single Edge, 2=Half-Quad, 4=Full-Quad |

`btn_events[]` — правила отображения событий кнопки в события лампы:

| Поле | Смысл |
|---|---|
| `enabled` | правило активно |
| `btn_event` | событие `ESPButton::event_t`: `0 press`, `1 release`, `2 click`, `3 longPress`, `4 longRelease`, `5 autoRepeat`, `6 multiClick` (в UI предлагаются 2,3,5,6) |
| `lamp_event` | числовой `evt::lamp_t` (таблица ниже) |
| `arg` | аргумент (для `effSwitchTo`, `brightness_step`) |
| `clicks` | число кликов (только для `btn_event=6`) |
| `onpwr` | выполнять только когда лампа включена (`_lamp_pwr == true`) |

Значения `lamp_event` (из `evt::lamp_t`):

| Число | Событие | Число | Событие |
|---|---|---|---|
| 10 | `pwr` | 30 | `effSwitchTo` |
| 11 | `pwron` | 31 | `effSwitchNext` |
| 12 | `pwroff` | 32 | `effSwitchPrev` |
| 13 | `pwrtoggle` | 33 | `effSwitchRnd` |
| 14 | `pwronengine` | 34 | `effSwitchStep` |
| 20 | `brightness` | 40 | `mp3vol` |
| 21 | `brightness_nofade` | 41 | `mp3volstep` |
| 22 | `brightness_lcurve` | 42 | `mp3mute` |
| 23 | `brightness_scale` | 43 | `mp3unmute` |
| 24 | `brightness_step` | 50 | `cockoo` |
| 25 | `gradualFade` | 51 | `alarmTrigger` |
| 60 | `demo` | 52 | `alarmStop` |
| 61 | `demoTimer` | 100/101/102 | `btnLock`/`btnUnLock`/`btnLockState` |
| 110 | `encoderMode` | 250..253 | `modClk`/`modClkPreset`/`modTxtScroller`/`modTxtScrollerPreset` |

Поведение кнопки (`ButtonEventHandler`):

- при загрузке читает `A_dev_btnlock` из NVS `lamp`;
- подписан на события кнопки (`EBTN_EVENTS`, `EBTN_ENC_EVENTS`) и на базы лампы;
- если `btnLock` и не идёт будильник — события игнорируются (кроме отмены
  будильника);
- при активном будильнике любое событие кнопки → `LAMP_CHANGE_EVENTS:alarmStop`;
- для энкодера: поворот при зажатой кнопке меняет режим (`encoderMode`,
  `ENCODER_SWITCH_MODES`); поворот без нажатия управляет:
  - режим 1 — `effSwitchStep`,
  - режим 2 — `mp3volstep`,
  - по умолчанию — `brightness_step`;
- при совпадении правила из `btn_events` кидает соответствующее событие в
  `LAMP_SET_EVENTS`; для `effSwitchTo`/`brightness_step` передаёт `int arg`.

Дефолтное `data/benc.json`: кнопка выключена, энкодер отсутствует; правила
описывают клик = toggle, 2 клика = следующий эффект, 3 — предыдущий, 4 —
случайный, удержание (autoRepeat) = шаг яркости и т.д.

EmbUI actions:

- `set_button_gpio` (маска `*et_button_gpio`) — `getset_button_gpio`: читает/пишет
  `btn_cfg` в `/benc.json`, переконфигурирует GPIO;
- `button_evt_edit` — форма редактирования правила `btn_events[idx]`
  (`lampui.sections.button_event`);
- `button_evt_save` — сохранить правило (копирует поля формы в `btn_events[idx]`,
  сохраняет `/benc.json`, переконфигурирует `button_configure_events`);
- `set_encoder_gpio` (маска `*et_encoder_gpio`) — чтение/запись
  секции `encoder`, переконфигурация PCNT;
- `dev_btnlock` (`A_dev_btnlock`) — чтение/установка блокировки кнопки
  (`getset_btn_lock`, через события `btnLock/btnUnLock` или `INTERFACE`).

Управление кнопкой/энкодером описано в `doc/control.md` (стандартные сценарии).

### 8.3 DFPlayer MP3: `/dfplayer.json` + NVS

- `dfplayer_cfg_load()` читает `/dfplayer.json`; если файла нет — плеер не
  создаётся.
- Секции:

```json
{
  "device": {
    "enabled": false,
    "type": 0,
    "rx": -1,
    "tx": -1,
    "timeout": 900
  },
  "opt": {
    "eff_tracks": false,
    "eff_tracks_loop": false
  }
}
```

| Ключ | Смысл |
|---|---|
| `device.enabled` | включить DFPlayer |
| `device.type` | модель/тип связи (0 origin/Generic, 1 No-Ack, 2 No-checksum — соответствует `DfMp3Type`) |
| `device.rx`, `device.tx` | GPIO Serial для плеера (по умолчанию -1) |
| `device.timeout` | таймаут ACK, мс (по умолчанию ~350/900) |
| `opt.eff_tracks` | проигрывать звуки эффектов (папка `MP3_EFF_FOLDER=3`, трек = номер эффекта) |
| `opt.eff_tracks_loop` | зацикливать трек эффекта |
| NVS `lamp/mp3vol` | громкость (0..30, дефолт 12) |
| NVS `lamp/mp3mute` | немой режим (mute) |

Поведение (`MP3PlayerController`, `src/mp3player.cpp`):

- создаёт `DFMiniMp3` на `HardwareSerial Serial1`, 9600 бод; в `begin()` ставит
  задачи опроса раз в 100 мс (`_tPeriodic`), подписки на события;
- события: `effSwitchTo` → `playEffect` (если `eff_tracks`), `cockoo` →
  `playTime`, `alarmTrigger` → `playAlarm`, `alarmStop` → stop; `pwroff` — stop;
  `mp3vol`, `mp3volstep`, `mp3mute`, `mp3unmute`; на `mp3state` (GET) публикует
  `mp3vol`, `mp3mute` в EmbUI feeders;
- `cockoo` c аргументом 1 — «говорящие часы»: вычисляет трек
  `100*час + минута` в папке 0 (уточнение: `playFolderTrack16(0, track)`),
  иначе — трек будильника/кукушки;
- `alarmTrigger` playAlarm(track) — играет мелодию (повторяет до 60 с/до отмены);
  папки: `MP3_EFF_FOLDER=3` (звуки эффектов), `MP3_NOTIFICATION_FOLDER=1`
  (будильник/кукушка).

EmbUI actions: `set_dfplayer_device` (маска `*et_dfplayer_device`),
`set_dfplayer_opt` (маска `*et_dfplayer_opt`), `mp3vol`, `mp3mute`.

### 8.4 GPIO: `/gpio.json`

`GPIO_Controller::setup_gpios()` (`src/components.cpp`) читает `/gpio.json`:

```json
{
  "fet":    { "gpio": -1, "logicL": 0 },
  "i2c0":   { "sda": -1, "scl": -1 },
  "i2c1":   { "sda": -1, "scl": -1 }
}
```

- `fet` — MOSFET питания панели/матрицы: `gpio` (если > -1, `pinMode OUTPUT`,
  выставляется выключенное состояние по `logicL`), `logicL` — активный уровень.
  По событиям `LAMP_CHANGE_EVENTS:pwron/pwroff` включает/выключает FET.
- `i2c0` — пины I2C: `Wire.setPins(sda, scl); Wire.begin()`. Если объект `i2c0`
  присутствует, но `sda`/`scl` = -1 — ошибка инициализации.
- `i2c1` — в текущем upstream **не инициализируется** (только UI/заготовка).
- Поля `enable` есть в UI, но `components.cpp` его не проверяет (важно: если
  секция `i2c0` с `-1` существует, будет попытка инициализации/ошибка).
- Сохранение из WebUI (`gpiocfg` action `getset_gpios`, форма `gpiocfg`)
  записывает файл и **перезагружает MCU через 5 секунд**.
- Файла в `data/` upstream нет — создаётся при сохранении формы GPIO/I2C.

---

## 9. WebUI: EmbUI, `ui.json`, шаблоны, actions, HTTP

### 9.1 Как EmbUI собирает интерфейс

EmbUI — event-driven WebUI-фреймворк поверх `AsyncWebServer`/WebSocket.

- Web-клиент подключается по WebSocket и получает «фиды» (feeders).
- Сервер отправляет JSON-кадры трёх видов:
  - `interface` — описание интерфейса (`json_frame_interface`);
    внутри секции `uidata` (`json_section_uidata`) выбирается объект из
    ui-data хранилища через `uidata_pick("lampui.<...>")`, или строятся
    динамические секции/элементы;
  - `value` — значения для уже отрисованных элементов (`json_frame_value` +
    `interf->value(id, val)`), обновляют DOM без перерисовки;
  - `jscall` — вызов JS-функции (`json_frame_jscall(name)` + параметры;
    на клиенте ищется в `customFuncs`).
- ui-data (`ui.json`) — иерархическое описание, откуда EmbUI берёт
  `lampui.<...>` объекты. Файл подключается не из FS, а **встроен в прошивку**:
  `resources/html/js/ui.json` → `embed/ui.json.gz` → отдаётся по
  `/js/ui.json` (`static_http.cpp`). `ui_embui.json.gz` и др. — собственные
  ресурсы EmbUI.
- `embui.action.add(action, handler)` — обработчик действия (обычно `on_submit`
  формы или `on_change` элемента; `action` = id элемента/формы). `handler`
  получает `(Interface*, JsonVariantConst data, const char* action)`.
- `embui.action.set_mainpage_cb(cb)` — колбэк главной страницы,
  `set_settings_cb(cb)` — колбэк блока настроек.
- `uidata`-ключи: `lampui.settings.*`, `lampui.pages.*`, `lampui.sections.*`,
  `lampui.elements.*`, `lampui.effControls.*`, `lampui.effCommon.*` — это
  top-level ключи `ui.json` (`type=interface`, `version=25`,
  `descr="FireLamp UI objects"`).

### 9.2 Структура `resources/html/js/ui.json`

Верхний уровень (проверено по файлу):

```
type, version, descr
settings:     hub75, ws2812, tm1637, button, dfplayer, otheropts
pages:        modules_list, module, gpiosetup, effTitle
sections:     button_event, mod_alarm, mod_omnicron, mod_txtscroll,
              btn_exit_modlist, main_switches
elements:     fonts_all, fonts_txt
effControls:  <effect_label> -> { section:"eff_ctrls", replace:true, block:[...] }
effCommon:    speed, scale, palette, palette12, fade
dynamic:      {}
```

#### `settings` — блоки страницы настроек

| Ключ | `section` | Страница/назначение |
|---|---|---|
| `hub75` | `display_hub75` | Параметры HUB75 панели: `dtype`=1 (hidden), `width`, `height`, R1/G1/B1/R2/G2/B2, A..E, CLK/OE/LAT, `driver` (options: 0 Универсальный, 1 FM6124, 2 FM6126A, 3 ICN2038S, 4 MBI5124, 5 DP3246_SM5368), `clkphase`, `clkrate` (8/16/20 МГц), `colordpth`, `minrr`, `latblank`, submit `display_hub75` |
| `ws2812` | `display_ws2812` | `dtype`=0, `col_order` (0..5), `mx_gpio`, `CLmt`, `width`, `height`, `snake`, `vflip`, `vertical`, `hflip`, `wcnt`, `hcnt`, `tsnake`, `tvflip`, `tvertical`, `thflip`, submit `display_ws2812` |
| `tm1637` | `set_display_tm1637` | `enabled`, `CLK`, `data`, `brtOn`, `brtOff`, `clk12h`, `lzero`, submit `set_display_tm1637` |
| `button` | `set_button` | вложенные `set_button_gpio` (`enabled`, `encoder`, `gpio`, `logicL`, `debounce`, `lpresst`, `mclickt`), `set_encoder_gpio` (`Active`, `A`, `B`, `pull`, `enctype`), список событий `button_events_list` |
| `dfplayer` | `set_dfplayer` | `set_dfplayer_device` (`enabled`, `driver`, `rx`, `timeout`, `tx`), `set_dfplayer_opt` (`eff_tracks`, `eff_tracks_loop`) |
| `otheropts` | `set_other` | `swFade` (плавное переключение), `swWipeScreen` (очистка экрана при смене эффекта), `demoRndOrder`, `DemoTime`, `restoreState`, `dev_brtscale`, submit `set_other` |

`pages`:

- **`modules_list`** — страница модулей (`lampui.pages.modules_list`): чекбоксы
  `set_modstate_<label>` и кнопки `ui_page_module_<label>` для всех 7 модулей.
- **`module`** — по подстраницам на модуль:
  - `clock` — `lampui.pages.module.clock` (все поля часов и даты, submit
    `set_modcfg_clock`, селектор пресета `set_modpreset_clock`, кнопки
    переименования/клонирования);
  - `alrmclock` — шаблон страницы будильника;
  - `txtscroll` — шаблон страницы потока/профилей (динамически заполняется JS);
  - `omnicron`, `omnicron_task` — список задач и форма задачи;
  - `weather`, `narodmon`, `sensors` — формы настройки одноимённых модулей.
- **`gpiosetup`** — страница `lampui.pages.gpiosetup` (`section: gpio`,
  label `GPIO / I2C`): форма `gpiocfg` с `fet` (`gpio`, `logicL`),
  `i2c0`, `i2c1` (`enable`, `sda`, `scl`), submit → `getset_gpios`.
- **`effTitle`** (`section: ui_page_effects`) — главная страница эффектов:
  - `switches`: `dev_pwrswitch` (checkbox), `ui_block_switches` (кнопка «Выключатели...»);
  - `demo_sw`: `demoOn`, `demoRndOrder`, `demoRndCtrls`;
  - `dev_brightness` (range);
  - `uidata` с `action: pick` (слот для списка эффектов, заполняется JS);
  - `eff_sw_prev` / `eff_sw_next` (generic-кнопки с action `eff_sw_prev` / `eff_sw_next`? —
    в шаблоне id используется как action);
  - `eff_ctrls` — контейнер, заменяемый (`replace: true`) на блок контролов
    выбранного эффекта из `effControls` или `effCommon`;
  - `eff_preset_blk`: `eff_preset` (hidden), `eff_preset_lbl` (переименование),
    `eff_preset_new`, `eff_preset_remove`.

`sections`:

- `button_event` — форма правила кнопки (`idx`, `enabled`, `onpwr`,
  `btn_event`, `clicks`, `lamp_event`, `arg`, `button_evt_save`, `ui_page`).
- `mod_alarm` — `hdr`, `item` (форма одного будильника с рассветом/закатом),
  `msg_inactive`.
- `mod_omnicron` — `task_brief` (строка списка задач) и `bottom`.
- `mod_txtscroll` — `bottom`, `scroll_item` (строка потока), `edit_stream_form`
  (форма потока), `profile_editor`, `profile_editor_scroller`,
  `profile_editor_statictxt` (доп. поля для scroller: `rate`; для static:
  `halign`, `valign`).
- `btn_exit_modlist`, `main_switches` (расширенные переключатели: `dev_btnlock`,
  `mp3mute`, `dev_lcurve`, `mp3vol`, `ui_page_effects`).

`elements`:

- `fonts_all` — выпадающий список 25 шрифтов U8g2 (`id: "font_all"`), метки и
  значения 0..24; используется в `clock`/`txtscroll` через `action: pick`,
  `merge` подменяет `id` на нужный (`font1`, `font3`, `font_txt` и т.д.).
- `fonts_txt` — сокращённый список шрифтов для текстовых потоков (id `font_txt`).

`effCommon` — переиспользуемые контролы (id `eff_control_N`):
`speed` (range 1..10), `scale` (range 1..10), `palette` (select 23 палитры),
`palette12` (select 12 палитр), `fade` (range 1..10).

`effControls` — блоки контролов конкретных эффектов. В каждом:
`section: "eff_ctrls"`, `replace: true`, `block` из элементов
`html: "input"/"select"`, `id: "eff_control_<N>"`, `type` (range/checkbox/select),
`label`, `min`/`max`, `value`, `onChange: true`; часто вложен `uidata` с
`action: "pick", "key": "lampui.effCommon.<...>"` для вставки общих контролов.
Список id/типов в `effControls` должен соответствовать порядку контролов в
`/eff/controls.json` (`eff_control_0`, `eff_control_1`, ...).

`dynamic` — runtime-данные, которые JS кладёт сам (например
`lampui.dynamic.mod_txtscroll`).

### 9.3 HTML/JS/CSS и встраивание

`resources/html/`:

- `index.html` — каркас страницы и **Mustache-шаблоны** (`<script type="text/html" id="tmpl_...">`):
  `tmpl_menu`, `tmpl_section_main`, `tmpl_section`, `tmpl_content`, ...;
  шаблоны рендерят структуру ui-objects: секции, блоки, input/select/checkbox/button,
  `onevent` (click → `on_change`/`on_submit`/`on_js`), `hidden`, `line`, `replace`,
  `main` и т.д. Меню/тема/язык/время/память/RSSI — в `tmpl_menu`.
- `js/embui.js.gz` — клиент EmbUI: WebSocket, рендер шаблонов, `on_change`,
  `on_submit`, `send_post`, `setDynCSS`, `render`, `value`, `customFuncs`,
  обработка `interface`/`value`/`jscall` кадров.
- `js/ui.json`, `js/ui.i18n.json` — описание UI и локализация (ru/en, словарь
  `effNames` для 50 имён эффектов; ключи именуются по label эффекта).
- `js/infrmr.js` — кастомные функции FireLamp, регистрируемые в `customFuncs`:
  - `alarm_items_load`, `alarm_item_set` — список/форма будильников;
  - `omnicron_tasks_load` — список cron-задач;
  - `make_effect_list` — загружает `/effects_idx.json`, строит select эффектов
    (исключая `hidden`), локализует имена через `ui.i18n.json`;
  - `mk_eff_profile_list` — селектор пресетов (читает `resp.profiles` из
    `/eff/<effect>.json` либо получает данные из `jscall`);
  - `txtscroller_mk_page_main`, `txtscroller_mk_page_edit_stream`,
    `txtscroller_edit_profile`, `txtscroller_load_profile_form`,
    `txtscroller_save_profile_form` — вся динамика `txtscroll` (тянут
    `/txtscroll.json` по HTTP и шлют `set_mod_txtscroll_*` через `ws.send_post`).
- `js/drawing.js`, `js/pubcallback.js` — рисование/скрытие пункта температуры
  (в текущем upstream UI рисования отключён, `A_ui_page_drawing` закомментирован).
- `css/` — `style.css` (тема C), `style_dark.css`, `style_light.css` (в
  upstream это полноценные темы; в форке — надстройки с `@import`), `pure.css.gz`,
  `lamp.css`, иконки/картинки.

Встроенные ресурсы (`static_http.cpp`):

| URL | Источник |
|---|---|
| `/` | rewrite на `/index.html` → `embed/index.html.gz` |
| `/js/lodash.js`, `/js/embui.js`, `/js/ui_embui.json`, `/js/ui_embui.i18n.json`, `/js/ui_embui.lang.json`, `/js/tz.json` | gz-файлы EmbUI из `resources/html/js/` |
| `/js/infrmr.js` | `embed/infrmr.js.gz` |
| `/js/ui.json`, `/js/ui.i18n.json` | `embed/ui.json.gz`, `embed/ui.i18n.json.gz` |
| `/css/pure.css`, `/css/style.css`, `/css/style_dark.css`, `/css/style_light.css` | gz-ресурсы |
| `/css/menu.jpg` (в коде `menu.css`), `/css/menu_dark.css`, `/css/menu_light.css`, `/css/wp_dark.css`, `/css/wp_light.css`, `/css/android_chrome_192x192.webp`, `...512...` | картинки из embed |
| `/manifest.webmanifest`, `/favicon.ico` | FS/статика |
| локейшн `login/index.htm.gz`, `login/favicon.ico.gz` | `data/login/` (страница входа, если настроен пароль) |

`mk_response()` умеет отдавать `304 Not Modified` по `If-None-Match`/`ETag`
(`__BUILD_TSTAMP`). При обновлении `ui.json`/`ui.i18n.json` и т.п. браузер
получит новые файлы после перепрошивки (etag меняется).

### 9.4 EmbUI actions: полная карта

| Action (строка) | Где обрабатывается | Что делает |
|---|---|---|
| `ui_page` | `interface.cpp:ui_page_selector` | выбор страницы по числовому `page` (setup_bttn, setup_other, setup_display, setup_devices, setup_tm1637, setup_dfplayer; >100 — uidata-страницы модулей) |
| `ui_page_effects` | `ui_page_effects` | главная страница эффектов (шлёт `make_effect_list` JS + контролы) |
| `ui_page_modules` | `ui_page_modules` | открыть `lampui.pages.modules_list` |
| `ui_block_switches` | `ui_block_mainpage_switches` | блок `main_switches` («Выключатели...») |
| `ui_page_setupdevs` | `ui_page_setup_devices` | страница «Внешние устройства» |
| `dev_pwrswitch` | `set_pwrswitch` | вкл/выкл лампу (`myLamp.power(data)`) |
| `dev_brightness` | `getset_brightness` | установить/получить яркость (`data` число; `nofade` — без фейда) |
| `dev_lcurve` | `set_lcurve` | установить кривую luma (0..5) |
| `dev_btnlock` | `getset_btn_lock` | блокировка кнопки (GET/установка) |
| `eff_sw_next`, `eff_sw_prev` | `effect_switch` | переключить на следующий/предыдущий |
| `eff_sw_idx` (любой `eff_sw_*` кроме next/prev) | `effect_switch` | `data` трактуется как номер эффекта; `eff_sw_rnd` отдельно не обрабатывается — для случайного используйте событие `effSwitchRnd`/кнопку/крон |
| `eff_control_*` | `set_effect_control` | установить контрол эффекта (`*` = номер) |
| `eff_ctrls`, `eff_preset`, `eff_preset_lbl`, `eff_preset_new`, `eff_preset_remove` | `EffectWorker`/`EffConfiguration` | контролы/пресеты (см. 6.6) |
| `display_ws2812` | `set_ledstrip` | сохранить секцию `ws2812`, при необходимости рестарт |
| `display_hub75` | `set_hub75` | сохранить секцию `hub75`, рестарт через 5 с |
| `set_display_tm1637` (маска `*et_display_tm1637`) | `getset_tm1637` | сохранить/применить `tm1637` |
| `set_button_gpio` (маска `*et_button_gpio`) | `getset_button_gpio` | сохранить `btn_cfg` |
| `button_evt_edit` | `page_button_evtedit` | форма правила события кнопки |
| `button_evt_save` | `page_button_evt_save` | сохранить правило |
| `set_encoder_gpio` (маска `*et_encoder_gpio`) | `getset_encoder_gpio` | сохранить `encoder` |
| `set_dfplayer_device` (маска `*et_dfplayer_device`) | `getset_dfplayer_device` | сохранить `device` |
| `set_dfplayer_opt` (маска `*et_dfplayer_opt`) | `getset_dfplayer_opt` | сохранить `opt` |
| `mp3vol`, `mp3mute` | `set_mp3volume`, `set_mp3mute` | громкость/немой режим |
| `gpiocfg` | `getset_gpios` | сохранить `/gpio.json`, рестарт через 5 с |
| `set_other` (маска `*et_other`) | `getset_settings_other` | общие настройки (флаги, демо, шкала яркости) |
| `dtype` | `page_display_setup` | выбор типа дисплея в настройках |
| `demoOn`, `demoRndCtrls`, `demoRndOrder` | `Lamp` | демо-режим и его опции |
| `set_modstate_<label>` | `ModuleManager` | вкл/выкл модуль |
| `ui_page_module_<label>` | `ModuleManager` | страница модуля (спавнит при отсутствии) |
| `set_modcfg_<label>` | `ModuleManager` | сохранить конфиг модуля |
| `set_modpreset_<label>` | `ModuleManager` | переключить пресет модуля |
| `set_modpresetname`, `set_modpresetclone` | `ModuleManager` | переименовать/клонировать пресет модуля |
| `set_mod_txtscroll_*` | `ModTextDisplay` | управление текстовыми потоками |
| `set_mod_omnicron_task*`, `get_mod_omnicron_task` | `OmniCron` | cron-задачи |
| `set_mod_alrm` | `AlarmClock` | форма будильника |

Примечание: имена с `*` в коде — это wildcard-маски в `embui.action`
(`add(A_xxx_mask, ...)`), обработчик получает фактическое `action` и отрезает
префикс (`remove_prefix`).

### 9.5 HTTP-эндпоинты

- Встроенные маршруты `static_http.cpp` (см. таблицу выше).
- Всё остальное (WebSocket `/ws`, API, OTA `/update`, конфиг Wi-Fi, файловый
  менеджер, логин) — из EmbUI.
- Сервисные команды из `doc/control.md` (исторические/EmbUI `/cmd`):
  `/heap`, `/echo`, `/config`, `/config.json`, `/events_config.json`,
  `/update` (форма HTTP-обновления), `/edit`, `/cmd?on|off|demo|g_bright|msg=...|
  bright=...|speed=...|scale=...|effect=N|move_next|move_prev|move_rnd|warning|alarm=true|dynCtrlN=...|reboot|mp3_vol...`
  (цепочки команд допустимы). В актуальном коде часть этих имён заменена
  EmbUI actions; проверяйте по фактическим обработчикам/логам.
- `interface.h` содержит объявления `wled_handle`/`/win` и `ws_action_handle` —
  в текущем upstream это, по большей части, заготовки/остатки (не считайте
  WLED-API гарантированно работающим без проверки).

---

## 10. Файловая система и NVS: сводные таблицы

### 10.1 Файлы LittleFS

| Файл | Кто читает/пишет | Назначение |
|---|---|---|
| `/display.json` | `display.start()`, `tm1637_setup()`, actions `display_ws2812`, `display_hub75`, `set_display_tm1637` | движок дисплея, раскладка, HUB75, tm1637 |
| `/gpio.json` | `GPIO_Controller::setup_gpios()`, `getset_gpios` | FET, I2C0/I2C1 |
| `/benc.json` | `button_cfg_load()`, `getset_button_gpio/encoder`, `page_button_evt_save` | кнопка, энкодер, события |
| `/dfplayer.json` | `dfplayer_cfg_load()`, `getset_dfplayer_*` | DFPlayer device/opt |
| `/sensors.json` | `SensorManager::load_cfg` (только чтение; запись — через EmbUI action `set_modcfg_sensors`/`GenericModule::save`) | список датчиков |
| `/clock.json` | `ClockModule` (`GenericModuleProfiles`) | профили часов (`profiles[].cfg`) |
| `/txtscroll.json` | `ModTextDisplay` | потоки текста и профили оформления |
| `/sensors.json` | `SensorManager` | локальные датчики |
| `/omnicron.json` | `OmniCron` | cron-задачи |
| `/weather.json` | `ModWeatherSource` | профили OpenWeather |
| `/narodmon.json` | `ModNarodMonSource` | ключи/настройки NarodMon |
| `/modules.json` | `AlarmClock` (и любые `GenericModule` с `_def_config=true`) | секции модулей, в т.ч. `alrmclock` |
| `/effects_idx.json` | `EffectWorker::loadIndex/makeIndexFileFromList` | список/флаги/luma эффектов |
| `/eff/controls.json` | `EffConfiguration::_load_manifest` | манифест контролов эффектов |
| `/eff/<effect>.json` | `EffConfiguration::_load_cfg/_savecfg` | пресеты и значения контролов |
| `/animations/test.332`, `/animations/test.565` | `data/animations/` | примеры анимаций (не используются основным UI) |
| `/login/index.htm.gz`, `/login/favicon.ico.gz`, `/favicon.ico.gz`, `/manifest.webmanifest` | EmbUI/статика | вход/иконки |

Стартовые данные из репозитория (`data/`): `benc.json`, `clock.json`,
`sensors.json`, `omnicron.json`, `txtscroll.json`, `eff/controls.json`,
`eff/fireveil.json`, `animations/*`, `login/*`, `manifest.webmanifest`,
`favicon.ico.gz`. Остальные файлы (`display.json`, `gpio.json`,
`dfplayer.json`, `weather.json`, `narodmon.json`, `modules.json`,
`effects_idx.json`, `/eff/<другие>.json`) создаются приложением/WebUI при
первом сохранении (или добавьте свои в `data/` перед `buildfs`).

> Важно: если в `data/` нет `display.json`, после первой прошивки экран не
> заработает, пока вы не сохраните параметры дисплея в WebUI (или не положите
> файл в FS). В нашем форке `data/display.json` уже есть.

### 10.2 NVS

| Namespace | Ключ | Кто пишет/читает | Смысл |
|---|---|---|---|
| `lamp` | `lampFlags` | `Lamp::save_flags()` | флаги (restoreState, pwrState, fadeEffects, demoMode, demoRnd*, wipeOnEffChange) |
| `lamp` | `bright` | `Lamp::setBrightness` | последняя яркость (в шкале) |
| `lamp` | `dev_brtscale` | `Lamp::setBrightnessScale` | шкала яркости (default 20) |
| `lamp` | `DemoTime` | `Lamp::setDemoTime` | интервал демо, сек |
| `lamp` | `eff_idx` | `Lamp::_switcheffect` | последний эффект (вне демо) |
| `lamp` | `dev_btnlock` | `ButtonEventHandler::lock` | блокировка кнопки |
| `lamp` | `mp3vol` | `MP3PlayerController::begin/setVolume` | громкость DFPlayer |
| `lamp` | `mp3mute` | `MP3PlayerController` | mute |
| `module` | `<label>` (7 имён) | `ModuleManager::_spawn/stop` | факт включённости модуля (1/удалён) |
| (EmbUI) | — | EmbUI | Wi-Fi, MQTT, часовой пояс, логин и прочие настройки фреймворка |

Сброс NVS: `esptool.py erase_region 0x9000 0x5000` (для 16MB/8MB/4MB таблиц
NVS начинается с `0x9000` и имеет размер `0x5000`, кроме кастомных таблиц),
либо полный `erase_flash` (стирает всё, включая FS). После сброса NVS:
- Wi-Fi настраивается через AP-точку доступа (EmbUI) / WebUI;
- модули выключены (`module` пуст);
- эффект — `empty` (если только прошивка сама не подставит fallback; в нашем
  форке v4.2.19+ при пустом NVS подставляется `bouncingballs`).

---

## 11. Как расширять проект

### 11.1 Добавить новый эффект

1. **`src/effects_types.h`**:
   - добавить значение в конец `enum class effect_t` (не в середину!);
   - добавить строку имени в `fw_effects_nameindex` **строго в том же порядке**,
     что и enum (индекс = значение enum; массив из 50 → станет 51);
   - если эффект должен быть доступен по умолчанию — добавить его в
     `fw_effects_index` (иначе можно включать только через изменение списка в
     прошивке).
2. **`src/effects.h/.cpp`**: объявить/реализовать класс `EffectXxx : public EffectCalc`
   (`run()`, при необходимости `load()`, `setControl()`).
3. **`src/effectworker.cpp`**: добавить `case effect_t::xxx: worker = std::make_unique<EffectXxx>(canvas); break;`
   в `_spawn()`.
4. **`/eff/controls.json`** (манифест): добавить секцию `"xxx": {"ctrls":[...]}`
   с контролами в том порядке, в каком их будет принимать `setControl`.
5. **`data/eff/<xxx>.json`** (опционально): создать дефолтные пресеты
   (`last_profile`, `profiles[].label/ctrls`); иначе контролы возьмутся из
   манифеста.
6. **`resources/html/js/ui.json`** → `effControls.xxx` (блок с `eff_control_0..N`
   и `section: "eff_ctrls"`, `replace: true`); при желании добавить перевод
   имени в `ui.i18n.json` → `<lang>.effNames.xxx`.
7. Пересобрать прошивку и заново собрать LittleFS (`pio run -t buildfs`) с
   учётом `board_build.littlefs_version = 2.0` (в форке — скрипт на
   `littlefs-python`), прошить FS/полный образ.

### 11.2 Добавить элемент управления эффекту

1. В `EffectCalc::setControl(idx, value)` обработать новый индекс (или
   переопределить `setControl` и вызвать `dryrun`/свой).
2. Добавить контрол в `/eff/controls.json` в нужную позицию (помните: позиция =
   индекс контрола в массиве; порядок ключей `ctrls` в `/eff/<effect>.json`
   также важен).
3. Обновить `effControls.<effect>` в `ui.json` (id `eff_control_<idx>`,
   тип/диапазоны/label).
4. Для существующих профилей добавить/переупорядочить ключи в `ctrls`
   (иначе старые значения «съедут» по индексам).

### 11.3 Добавить новый модуль

1. Класс-наследник `GenericModule` (конфиг в `/modules.json`) или
   `GenericModuleProfiles` (свой файл `/label.json` c профилями) — по аналогии с
   `ClockModule` / `ModTextDisplay`:
   - конструктор `GenericModule("mylabel", false)` (или `true`);
   - `generate_cfg(JsonVariant)`, `load_cfg(JsonVariantConst)`;
   - `start()/stop()` (если нужен `Task` — наследуйтесь от `Task`, добавьте в
     `ts`, `set(interval, TASK_FOREVER, ...)`, `ts.addTask(*this)`);
   - при необходимости `mkEmbUIpage`, `mkEmbUI_preset`, `mkProfilesIndex`.
2. В `src/char_const.h` добавить `T_mylabel = "mylabel"`.
3. В `mod_manager.cpp`:
   - добавить метку в `wdg_list`;
   - добавить ветку в `_spawn(label)`;
   - при необходимости обработку `LAMP_SET_EVENTS` в `_cmdEventHandler`.
4. В `ui.json`:
   - `pages.module.mylabel` (страница настроек), кнопки/чекбокс в `pages.modules_list`
     (`set_modstate_mylabel`, `ui_page_module_mylabel`);
   - если нужны кастомные формы — добавить JS-функции в `infrmr.js` и
     зарегистрировать в `customFuncs`.
5. Для использования JSON на FS: методы `GenericModule::save/load` уже
   реализуют чтение/запись `/<label>.json` или `/modules.json[label]`, но
   запись через `GenericModule::setConfig()`/`save()`/EmbUI `set_modcfg_mylabel`.
6. Если модуль должен слать текст — берите `zookeeper.getModulePtr(T_txtscroll)`,
   формируйте `TextMessage` и вызывайте `updateMSG/enqueueMSG`.

### 11.4 Добавить поддержку устройства (пример)

- Конфиг: новый файл или секция в `display.json`; чтение в `setup()`/`devices.cpp`;
- EmbUI actions в `embui_actions_register()`/`devices.cpp`;
- UI-описание в `ui.json` (`settings.*` или отдельная страница `pages.*`);
- переконфигурация без/с перезагрузкой (см. `set_ledstrip`, `set_hub75`,
  `getset_tm1637`, `getset_button_gpio`).

---

## 12. Подводные камни и диагностика

1. **LittleFS on-disk версия 2.0 vs 2.1.**
   Симптом: после прошивки FS все настройки пропадают, файлов нет, в логе
   `LittleFS mount failed` / форматирование. Причина: образ собран
   `mklittlefs` 4.0 в формате 2.1, а Arduino LittleFS в этой платформе
   монтирует только 2.0. Решение: `board_build.littlefs_version = 2.0` и
   инструмент, который действительно пишет 2.0 (в форке —
   `littlefs-python` с `disk_version=0x00020000` и проверкой заголовка).
   Проверка заголовка образа: `xxd -l 24 littlefs.bin` — поле по смещению
   `0x14` = `00 00 02 00` (little-endian `0x00020000`).

2. **`display.json` и другие файлы отсутствуют в `data/`.**
   В upstream стартовый FS не содержит `display.json`, `gpio.json`,
   `dfplayer.json`, `weather.json`, `narodmon.json`, `modules.json`,
   `effects_idx.json`. Это нормально: `display.start()` без `/display.json`
   вернёт `false`, экран не запустится, пока вы не сохраните настройки
   дисплея в WebUI. Для «из коробки» добавьте свои файлы в `data/` или
   используйте наш форк (там `display.json`/`gpio.json` уже лежат).

3. **Порядок инициализации.**
   `display.start()` должен быть до `myLamp.lamp_init()`; в upstream
   `embui.begin()` — до `display.start()`. В форке FM6373 требует запуска
   `LCD_CAM` до Wi-Fi/PHY (`display.start()` вызывается до `embui.begin()`).
   Не меняйте этот порядок без понимания.

4. **Кнопка/энкодер: `benc.json` сохраняется, но `button_cfg_load()` вызывается
   только при старте.** После изменения `btn_cfg`/`encoder` в WebUI
   `getset_*` переконфигурирует GPIO «на лету», но для смены `benc.json`
   целиком (вручную) нужен рестарт. `logicL`, `debounce`, `lpresst`,
   `mclickt` применяются в `button_configure_gpio`.

5. **Смена `mx_gpio`, `dtype`, `gpio.json`, `hub75` требует перезагрузки.**
   Код сам планирует `ESP.restart()` через 5 с; не выключайте питание в эти
   5 секунд.

6. **I2C и датчики.**
   `sensors.json` не настраивает I2C; пины берите из `/gpio.json` (`i2c0.sda/scl`).
   Если `i2c0` задан с `-1`, будет ошибка инициализации. Поле `i2c` в
   `sensors.json` не читается. Для `SGP30`/`Si70xx`/`Bosch_BMx`/`RTC` датчик
   должен быть `enabled: true`; без `txtscroll` результаты некуда выводить.

7. **Погода/NarodMon не работают без `txtscroll`.**
   Оба модуля ищут `zookeeper.getModulePtr(T_txtscroll)`; если текстовый слой
   выключен/не запущен — сообщения не публикуются. Нужен `destination` =
   `stream_id` активного потока (например 1) и непустой `apikey`.
   У `weather` `refresh` в часах, у `narodmon` — в минутах.
   В OpenWeather используется `lang=ru` жёстко в URL; для народамона — `lang`.

8. **Модули включаются «сами» при заходе на страницу.** См. 7.1: открытие
   `ui_page_module_<label>` спавнит модуль и пишет `1` в NVS `module`.

9. **`/effects_idx.json` не добавляет эффекты.** Он только обновляет флаги
   `hidden`/`demoDisabled`/`luma` у уже известных прошивке эффектов. Для
   добавления нового эффекта — правка `fw_effects_index` в прошивке. Для
   скрытия/запрета в демо — можно через файл. Если размер массива не совпал с
   `fw_effects_index` — файл будет перезаписан.

10. **Порядок enum и ключей контролов.**
    `effect_t` — только добавлять в конец; `fw_effects_nameindex` — строго
    параллельно enum; в `/eff/<effect>.json` порядок ключей `ctrls` важен для
    `_switchPreset()` (значения раздаются по индексу). Меняя порядок контролов
    в манифесте, обновляйте существующие пресеты и `ui.json`.

11. **Автосохранение эффектов отложено на 60 с.**
    При резком выключении питания изменения контролов могут не успеть
    записаться. `flushcfg()` вызывается при переключении эффекта/пресета,
    переименовании/клонировании/удалении пресета и в деструкторе. Если нужна
    мгновенная запись — меняйте `CFG_AUTOSAVE_TIMEOUT` или триггерьте
    сохранение.

12. **UI-ресурсы встроены в прошивку, а не в LittleFS.**
    После правки `ui.json`, `ui.i18n.json`, `infrmr.js`, `index.html`, CSS
    нужно пересобрать и перепрошить **прошивку** (не только FS): `pre_embedres.py`
    обновит `embed/*.gz`/`embed.h`. Изменения в `data/` требуют только
    `buildfs`/`uploadfs`. При правке `ui.json` не забывайте про кэш браузера
    (ETag/перезагрузка).

13. **Память и PSRAM.**
    Эффекты и буферы (`LedFB`, `Arduino_Canvas_Mono`, JSON) заметно потребляют
    RAM/PSRAM. Задачи с большим стеком (эффекты 1536/2048, event loop 4096+)
    требуют запаса; big JSON (`ui.json`) читается не целиком на FS, но
    `JsonDocument` без фильтра может не влезть. В коде используются `JsonDocument`
    без явного размера (ArduinoJson 7), но фильтры (`deserializeFileWFilter`)
    уменьшают потребление. Не включайте `LAMP_DEBUG_LEVEL=5` на постоянной
    основе.

14. **Логи и `LAMP_DEBUG_LEVEL`.**
    `LOGV/D/I/W/E` — compile-time; при уровне < порога вызовы исчезают. Вывод
    на `Serial`/USB-CDC (`ARDUINO_USB_CDC_ON_BOOT`). На ESP32-S3 с USB
    `monitor_speed = 115200`, `monitor_filters = esp32_exception_decoder`.
    Для отладки см. `[env:esp32debug]` и `CORE_DEBUG_LEVEL`.

15. **`esp32_16M`/`default_16MB.csv` и OTA.**
    В таблицах есть `app0` и `app1` (`ota_0/ota_1`) + `otadata`, так что OTA
    работает. `_full`/`factory` образы включают FS и bootloader; при прошивке
    по `0x0` они перезаписывают FS, но не NVS (если не стирать регион NVS).
    При обновлении «только приложение» шьте по `0x10000` (`app0`) — FS и NVS
    сохраняются.

16. **`ota`-окружение и `post_flashz.py`.**
    Включает `upload_protocol = custom`, `upload_port = http://firelamp/update`;
    для сжатой передачи задайте `upload_flags = mode_z` (zlib). Эндпоинт
    `/update` и `esp32-flashz` должны быть доступны (EmbUI + `-DFZ_WITH_ASYNCSRV`).

17. **Проброс событий в WebUI.**
    `event_publisher` реагирует только на `LAMP_CHANGE_EVENTS`. Если ваш
    компонент меняет состояние, но хочет обновить UI — шлите соответствующее
    событие или вызывайте `Interface`/`embui.feeders` вручную.

18. **`default_8MB`/`default_16MB` для FS (>10 МБ).**
    `mklittlefs` должен получить корректный размер `spiffs` из таблицы
    (скрипт `post_buildfactory.py` читает csv). Для 16MB-сборок FS ≈ 12.6 МБ.

---

## 13. Наш форк DP3264S / FM6373

Рабочий форк: **`kostya4000/FireLamp_JeeUI_DP3264S`**
(папка `/home/kostya/Загрузки/128х64/FireLamp_DP3264S`, ветка `dp3264s-support`,
подробности — `README_DP3264S.md`). Отличия от upstream, которые важно помнить:

### 13.1 Сборки (16 МБ)

Добавлены два env в `ci_envs.ini` (плюс правки `platformio.ini`):

| env | Назначение |
|---|---|
| `s3_16mb` | универсальная сборка для ESP32-S3 16 МБ (все панели, пины из WebUI): `MAX_FPS=50`, `JPEGDEC`/`arduinoFFT`, `NOWPLAYING_COVER=1`, `EQUALIZER_MIC=1`, `extra/post_buildfactory.py` |
| `hdwf2_16mb` | то же для Huidu HD-WF2 16 МБ (`default_16MB.csv`, `U8G2_WITH_UNICODE=1`, профили `profiles/hu-wf2`) |

`extra/post_buildfactory.py` в форке:

- собирает LittleFS через `littlefs-python` с `disk_version=2.0` и проверяет
  заголовок (fallback на `mklittlefs` с последующей проверкой версии 2.0);
- для env `hdwf2*` накладывает `profiles/hu-wf2/*.json` на временную копию
  `data/` (не трогая `data/` в репозитории);
- формирует три вида образов (в `release/`):

| Образ | Размер/адрес | Что содержит | Что происходит с настройками |
|---|---|---|---|
| `*_app.bin` (firmware) | ~1.x МБ, `0x10000` (app0) | только приложение | **сохраняет** NVS и LittleFS (обычное обновление / OTA) |
| `*_full.bin` (slim full) | ~1.7 МБ, `0x0` | bootloader + partition table + boot_app0 + app; LittleFS **не содержит** (в хвосте `0xFF` поверх NVS) | сбрасывает NVS (Wi-Fi, флаги модулей, яркость), **сохраняет** LittleFS; с v4.2.19 при пустом NVS подставляется эффект `bouncingballs` |
| `*_factory.bin` | 16 МБ, `0x0` | всё то же + LittleFS-образ | сбрасывает **всё** (NVS и FS) |

Актуальная версия прошивки на момент заметок — `v4.2.23`.

### 13.2 Драйверы панелей

- В форке добавлены собственные DMA-бэкенды в `src/display_dp3264s_dma.hpp`,
  `display_dp3264s_ring.hpp`, `display_fm6373.hpp`,
  `display_fm6373_bb.hpp`; выбор в `display.cpp` по полю `hub75.driver`
  (в WebUI добавлены пункты, включая **FM6373 128x64, driver 7**).
- FM6373: HUB75-панель 128×64 1/64 scan, вывод `LCD_CAM + GDMA`, 11-битный
  S-PWM; частота кадров ≈ `fmclk / 143353`. В `display.json` добавлено поле
  `hub75.fmclk` (кГц; по умолчанию 3200 кГц ≈ 22 fps; выше — до 8000 кГц ≈ 56 fps,
  но при нестабильности уменьшать). `display.start()` вызывается **до**
  `embui.begin()`, чтобы инициализировать `LCD_CAM` до Wi-Fi/PHY.
- Тройной snapshot-буфер (`SNAPS = 3` в `display_fm6373.hpp`, v4.2.23) —
  устранены пропуски кадров при `snap_writing` (~4–5% пропусков), из-за которых
  дёргалась бегущая строка. В upstream-подходе оверлей рисуется из
  `display.show()` в задаче эффектов; отдельное ядро для `TextQScroller` не
  требуется.
- Для плавности бегущей строки в форке `TextQScroller` синхронизирован с
  frame clock панели (`display_frame_counter()`), использует чёткие 1-битные
  глифы без антиалиасинга и шаг 1 px/кадр.
- В `data/display.json` форка уже прописана конфигурация DP3264S/FM6373 128×64
  с нужными пинами; `profiles/clocks/*` и `profiles/hu-wf2/*` — готовые
  профили для конкретных сборок.

### 13.3 Полезные команды для нашей платы

```bash
# ESP32-S3 native USB JTAG/serial (303a:1001), MAC 84:c7:bb:5b:43:d0
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 460800 write_flash 0x0 factory.s3_16mb.bin   # полный сброс (FS+NVS)
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 460800 write_flash 0x10000 firmware.s3_16mb.bin  # только app (сохранить FS/NVS)
esptool.py --chip esp32s3 -p /dev/ttyACM0 erase_region 0x9000 0x5000                     # сброс только NVS
```

При пустом NVS лампа поднимает AP/WebUI для настройки Wi-Fi; после ввода
настроек сохраните параметры дисплея (пины/драйвер/`fmclk`) и, при
необходимости, профили часов/текста. Релизы форка публикуются в
`kostya4000/FireLamp_JeeUI_DP3264S` (ассеты `*_app.bin`, `*_full.bin`,
`*_factory.bin` × env), скрипт загрузки — по GitHub API.

---

## Приложение: краткий чек-лист по типовым задачам

- **Не работает экран после прошивки FS** → проверьте, есть ли `/display.json`
  и монтируется ли LittleFS (версия 2.0); сохраните настройки дисплея в WebUI.
- **Пропали все настройки после обновления** → прошили полный образ (записали
  FS) или NVS; используйте `_app.bin` по `0x10000` / `firmware.bin`.
- **Модуль не появляется в списке** → проверьте `wdg_list` и `_spawn` в
  `mod_manager.cpp`, имя в `char_const.h`, NVS `module`.
- **Эффект не появился в WebUI** → `fw_effects_index`, `fw_effects_nameindex`,
  `_spawn`, `effControls` в `ui.json`, `controls.json`.
- **Не работает кнопка** → `btn_cfg.enabled=true`, `gpio` ≠ -1, `logicL`,
  `btn_events` (enabled/onpwr/clicks), после правки — перезагрузка.
- **Нет звука** → `/dfplayer.json` `device.enabled`, пины rx/tx, NVS `mp3vol`
  > 0, `mp3mute=false`, `opt.eff_tracks` для звуков эффектов.
- **Нет сообщений погоды/датчиков** → запущен ли `txtscroll`, правильный ли
  `destination` (stream_id), `apikey`, Wi-Fi.
- **Собрать образ FS** → `pio run -e <env> -t buildfs`, проверить заголовок
  LittleFS (`0x00020000`), затем `pio run -e <env> -t uploadfs` или `write_flash`
  по адресу раздела `spiffs`.

---

*Файл составлен по исходникам upstream `vortigont/FireLamp_JeeUI` (4.2.x,
commit `df02d7a1`) и нашего форка `FireLamp_DP3264S` (v4.2.23). При обновлении
upstream перепроверяйте пути, имена действий и ключи JSON по коду.*
