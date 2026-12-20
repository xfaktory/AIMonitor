#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "display.hpp"

#define UI_MAX_SESSIONS 16
#define UI_MAX_INCOMING 12
#define UI_MAX_RECENT 8
#define UI_MAX_SUPERSEDED 8
#define UI_MAX_GO_MODELS 6
#define UI_MAX_GIT_REPOS 5
#define UI_MAX_GIT_ROWS 20
#define UI_MAX_GIT_LANES 6
#define UI_MAX_GIT_SEGMENTS 8
#define GIT_FLAG_MERGE 1
#define GIT_FLAG_HEAD 2
#define GIT_FLAG_DAY 4
// Геометрия экрана дерева git: область списка 92..432 (под шапкой и над
// футером), полоса заголовка дня 22 px, строка коммита 38 px. Прокрутка
// списка — в пикселях содержимого (перетаскивание пальцем вверх/вниз).
#define UI_GIT_DAY_H 22
#define UI_GIT_ROW_H 38
#define UI_GIT_AREA_TOP 92
#define UI_GIT_AREA_BOTTOM 432
#define UI_GIT_VIEWPORT_H (UI_GIT_AREA_BOTTOM - UI_GIT_AREA_TOP)
#define UI_PAGE_SIZE 4
#define UI_SCREEN_W 320
#define UI_SCREEN_H 480

// WS2812-индикация (8-pin extension connector WT32-SC01 Plus: GPIO21 свободен).
#ifndef LED_GPIO
#define LED_GPIO 21
#endif
#ifndef LED_COUNT
#define LED_COUNT 5
#endif
#ifndef LED_BRIGHTNESS_DEFAULT
#define LED_BRIGHTNESS_DEFAULT 48
#endif

// Пульсация. Экран: карточки NEEDS и остановленные пульсируют 10 с на 100 %,
// затем статичны; NEEDS дополнительно напоминает о себе сериями каждые 30 с
// (3 волны по 900 мс), пока ждёт ответа. Пониженная фаза (35 %) — только у
// ленты WS2812: NEEDS — 35 % бессрочно; остановленные — 35 % ещё 60 с, затем
// ровные 35 %.
#define UI_PULSE_FRAME_MS 70
#define UI_PULSE_FULL_MS 10000
#define UI_PULSE_FADE_MS 60000
#define UI_PULSE_FADE_LEVEL 35
#define UI_PULSE_NEEDS_FULL_MS 10000
#define UI_PULSE_NEEDS_LEVEL 35
#define UI_PULSE_NEEDS_PERIOD_MS 900
#define UI_PULSE_DONE_PERIOD_MS 1600
#define UI_PULSE_NEEDS_REMIND_MS 30000
#define UI_PULSE_NEEDS_REMIND_WAVES 3

// NEEDS по умолчанию тапом не глушится: карточка должна звать, пока агент ждёт.
#ifndef UI_PULSE_DISMISS_NEEDS
#define UI_PULSE_DISMISS_NEEDS 0
#endif

// Эвристика NEEDS без поля needs_user: активная сессия в idle считается
// ожидающей пользователя. По умолчанию выключена.
#ifndef NEEDS_FROM_IDLE
#define NEEDS_FROM_IDLE 0
#endif

struct SessionInfo {
    String sessionId;
    String title;
    String workspace;
    String model;
    String status;   // running/stale/completed/failed/cancelled/idle/stopped
    String mode;     // plan / act
    String reason;   // причина остановки
    // Агент ждёт действия пользователя (подтверждение инструмента/вопрос).
    bool needs = false;
    String needsText;
    uint32_t needsSince = 0;
    bool live = false;
    bool active = false;
    bool seenActive = false;
    uint32_t completedAt = 0;
    int32_t pid = 0;
    float durationSec = 0.0f;
    uint32_t tokens = 0;
};

struct GoMeterInfo {
    bool present = false;
    uint8_t percent = 0;
    String status;
    String resetsLabel;
    uint32_t resetsInSec = 0;
    float usedUsd = 0.0f;
    float limitUsd = 0.0f;
};

struct GoModelInfo {
    String id;
    String name;
    uint32_t requests = 0;
    float costUsd = 0.0f;
    float sharePercent = 0.0f;
};

// Статистика OpenCode Go из поля "go" TCP-снимка.
struct GoStatsInfo {
    bool available = false;
    String plan;
    String subscriptionLabel;
    bool cancelAtPeriodEnd = false;
    bool hasForecast = false;
    float forecastPercent = 0.0f;
    String error;
    GoMeterInfo meters[3];  // 0: 5 часов, 1: неделя, 2: месяц
    uint8_t modelCount = 0;
    GoModelInfo models[UI_MAX_GO_MODELS];
};

// Дерево веток git из необязательного блока "git" TCP-снимка.
// Сегмент графа в полосе строки: координаты в полу-дорожках (lane * 2),
// по Y: 0 — верх строки, 1 — центр (узел), 2 — низ строки.
struct GitSegmentInfo {
    uint8_t xa = 0;
    uint8_t ya = 0;
    uint8_t xb = 0;
    uint8_t yb = 2;
    int8_t color = -1;
};

