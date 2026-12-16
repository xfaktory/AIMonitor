#pragma once

#include <Arduino.h>
#include "display.hpp"

#define UI_MAX_SESSIONS 16
#define UI_MAX_INCOMING 12
#define UI_MAX_RECENT 8
#define UI_MAX_SUPERSEDED 8
#define UI_MAX_GO_MODELS 6
#define UI_PAGE_SIZE 4
#define UI_SCREEN_W 320
#define UI_SCREEN_H 480

struct SessionInfo {
    String sessionId;
    String title;
    String workspace;
    String model;
    String status;   // running/stale/completed/failed/cancelled/idle/stopped
    String mode;     // plan / act
    String reason;   // причина остановки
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

// Разбирает одну JSON-строку снимка Cline Monitor.
bool parseSnapshot(const String& line, IncomingSnapshot& out);

// Сливает снимок с состоянием: активные + 10 минут завершённых.
void mergeSnapshot(MonitorSnapshot& state, const IncomingSnapshot& incoming,
                   uint32_t nowMs);

// Возвращает количество страниц карточек (минимум 1).
uint8_t uiPageCount(const MonitorSnapshot& snapshot);

// true, если полноэкранный буфер создан в PSRAM (диагностика).
bool uiCanvasActive();

// true, если VLW-шрифты Archangelsk загружены в PSRAM; false — откат на Unifont.
bool uiFontsActive();

// Рисует экран в полноэкранный sprite (PSRAM) либо напрямую.
// screen: 0 — карточки сессий, 1 — статистика OpenCode Go.
void uiDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
            uint8_t page, const WifiUiInfo& wifi, const ServerUiInfo& server,
            uint32_t nowMs, uint8_t screen = 0);

// Плавный переход между экранами (горизонтальный слайд).
// dir: +1 — новый экран въезжает справа (свайп влево), -1 — слева.
// uiSlideStart сохраняет текущий кадр во втором буфере и рисует целевой экран.
// false — анимация недоступна (нет второго буфера), нужна обычная перерисовка.
bool uiSlideStart(const MonitorSnapshot& snapshot, uint8_t page,
                  const WifiUiInfo& wifi, const ServerUiInfo& server,
                  uint32_t nowMs, uint8_t screen, int8_t dir);
bool uiSlideActive();
// Рисует очередной кадр слайда; false — анимация завершена.
bool uiSlideStep(LGFX_SC01Plus& tft, uint32_t nowMs);
// true, если второй полноэкранный буфер создан (диагностика).
bool uiSlideAvailable();

// Экран загрузки/ожидания данных.
void uiSplash(LGFX_SC01Plus& tft, const char* line1, const char* line2);
