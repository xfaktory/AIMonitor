#pragma once

#include <Arduino.h>
#include "display.hpp"

#define UI_MAX_SESSIONS 16
#define UI_MAX_INCOMING 12
#define UI_MAX_RECENT 8
#define UI_MAX_SUPERSEDED 8
#define UI_PAGE_SIZE 3
#define UI_SCREEN_W 480
#define UI_SCREEN_H 320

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

// Рисует экран в полноэкранный sprite (PSRAM) либо напрямую.
void uiDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
            uint8_t page, const WifiUiInfo& wifi, const ServerUiInfo& server,
            uint32_t nowMs);

// Экран загрузки/ожидания данных.
void uiSplash(LGFX_SC01Plus& tft, const char* line1, const char* line2);
