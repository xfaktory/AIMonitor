# AIMonitor — WT32-SC01 Plus

Устройство на **WT32-SC01 Plus** (ESP32-S3, 3.5" 480×320, ST7796, FT5x06)
показывает активные сессии **Cline Session Monitor**, получая JSON-снимки
по **USB-CDC** или напрямую по **Wi-Fi (TCP)**. Прошивка — PlatformIO
(Arduino + LovyanGFX + ArduinoJson); для Wi-Fi на PC не нужен мост,
а для USB-режима работает `host/cline_serial_bridge.py`.

```
[Cline Session Monitor]  TCP :63536 ── Wi-Fi (TCP, напрямую) ──► WT32-SC01 Plus
        │ JSON-снимок
        └──► [cline_serial_bridge.py] ── COM/USB-CDC ──────────► WT32-SC01 Plus
```

## Что на экране

- заголовок; в правом верхнем углу — **иконка Wi-Fi**:
  зелёная с полосками уровня сигнала (подключено), жёлтая (идёт подключение),
  красная (нет подключения), красная перечёркнутая (Wi-Fi не настроен);
  рядом с полосками — **иконка соединения с сервером**: зелёная (сервер
  отвечает), жёлтая (идёт подключение), красная (сервер недоступен), красная
  перечёркнутая (адрес сервера не настроен). Тип подключения и TCP-порт на
  экране не выводятся;
- количество активных/живых и завершённых (удерживаемых 10 минут);
- карточки (3 на страницу): заголовок — последний активный запрос пользователя
  (кириллица), рабочая папка,
  модель, PID, время последнего запроса/токены, режим **PLAN/ACT**;
  у активной задачи время идёт от начала последнего запроса пользователя
  (`<user_input>`), а у остановленной/завершённой оно фиксируется на моменте
  остановки и показывается вместе с причиной: `2m 10s · завершена`;
- **остановленные задачи (включая завершённые) — в начале списка**, активные
  ниже; внутри групп новые остановки выше;
- **цветовые маркеры состояния**:
  - **зелёный** — завершённые и остановленные задачи (`DONE`, `IDLE`, `STOP`):
    зелёный маркер, бейдж и зелёный оттенок фона карточки;
  - **красный** — ошибка и отмена (`ERROR`, `CANCEL`): красный маркер, бейдж
    и красноватый фон карточки;
  - **голубой** — активная сессия в режиме **Act**: маркер, бейдж `LIVE`/`STALE`,
    бейдж `ACT` и таймер;
  - **жёлтый** — активная сессия в режиме **Plan**: маркер, бейдж `LIVE`/`STALE`,
    бейдж `PLAN` и таймер;
- остановленная сессия висит **10 минут** с причиной остановки, затем
  исчезает. Если она снова становится активной — таймер сбрасывается;
- если сервер пометил отменённую сессию как замещённую Reset Chat
  (`superseded[]`), она сразу удаляется с экрана и не остаётся «призраком»;
- сервер уточняет статус по последнему сообщению истории: активная работа или
  thinking → `running`/`LIVE`, финальный ответ → `completed`/`DONE`; `plan`/`act`
  берутся из `mode` последнего реального запроса пользователя;
- при обновлении не более 5 секунд назад в футере отображается
  «обновлено сейчас», затем счётчик секунд/минут/часов;
- листание: тап по экрану или автоматически каждые 5 с;
- если снимок не обновлялся **15 секунд**, список полностью очищается и
  экран показывает «Данные устарели» (`SNAPSHOT_TIMEOUT_MS` в
  `platformio.ini`). Удержание завершённых — `RETAIN_COMPLETED_MS=600000`.

## Железо и распиновка

| Узел | Параметры |
|------|-----------|
| MCU | ESP32-S3, 16 MB flash, 2 MB QSPI PSRAM (`n16r2`) |
| LCD | ST7796, 320×480, 8080 8-bit parallel |
| LCD WR / RS | GPIO47 / GPIO0 |
| LCD D0..D7 | 9, 46, 3, 8, 18, 17, 16, 15 |
| LCD RST / BL | GPIO4 / GPIO45 |
| Touch | FT5x06, I2C SDA=6, SCL=5, INT=7 |
| USB | native USB (D+=20, D-=19) |

Драйвер дисплея (`src/display.hpp`) повторяет конфигурацию PanelLan для
SC01 Plus. Ориентация задаётся `SCREEN_ROTATION` в `platformio.ini`
(по умолчанию 1 = альбомная; если картинка перевёрнута — 0/2/3).

> Плата определяется esptool как ESP32-S3, **16 MB flash, 2 MB QSPI PSRAM**
> (`esp32-s3-devkitc1-n16r2`). Для ревизии 8 MB используйте
> `esp32-s3-devkitc1-n8r2` в `platformio.ini`.

## Прошивка

```powershell
cd C:\workspace\AIMonitor
# чтобы PlatformIO не падал на Unicode-прогрессе в cp1251-консоли:
$env:PYTHONUTF8='1'; $env:PYTHONIOENCODING='utf-8'

C:\Users\xar\.platformio\penv\Scripts\pio.exe run
C:\Users\xar\.platformio\penv\Scripts\pio.exe run -t upload --upload-port COM15
```

- Плата подключается по USB-C; в диспетчере устройств появляется
  «USB JTAG/serial debug unit» / COM-порт ESP32-S3 (в данном случае COM15).
- Если автоматический сброс не сработал: удерживайте **BOOT**, нажмите
  **RESET**, отпустите BOOT и повторите upload.
- Монитор порта: `pio device monitor`. Не запускайте его одновременно с
  мостом — COM-порт занимает только одно приложение.

## Мост на PC

```powershell
cd C:\workspace\AIMonitor
py -m pip install -r host\requirements.txt
py host\cline_serial_bridge.py --list          # посмотреть COM-порты
py host\cline_serial_bridge.py                 # автоопределение порта
py host\cline_serial_bridge.py --port COM15    # явно указать порт
py host\cline_serial_bridge.py --print-device  # печатать ответы платы
py host\cline_serial_bridge.py --dry-run --once
```

Быстрый запуск всего: `.\run_demo.bat` — стартует Cline Monitor в трее и
мост USB-CDC (Ctrl+C останавливает мост; монитор закрывается через меню
значка).

- TCP-порт берётся из `%APPDATA%\ClineSessionMonitor\settings.json`
  (поле `tcp_port`, сейчас закреплён **63536**) или `--tcp-port`.
- Приложение Cline Monitor должно быть запущено (его TCP-сервер отдаёт
  снимок при подключении).
- `--dry-run` печатает JSON без записи в COM-порт — удобно для проверки.
- `--interval 2` — период опроса; `--once` — один снимок.
- Мост открывает порт с **DTR=True, RTS=False**: иначе native USB-CDC
  перезагружает ESP32-S3 и первый JSON теряется. После открытия порта
  выдерживается 0.6 с на «знакомство» с хостом.
- Автоопределение ищет ESP32-S3 USB Serial/JTAG (VID 0x303A, PID 0x1001),
  затем CDC/CH340; WCH-Link и Bluetooth игнорируются.

## Wi-Fi и настройка через USB

ESP32-S3 настраивается **из приложения Cline Monitor по USB** (кнопка
**«WiFi ESP»** в toolbar):

1. Остановите USB-мост, если он запущен (Ctrl+C) — COM-порт занимает только
   одно приложение.
2. В Cline Monitor нажмите «WiFi ESP». Диалог **сам находит** плату, открывает
   COM-порт, запрашивает `hello` и сразу сканирует сети Wi-Fi.
3. В диалоге показан **адрес TCP-сервера** Cline Monitor (LAN IPv4 и порт
   `63536`). Он будет передан устройству вместе с параметрами сети.
4. Выберите сеть (или введите скрытый SSID), введите пароль и нажмите
   **«Сохранить и подключить»**.
5. После ответа «ESP подключён…» с IP-адресом USB-мост больше не нужен:
   устройство само опрашивает TCP-сервер Cline Monitor (одно подключение =
   один JSON-снимок) каждые 2 секунды.

Параметры (SSID, пароль, IPv4 сервера, порт) сохраняются в **NVS** (`Preferences`,
namespace `aimonitor`), поэтому после перезагрузки плата подключается сама.
Для запуска без USB-моста используйте `.\run_wifi.bat` — он стартует только
Cline Monitor в трее.

Особенности:

- Только диапазон **2.4 ГГц**; компьютер и ESP должны быть в одной LAN.
- Адрес `127.0.0.1` с ESP недоступен — нужен LAN-адрес компьютера
  (`192.168.x.x`/`10.x.x.x`); разрешите входящие TCP на порт в брандмауэре.
- Пароль Wi-Fi хранится в NVS в открытом виде.
- Если Wi-Fi пропал, плата повторяет подключение каждые 30 с; при этом
  USB-снимки (если мост запущен) снова принимаются как резервные.
- Сервер опрашивается каждые 2 с; если подключиться к нему не удалось
  (сервер не запущен/недоступен), следующая попытка — через 30 с.
- Настройки Wi-Fi и сервера хранятся в NVS и после перезагрузки плата сама
  подключается к сети и серверу без повторной настройки по USB.
- Когда свежий Wi-Fi-снимок есть (моложе 10 с), USB-снимки игнорируются,
  чтобы источник не «мигал»; команды настройки по USB обрабатываются всегда.
- В правом верхнем углу показывается только Wi-Fi-иконка; транспорт
  (`USB`/`WiFi`) и порт на экран больше не выводятся. Если свежих данных
  нет дольше 15 с — список очищается.

## Протокол

Одна строка JSON на снимок, окончание `\n`, UTF-8. Пример (сокращён):

```json
{"protocol":"cline-monitor","version":2,"generated_at":"...","host":"PC","port":63536,"count":1,"live_count":1,"recent_count":2,"recent_window_seconds":900,"superseded":[],"sessions":[{"session_id":"...","status":"running","effective_status":"running","is_live":true,"pid":15276,"title":"нужно написать приложение…","workspace_root":"C:/workspace/clineMonitor","model":"deepseek-v4.1-flash","action_mode":"act","stop_reason":"","stop_reason_text":"","duration_seconds":4500.0,"total_tokens":21360}],"recent":[{"session_id":"...","status":"cancelled","effective_status":"cancelled","action_mode":"plan","stop_reason":"cancelled","stop_reason_text":"отменена","ended_at":"..."}]}
```

Прошивка разбирает `count`, `live_count`, `port`, `sessions[]` (активные),
`recent[]` (остановленные за последние 15 минут) и `superseded[]` (ID сессий,
замещённых Reset Chat, — удаляются из состояния экрана). Поля сессии:
`session_id`, `title`, `workspace_root`, `model`, `effective_status`,
`is_live`, `pid`, `request_duration_seconds` (время последнего запроса;
если поля нет — используется `duration_seconds`), `total_tokens`,
`action_mode`, `stop_reason_text`. Устройство хранит до 16 записей и
показывает по 3. RX-буфер USB-CDC — 24 КБ, мост ограничивает снимок 20 КБ.
По Wi-Fi плата читает ту же JSON-строку через lwIP-сокет с таймаутами 1 с
на connect/recv.

### Команды настройки по USB

Короткие JSON-строки (по одной в строке, UTF-8) отправляются в COM-порт;
устройство отвечает JSON-событиями (логи `ALIVE`/`OK`/`ERR` клиент
игнорирует):

| Команда | Ответ |
|---|---|
| `{"cmd":"hello"}` | `{"event":"hello","fw":"aimonitor","version":2,"chip":"ESP32-S3","mac":"...","wifi":{"configured":false,"state":"unconfigured",...}}` |
| `{"cmd":"status"}` | `{"event":"status",...,"wifi":{"configured":true,"state":"connected","ssid":"...","ip":"192.168.1.55","rssi":-61,"host":"192.168.1.177","port":63536,"last_data_age":1,"transport":"wifi"}}` |
| `{"cmd":"wifi_scan"}` | `{"event":"wifi_scan","count":13,"networks":[{"ssid":"...","rssi":-61,"open":false},...]}` (до 20 сетей, сортировка по RSSI) |
| `{"cmd":"wifi_config","ssid":"...","password":"...","host":"192.168.1.177","port":63536}` | `{"event":"wifi_config","ok":true,...}`; далее состояние опрашивается через `status` (`connecting` → `connected`/`failed`) |
| `{"cmd":"wifi_forget"}` | `{"event":"wifi_forget","ok":true,...}` — удаляет SSID/пароль из NVS |

Поля `wifi.state`: `unconfigured`, `connecting`, `connected`, `failed`.
`host` должен быть IPv4-адресом. Wi-Fi реализован напрямую через ESP-IDF
(`esp_wifi` + lwIP-сокеты), без Arduino-библиотеки `WiFi`.

## Диагностика

Прошивка пишет в последовательный порт короткие строки:

```
ALIVE 25
OK active=2 recent=1 total=3 done=1 first=1 sprite=1 via=wifi
WIFI autoconnect ssid=... server=192.168.1.177:63536
WIFI retry 30
ERR parse len=...
```

`BOOT ... wifi=0|1 state=...` и `LCD 480x320 sprite=1 ready` видны при мониторе
порта после сброса платы. `sprite=1` означает, что полноэкранный буфер
создан в PSRAM; при 0 используется прямая отрисовка. Для Wi-Fi-снимков в
`OK` будет `via=wifi`.

При простое дольше `SNAPSHOT_TIMEOUT_MS` (15 с) в лог выводится
`CLEAR timeout`, список сессий и счётчики очищаются.

## Структура

```
platformio.ini              — сборка (board, lib_deps, USB-CDC, rotation)
src/main.cpp                — USB-CDC + Wi-Fi (esp_wifi/lwIP), тач, страницы
src/display.hpp             — ST7796 8080 + FT5x06 + подсветка
src/ui.hpp / ui.cpp         — JSON-разбор и отрисовка интерфейса
src/font_unifont_cyrillic.h — U8g2 Unifont (Latin+Cyrillic), OFL/GPLv2+ exception
host/cline_serial_bridge.py — TCP → COM/USB-CDC мост (USB-режим)
host/requirements.txt       — pyserial
run_demo.bat                — USB-режим: монитор в трее + мост
run_wifi.bat                — Wi-Fi-режим: только монитор в трее
```

## Ограничения

- Wi-Fi только **2.4 ГГц**; параметры сети задаются из Cline Monitor по USB.
- USB-мост нужен только для USB-режима/резервного канала; для настройки
  Wi-Fi COM-порт должен быть свободен от моста.
- Нет авторизации в TCP-сервере Cline Monitor — метаданные сессий доступны
  всем в локальной сети (полный текст задач не передаётся). Разрешите порт
  в брандмауэре Windows.
- Пароль Wi-Fi хранится в NVS ESP32 в открытом виде.
- Экран обновляется раз в секунду; снимки приходят раз в 2 с.
- Удержание завершённой сессии — 10 минут с момента обнаружения остановки.
- Причина остановки берётся из статуса Cline: completed/failed/cancelled/idle.
- plan/act определяется по последнему `<user_input mode="...">` в истории.
- Кириллица отображается шрифтом Unifont 16px; очень длинные заголовки
  обрезаются многоточием.
