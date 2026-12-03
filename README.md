__[CHANGELOG](/CHANGELOG.md)__ | [![PlatformIO CI](https://github.com/vortigont/FireLamp_JeeUI/actions/workflows/pio_build.yml/badge.svg)](https://github.com/vortigont/FireLamp_JeeUI/actions/workflows/pio_build.yml)

## Огненная лампа FireLamp_EmbUI

> **Форк для панели DP3264S 128×64 (ESP32-S3)**
>
> Этот репозиторий адаптирован под панель P2.5 128×64 на драйвере DP3264S
> (ESP32-S3-N16R8, bit-bang, ~45 fps). Все изменения, настройки, сборка и
> ограничения описаны в **[README_DP3264S.md](README_DP3264S.md)**.

### Что добавлено в этом форке (кроме панели и драйвера)

- **Веб-интерфейс**
  - исправлены темы **C / L / D**: `style_light.css` и `style_dark.css` подключают
    базовый `style.css` через `@import`, поэтому при переключении не пропадает
    вёрстка;
  - у полей ввода/списков убраны жирный курсив и увеличена высота строк —
    длинные подписи в выпадающих списках больше не обрезаются.

- **Дата (часы поверх эффекта и часы-тетрис)**
  - месяц и день недели локализуются по языку веб-панели (**RU/EN**,
    `embui.getLang()`), переключение языка сразу перерисовывает дату;
  - настройка **«Месяц: полный / сокращённый»**;
  - переключатель формата даты **«Цифрами»** (`%d %m %Y`) /
    **«Текстом»** (`%d %h %a`, день цифрой, месяц и день недели буквами) /
    **«Свой формат»**;
  - для кириллицы включены `-DU8G2_WITH_UNICODE=1` и `setUTF8Print(true)`,
    плюс автоматический выбор кириллического шрифта, если выбранный шрифт
    без кириллицы.

- **Модуль «🕹 Часы Тетрис / Tetris Time»**
  - отдельный модуль (не эффект): время
    собирается из падающих фигурок;
  - при смене минут перерисовывается **только изменившаяся цифра**;
  - профиль настроек: позиция X/Y, масштаб (0 = авто), скорость 1–10;
  - настройки даты: включение, формат (цифрами/текстом/свой), шрифт, цвет,
    позиция, ширина/высота поля, затенение фона, «Месяц: полный/сокращённый».

- **Модуль «📡 MQTT-датчики / HA sensors»**
  - выводит показания датчиков Home Assistant поверх эффекта;
  - до 4 датчиков: state-топик, подпись, единицы, число знаков после запятой;
  - выбор значка (🏠 дом, 🏙 улица, 🌡 температура, 🔥 огонь, 💧 влажность,
    ☀ солнце, ☁ облако, 💨 ветер, ⏲ давление, 🔋 батарея, ⏰ время, ❄ снег,
    🍃 лист, ⚡ молния, 💡 свет, 📶 Wi-Fi, 🌧 дождь, 🌫 воздух/CO₂,
    🚪 дверь, 👤 человек);
  - настройки: позиция X/Y, высота строки, шрифт, цвет, затенение фона;
  - расположение: **построчно** или **в одну строку** (галочка
    «Все датчики в одну строку» запоминается);
  - принимает как простые числа (`21.5`), так и JSON
    (`{"value":21.5}` / `{"state":"on"}`);
  - используется **отдельный MQTT-клиент** для state-топиков, чтобы штатный
    парсер EmbUI не обрабатывал «чужие» топики; статус клиента доступен в
    `<prefix>pub/sensors/online` (`1`/`0`);
  - если датчик живёт внутри Home Assistant (ZHA, интеграция и т.п.),
    опубликуйте его состояние в MQTT автоматизацией:
    ```yaml
    alias: Publish temperature to FireLamp
    trigger:
      - platform: state
        entity_id: sensor.living_room_temperature
    action:
      - service: mqtt.publish
        data:
          topic: firelamp/temp_in
          payload: "{{ states('sensor.living_room_temperature') }}"
          retain: true
    mode: restart
    ```
    и укажите `firelamp/temp_in` в настройках датчика.

- **Home Assistant / MQTT**
  - автоматический **MQTT Discovery** при подключении к брокеру: лампа
    появляется как устройство с сущностями `light` (вкл/выкл, яркость,
    выбор эффекта), `switch` (модуль «Часы Тетрис») и `select`
    (эффект по названию);
  - яркость в HA масштабируется под шкалу прошивки (`brightness_scale` =
    текущий `Brightness Scale`, по умолчанию 0–20);
  - публикуется реальное состояние: `pub/pwr`, `pub/bright`, `pub/eff`,
    `pub/effname`, `pub/tetris`, `pub/mod/*`, `pub/demo*`, `pub/fade`,
    `pub/wipe`, `pub/lcurve`;
  - пароль MQTT не передаётся в браузер: поле отображается как `password`,
    пустое поле сохраняет текущий пароль;
  - выключение MQTT из веб-панели сохраняет настройку и **не перезагружает**
    контроллер (обход бага EmbUI с обнулённым reconnect-таском);
  - доступность через retained `pub/online` + Last Will (`online`/`offline`);
  - переключение эффекта по имени: действие `eff_set_name`
    (payload — название эффекта);
  - переключатели всех модулей, демо-режима (случайный порядок/контролы),
    плавного перехода, очистки экрана и выбор кривой яркости (luma curve);
  - настройки модуля «Часы Тетрис»: скорость падения, масштаб, включение
    даты и её цвет (light-сущность с color picker), формат даты
    (цифрами/текстом/свой) и полный/сокращённый месяц.

- Изменения, относящиеся к самой панели и драйверу (бэкенд LedFB, DP3264S,
  производительность, ограничения) описаны в
  **[README_DP3264S.md](README_DP3264S.md)**.

Информер, лампа, гирлянда с поддержкой светодиодных матриц/лент ws2812 и HUB75 RGB панелей.

Канал в Telegram для общения пользователей прошивки - [LampDevs](https://t.me/LampDevs)

Группа [ВКонтакте](https://vk.com/club226065124)

<details>
  <summary>Project Manifest</summary>
Деполитизированный форк проекта "огненной" лампы [FireLamp_EmbUI](https://github.com/DmytroKorniienko/FireLamp_EmbUI).
Проект был пересобран из старых форков и архивов репозитория пользователей и участников разработки на момент примерно 2021 года. В [исходном](https://github.com/DmytroKorniienko/FireLamp_EmbUI) проекте был полностью вырезан русский язык, задним числом переписана история разработки в Git и удалена соотвествующая тема [форума](https://community.alexgyver.ru/threads/wifi-lampa-budilnik-obsuzhdenie-proekta.1411/). Данный форк это не срез исходного репозитория, хотя сохранил часть общей истории до определенного момента.
</details>



### Галерея

[![ESP32 FireLamp RGB HUB75 Informer panel Demo](https://img.youtube.com/vi/ZrAhoebgl2Q/0.jpg)](https://www.youtube.com/watch?v=ZrAhoebgl2Q)


## Содержание
- [Огненная лампа FireLamp\_EmbUI](#огненная-лампа-firelamp_embui)
  - [Галерея](#галерея)
- [Содержание](#содержание)
  - [WiKi проекта](#wiki-проекта)
  - [Концепт](#концепт)
  - [Библиотеки, используемые в проекте](#библиотеки-используемые-в-проекте)
  - [ESP8266 vs ESP32](#esp8266-vs-esp32)

### WiKi проекта
Актуальную документацию по проекту можно найти в [WiKi](https://github.com/vortigont/FireLamp_JeeUI/wiki)

### Прошивка / сборка проекта
Подробно опции прошивки сборки описаны в [WiKi](https://github.com/vortigont/FireLamp_JeeUI/wiki/%D0%A1%D0%B1%D0%BE%D1%80%D0%BA%D0%B0-%D0%B8-%D0%BF%D1%80%D0%BE%D1%88%D0%B8%D0%B2%D0%BA%D0%B0-%D0%BF%D1%80%D0%BE%D0%B5%D0%BA%D1%82%D0%B0)
Залить собраную прошивку можно через [ESPWebFlasher](https://vortigont.github.io/ESPWebFlasher/FireLamp/)

### Концепт
Исходный проект был полностью реструктурирован и переписан. Из "огненой лампы" проект трансформировался в универсальный движёк для работы как с адресными лентами так и RGB HUB75 панелями. Проект академический, используется как платформа для разработки отдельных библиотек под платфому ESP32. Целью разработок - создание качественных асинхронных библиотек, классов и компонентов.

В разработке основное внимание уделяется структуре кода, декомпозиции и объектоориентированности в ущерб набору "фич" и количества функций.
Основная идея развития - проект должен быть лекго конфигурируем и полностью настраиваться без необходимости создания дремучих конфиг файлов и пересборок уникальных прошивок. Вся периферия и функционал должен быть максимально гибко настраиваем уже во время работы кода без необходимости пересборки/перепрошивки проекта.
Проект поставляется в виде [бинарных сборок](https://github.com/vortigont/FireLamp_JeeUI/wiki/%D0%A1%D0%B1%D0%BE%D1%80%D0%BA%D0%B0-%D0%B8-%D0%BF%D1%80%D0%BE%D1%88%D0%B8%D0%B2%D0%BA%D0%B0-%D0%BF%D1%80%D0%BE%D0%B5%D0%BA%D1%82%D0%B0), может быть прошит и использован с любым шильдом/платой под HUB75 информеры/ленты. назначение выводов под периферию выполняется целиком из WebUI.

### Библиотеки, используемые в проекте
В процессе работы на проектом были разработаны с нуля или адаптированы следующие библиотеки:
 - [EmbUI](https://github.com/vortigont/EmbUI) - Embedded WebUI framefork. Building interactive UI based on websockets for your Arduino projects
 - [ESPAsyncButton](https://github.com/vortigont/ESPAsyncButton) - Event-based asynchronous button library for ESP32 family chips. It generate events for various button press patterns, like short/long press, clicks, autorepeat, multiple clicks
 - [LedFB](https://github.com/vortigont/LedFB) - template-based LED framebuffer library for FastLED / AdafruitGFX API
 - [DFMiniMp3](https://github.com/vortigont/DFMiniMp3) - библиотека DFPlayer'а от [Makuna](https://github.com/Makuna/DFMiniMp3), адаптированная для run-time конфигурации
 - [esp32-flashz](https://github.com/vortigont/esp32-flashz) - zlib compressed OTA firmware update for ESP32. Implements on-the-fly OTA images decompression on upload/flashing
 - [TM1637](https://github.com/vortigont/TM1637) - адаптированная библиотека от [AKJ7](https://github.com/AKJ7/TM1637) переработанная для дополнительных эффектов анимации
 - [ESP32-DNSServerAsync](https://github.com/vortigont/ESP32-DNSServerAsync) - Async version of ESP32's DNSServer based on AsyncUDP lib 
 - [CronoS]https://github.com/vortigont/CronoS) - task scheduler for ESP32 based on RTOS with CRON syntax sugar


### ESP8266 vs ESP32
Разработка ведется под контроллеры семейства **esp32**. ESP8266 морально устарел, было принято решение не тратить время на поддержку совместимости и уделить больше времени и ресурсов актуальной платформе.
Последний стабильно работающий на контроллерах 8266 выпуск проекта - версия v3.1.1 в ветке [compat_8266](../../tree/compat_8266), прочий код в ветке [legacy](../../tree/legacy).