struct GitCommitInfo {
    String hash;     // короткий хэш
    String subject;  // тема коммита (уже обрезана сервером)
    String day;      // подпись дня для строки с флагом GIT_FLAG_DAY
    String branch;   // метка ветки/HEAD для tip-коммитов
    uint8_t lane = 0;
    int8_t color = -1;  // индекс палитры веток (-1 — цвет по умолчанию)
    uint8_t flags = 0;  // GIT_FLAG_MERGE | GIT_FLAG_HEAD | GIT_FLAG_DAY
    uint8_t segCount = 0;
    GitSegmentInfo segs[UI_MAX_GIT_SEGMENTS];
};

struct GitRepoInfo {
    String name;
    String error;
    uint32_t total = 0;
    uint8_t shown = 0;
    uint8_t laneCount = 1;
    uint8_t rowCount = 0;
    GitCommitInfo rows[UI_MAX_GIT_ROWS];
};

struct GitInfo {
    uint8_t repoCount = 0;
    GitRepoInfo repos[UI_MAX_GIT_REPOS];
};

// Настройки индикации: приходят от сервера в необязательном блоке "ui"
// снимка (разреженно — только изменённые ключи), хранятся в NVS.
struct UiConfig {
    // Лента WS2812.
    bool ledEnabled = true;
    uint8_t ledBrightness = LED_BRIGHTNESS_DEFAULT;  // 1..255
    String ledMode = "status";                        // status | sessions | off
    // Пульсация карточек.
    uint32_t pulseFullMs = UI_PULSE_FULL_MS;
    uint32_t pulseFadeMs = UI_PULSE_FADE_MS;
    uint8_t pulseFadeLevel = UI_PULSE_FADE_LEVEL;
    uint32_t needsFullMs = UI_PULSE_NEEDS_FULL_MS;
    uint8_t needsLevel = UI_PULSE_NEEDS_LEVEL;
    uint32_t needsPeriodMs = UI_PULSE_NEEDS_PERIOD_MS;
    uint32_t donePeriodMs = UI_PULSE_DONE_PERIOD_MS;
    // Напоминание NEEDS на экране: каждые needsRemindMs — серия из
    // needsRemindWaves волн (needsRemindMs == 0 — напоминания выключены).
    uint32_t needsRemindMs = UI_PULSE_NEEDS_REMIND_MS;
    uint8_t needsRemindWaves = UI_PULSE_NEEDS_REMIND_WAVES;
    bool dismissNeeds = UI_PULSE_DISMISS_NEEDS != 0;
    // Цвета ленты, 0xRRGGBB.
    uint32_t workA = 0x8B5CF6;     // фиолетовый
    uint32_t workB = 0x38BDF8;     // голубой
    uint32_t needsColor = 0xFB923C;
    uint32_t errorColor = 0xF87171;
    uint32_t doneColor = 0x22C55E;
};

// То, что приходит в одном JSON-снимке.
struct IncomingSnapshot {
    uint32_t count = 0;
    uint32_t liveCount = 0;
    uint32_t port = 0;
    uint8_t activeCount = 0;
    SessionInfo active[UI_MAX_INCOMING];
    uint8_t recentCount = 0;
    SessionInfo recent[UI_MAX_RECENT];
    // ID сессий, замещённых Reset Chat: их нужно убрать с экрана.
    uint8_t supersededCount = 0;
    String superseded[UI_MAX_SUPERSEDED];
    bool hasGo = false;
    GoStatsInfo go;
    // Блок "git": деревья веток репозиториев (до 5 экранов).
    bool hasGit = false;
    GitInfo git;
    // Блок "ui": итоговая конфигурация после наложения на текущую.
    bool hasUi = false;
    UiConfig ui;
};

// Состояние устройства: активные + удержанные завершённые.
struct MonitorSnapshot {
    bool valid = false;
    bool timedOut = false;
    bool viaWifi = false;
    uint32_t count = 0;
    uint32_t liveCount = 0;
    uint32_t completedCount = 0;
    uint32_t port = 0;
    uint32_t receivedAt = 0;
    uint8_t sessionCount = 0;
    SessionInfo sessions[UI_MAX_SESSIONS];
    GoStatsInfo go;
    GitInfo git;
    UiConfig ui;
};

// Состояние Wi-Fi для индикатора в заголовке экрана.
enum class WifiUiState : uint8_t {
    Unconfigured,
    Connecting,
    Connected,
    Failed,
};

struct WifiUiInfo {
    WifiUiState state = WifiUiState::Unconfigured;
    int32_t rssi = 0;
};

// Состояние соединения с TCP-сервером Cline Monitor.
enum class ServerUiState : uint8_t {
    Unconfigured,
    Connecting,
    Connected,
    Failed,
};

struct ServerUiInfo {
    ServerUiState state = ServerUiState::Unconfigured;
};

// Блок настроек индикации ("ui") из JSON: накладывает присутствующие секции
// led/pulse/colors на cfg, отсутствующие ключи не трогает.
bool uiConfigPatchFromObject(JsonObject source, UiConfig& cfg);
// Сериализация конфигурации в JSON-объект {"led":..,"pulse":..,"colors":..}.
void uiConfigWriteJson(JsonObject target, const UiConfig& cfg);
String uiConfigToJson(const UiConfig& cfg);
// Разбор сохранённой строки uiConfigToJson (cfg предварительно = дефолты).
bool uiConfigFromJson(const String& json, UiConfig& cfg);
bool uiConfigEquals(const UiConfig& a, const UiConfig& b);

// Разбирает одну JSON-строку снимка Cline Monitor. baseUi — текущая
// конфигурация индикации: блок "ui" снимка накладывается на неё (разреженно).
bool parseSnapshot(const String& line, IncomingSnapshot& out,
                   const UiConfig& baseUi);

// Сливает снимок с состоянием: активные + 10 минут завершённых.
void mergeSnapshot(MonitorSnapshot& state, const IncomingSnapshot& incoming,
                   uint32_t nowMs);

// Сбрасывает состояние снимка на месте (без временного MonitorSnapshot ~10 КБ
// на стеке задачи). Используется при таймауте связи.
void uiResetSnapshot(MonitorSnapshot& snapshot);

// Возвращает количество страниц карточек (минимум 1).
uint8_t uiPageCount(const MonitorSnapshot& snapshot);

// Количество экранов: 0 — сессии, 1 — статистика Go, 2.. — репозитории git.
uint8_t uiScreenCount(const MonitorSnapshot& snapshot);

// Прокрутка экрана git — в пикселях содержимого (перетаскивание пальцем).
// uiGitContentHeight — суммарная высота всех строк (с заголовками дней).
uint16_t uiGitContentHeight(const GitRepoInfo& repo);

// Максимальное смещение прокрутки; 0, если всё содержимое на экране.
uint16_t uiGitMaxScrollPx(const GitRepoInfo& repo);

// Смещение верха строки row от начала содержимого (в пикселях).
uint16_t uiGitRowOffset(const GitRepoInfo& repo, uint8_t row);

// Индекс первой видимой строки при смещении scrollPx.
uint8_t uiGitTopRow(const GitRepoInfo& repo, uint16_t scrollPx);

// end-индекс (не включая) окна строк, начинающегося со start и
// помещающегося на экран: тап по экрану листает такие «страницы» строк.
uint8_t uiGitWindowEnd(const GitRepoInfo& repo, uint8_t start);

// end-индекс (не включая) строк, реально видимых при прокрутке scrollPx
// (для диапазона «N-M из T» в футере, с учётом частично видимых строк).
uint8_t uiGitVisibleEnd(const GitRepoInfo& repo, uint16_t scrollPx);

// true, если полноэкранный буфер создан в PSRAM (диагностика).
bool uiCanvasActive();

// true, если VLW-шрифты Archangelsk загружены в PSRAM; false — откат на Unifont.
bool uiFontsActive();

// Волна пульсации 0..255 (синус-таблица) с периодом periodMs; общая для
// карточек и ленты WS2812.
uint8_t uiPulseLevel(uint32_t nowMs, uint32_t periodMs);

// true, если хотя бы одна видимая карточка на странице сейчас пульсирует.
bool uiPulseNeeded(const MonitorSnapshot& snapshot, uint8_t page,
                   uint8_t screen, uint32_t nowMs, uint32_t dismissAt);

// Частичная перерисовка пульсирующих карточек (маленький sprite в PSRAM).
// Если sprite недоступен, ничего не делает.
void uiPulseDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
                 uint8_t page, uint32_t nowMs, uint32_t dismissAt);

// Рисует экран в полноэкранный sprite (PSRAM) либо напрямую.
// screen: 0 — карточки сессий, 1 — статистика OpenCode Go, 2.. — git.
// page: для сессий — страница карточек, для экранов git — смещение
// прокрутки списка строк в пикселях.
// dismissAt: тап-приглушение пульсации (события старше него не пульсируют).
void uiDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
            uint16_t page, const WifiUiInfo& wifi, const ServerUiInfo& server,
            uint32_t nowMs, uint8_t screen = 0, uint32_t dismissAt = 0);

// Плавный переход между экранами (горизонтальный слайд).
// dir: +1 — новый экран въезжает справа (свайп влево), -1 — слева.
// uiSlideStart сохраняет текущий кадр во втором буфере и рисует целевой экран.
// false — анимация недоступна (нет второго буфера), нужна обычная перерисовка.
bool uiSlideStart(const MonitorSnapshot& snapshot, uint16_t page,
                  const WifiUiInfo& wifi, const ServerUiInfo& server,
                  uint32_t nowMs, uint8_t screen, int8_t dir,
                  uint32_t dismissAt = 0);
bool uiSlideActive();
// Рисует очередной кадр слайда; false — анимация завершена.
bool uiSlideStep(LGFX_SC01Plus& tft, uint32_t nowMs);
// true, если второй полноэкранный буфер создан (диагностика).
bool uiSlideAvailable();

// Экран загрузки/ожидания данных.
void uiSplash(LGFX_SC01Plus& tft, const char* line1, const char* line2);
