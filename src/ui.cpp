#include "ui.hpp"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

#include "font_archangelsk.h"
#include "font_unifont_cyrillic.h"

namespace {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

constexpr uint16_t COLOR_BG = rgb565(9, 14, 26);
constexpr uint16_t COLOR_HEADER = rgb565(17, 27, 48);
constexpr uint16_t COLOR_CARD = rgb565(24, 37, 62);
constexpr uint16_t COLOR_DETAILS = rgb565(12, 20, 35);
constexpr uint16_t COLOR_BORDER = rgb565(48, 66, 98);
constexpr uint16_t COLOR_TEXT = rgb565(240, 245, 252);
constexpr uint16_t COLOR_MUTED = rgb565(154, 170, 194);
constexpr uint16_t COLOR_ACCENT = rgb565(56, 189, 248);
constexpr uint16_t COLOR_LIVE = rgb565(52, 211, 153);
constexpr uint16_t COLOR_STALE = rgb565(245, 180, 70);
constexpr uint16_t COLOR_ERROR = rgb565(248, 113, 113);
constexpr uint16_t COLOR_ERROR_BG = rgb565(56, 24, 30);
constexpr uint16_t COLOR_ERROR_BORDER = rgb565(150, 50, 58);
constexpr uint16_t COLOR_DONE = rgb565(34, 197, 94);
constexpr uint16_t COLOR_DONE_BG = rgb565(17, 58, 41);
constexpr uint16_t COLOR_DONE_BORDER = rgb565(36, 130, 78);
constexpr uint16_t COLOR_PLAN = rgb565(250, 204, 21);
constexpr uint16_t COLOR_ACT = rgb565(56, 189, 248);

// Палитра веток git — совпадает с cline_monitor/git_tree/config.py (GIT_PALETTE_RGB).
constexpr uint16_t GIT_PALETTE[10] = {
    rgb565(0x25, 0x63, 0xEB), rgb565(0xD9, 0x77, 0x06),
    rgb565(0x05, 0x96, 0x69), rgb565(0xDB, 0x27, 0x77),
    rgb565(0x7C, 0x3A, 0xED), rgb565(0x08, 0x91, 0xB2),
    rgb565(0xDC, 0x26, 0x26), rgb565(0x65, 0xA3, 0x0D),
    rgb565(0xC0, 0x26, 0xD3), rgb565(0x0D, 0x94, 0x88),
};
constexpr uint16_t COLOR_GIT_DEFAULT = rgb565(0x64, 0x74, 0x8B);
constexpr uint16_t COLOR_DAY_HEADER = rgb565(17, 27, 48);
// NEEDS (агент ждёт действия пользователя) — оранжевый, отличим от жёлтого PLAN.
constexpr uint16_t COLOR_NEEDS = rgb565(251, 146, 60);
constexpr uint16_t COLOR_NEEDS_BG = rgb565(84, 46, 14);
constexpr uint16_t COLOR_NEEDS_BORDER = rgb565(190, 110, 40);
// «Горячие» оттенки для плавной пульсации фона и рамки карточки.
constexpr uint16_t COLOR_NEEDS_BG_HI = rgb565(138, 80, 20);
constexpr uint16_t COLOR_NEEDS_BORDER_HI = rgb565(251, 146, 60);
constexpr uint16_t COLOR_DONE_BG_HI = rgb565(26, 92, 62);
constexpr uint16_t COLOR_DONE_BORDER_HI = rgb565(58, 178, 108);
constexpr uint16_t COLOR_ERROR_BG_HI = rgb565(92, 36, 44);
constexpr uint16_t COLOR_ERROR_BORDER_HI = rgb565(216, 84, 92);

// Линейное смешивание двух цветов RGB565 (t: 0 — a, 255 — b).
uint16_t blend565(uint16_t a, uint16_t b, uint8_t t) {
    if (t == 0) {
        return a;
    }
    if (t == 255) {
        return b;
    }
    const int ar = (a >> 11) & 0x1F;
    const int ag = (a >> 5) & 0x3F;
    const int ab = a & 0x1F;
    const int br = (b >> 11) & 0x1F;
    const int bg = (b >> 5) & 0x3F;
    const int bb = b & 0x1F;
    const int r = ar + ((br - ar) * (int)t) / 255;
    const int g = ag + ((bg - ag) * (int)t) / 255;
    const int bl = ab + ((bb - ab) * (int)t) / 255;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

// Состояние пульсации карточки на экране.
struct CardPulse {
    uint8_t amplitude = 0;   // 0 — статична, 255 — пульсирует (100 %)
    uint32_t clockMs = 0;    // фаза волны: каждая серия стартует с нуля
    uint32_t periodMs = UI_PULSE_DONE_PERIOD_MS;
};

// Карточки пульсируют на 100 % только первые full_ms, затем статичны:
// пониженная фаза (needsLevel / fadeLevel) — исключительно для ленты WS2812.
// NEEDS дополнительно напоминает о себе: после полной фазы каждые
// needsRemindMs — короткая серия из needsRemindWaves волн, пока ждёт ответа.
// Тап (dismissAt) глушит уже показанные события; новые снова пульсируют.
CardPulse cardPulseState(const SessionInfo& session, uint32_t nowMs,
                         uint32_t dismissAt, const UiConfig& cfg) {
    CardPulse pulse;
    if (session.needs) {
        pulse.periodMs = cfg.needsPeriodMs;
        if (cfg.dismissNeeds && dismissAt != 0 && session.needsSince != 0 &&
            (int32_t)(session.needsSince - dismissAt) <= 0) {
            return pulse;
        }
        const uint32_t age =
            session.needsSince != 0 ? nowMs - session.needsSince : 0;
        if (age < cfg.needsFullMs) {
            pulse.amplitude = 255;
            pulse.clockMs = age;
            return pulse;
        }
        if (cfg.needsRemindMs == 0) {
            return pulse;  // напоминания выключены
        }
        const uint32_t remindAge = age - cfg.needsFullMs;
        const uint32_t cycle = remindAge % cfg.needsRemindMs;
        const uint32_t burstMs =
            (uint32_t)cfg.needsRemindWaves * cfg.needsPeriodMs;
        if (cycle < burstMs) {
            pulse.amplitude = 255;
            pulse.clockMs = cycle;
        }
        return pulse;
    }
    if (session.active) {
        return pulse;
    }
    pulse.periodMs = cfg.donePeriodMs;
    if (dismissAt != 0 && session.completedAt != 0 &&
        (int32_t)(session.completedAt - dismissAt) <= 0) {
        return pulse;
    }
    const uint32_t age =
        session.completedAt != 0 ? nowMs - session.completedAt : 0;
    if (age < cfg.pulseFullMs) {
        pulse.amplitude = 255;
        pulse.clockMs = age;
    }
    return pulse;
}

// Вертикальная компоновка 320x480: шапка 40 px, блок счётчиков до 94 px,
// 4 карточки по 80 px с зазором 6 px (94..432), футер в две строки (442..476).
constexpr int CARD_X = 10;
constexpr int CARD_W = UI_SCREEN_W - 20;
constexpr int CARD_H = 80;
constexpr int CARD_GAP = 6;
constexpr int CARD_Y = 94;
constexpr int FOOTER_Y = UI_SCREEN_H - 40;
constexpr int FOOTER_LINE_H = 19;
constexpr uint32_t LINK_TIMEOUT_MS = 10000;

// Archangelsk отличается от прежних шрифтов метриками: строка 19 px вместо
// 16 у Unifont, прописные на 1-2 px выше. COUNT_CAP_TOP — отступ от верха
// ячейки текста до верха цифр (см. src/font_archangelsk.h).
constexpr int COUNT_CAP_TOP = FONT_ARCHANGELSK_COUNT_CAP_TOP;
// X подписей справа от крупного счётчика: «88» в 40 px доходит до x=62.
constexpr int COUNT_TEXT_X = 70;

// Шрифты интерфейса — Archangelsk (tools/fonts/Archangelsk.ttf), которые
// tools/gen_fonts.py превращает в VLW (lgfx::VLWfont, 8 бит/пиксель, AA).
// Таблицы VLW раскладываются в PSRAM при первой отрисовке текста.
lgfx::VLWfont fontBodyVlw;
lgfx::VLWfont fontTitleVlw;
lgfx::VLWfont fontCountVlw;
lgfx::PointerWrapper fontBodyData(font_archangelsk_body,
                                  sizeof(font_archangelsk_body));
lgfx::PointerWrapper fontTitleData(font_archangelsk_title,
                                   sizeof(font_archangelsk_title));
lgfx::PointerWrapper fontCountData(font_archangelsk_count,
                                   sizeof(font_archangelsk_count));
// Запасной шрифт, если VLW-таблицы не удалось разместить в PSRAM.
const lgfx::U8g2font FALLBACK_FONT(u8g2_font_unifont_t_cyrillic);
bool fontsLoaded = false;
bool fontsFailed = false;

bool ensureFonts() {
    if (fontsLoaded) {
        return true;
    }
    if (fontsFailed) {
        return false;
    }
    fontsLoaded = fontBodyVlw.loadFont(&fontBodyData) &&
                  fontTitleVlw.loadFont(&fontTitleData) &&
                  fontCountVlw.loadFont(&fontCountData);
    if (!fontsLoaded) {
        fontsFailed = true;
    }
    return fontsLoaded;
}

// Основной текст: Archangelsk 18 px (Latin + Cyrillic).
const lgfx::IFont* bodyFont() {
    if (!ensureFonts()) {
        return &FALLBACK_FONT;
    }
    return &fontBodyVlw;
}

// Заголовки/крупные подписи: Archangelsk 26 px.
const lgfx::IFont* titleFont() {
    if (!ensureFonts()) {
        return &FALLBACK_FONT;
    }
    return &fontTitleVlw;
}

// Крупный счётчик сессий: Archangelsk 40 px (только цифры).
const lgfx::IFont* countFont() {
    if (!ensureFonts()) {
        return &FALLBACK_FONT;
    }
    return &fontCountVlw;
}

constexpr uint32_t SLIDE_MS = 280;
constexpr int SLIDE_CHUNK_ROWS = 16;

LGFX_Sprite canvas;
LGFX_Sprite canvasAlt;
// Пинг-понг кадров: drawSprite — куда рисуем, frontSprite — что на экране.
LGFX_Sprite* drawSprite = &canvas;
LGFX_Sprite* frontSprite = nullptr;
bool canvasInitialized = false;
bool canvasReady = false;
bool altReady = false;

// Маленький спрайт под частичную перерисовку пульсирующих карточек:
// рисуем в него одну карточку и пушим полосу 320x80 на экран, не трогая
// полноэкранные буферы (canvas/canvasAlt) и анимацию слайда.
LGFX_Sprite cardSprite;
bool cardSpriteInitialized = false;
bool cardSpriteReady = false;

bool ensureCardSprite() {
    if (cardSpriteInitialized) {
        return cardSpriteReady;
    }
    cardSpriteInitialized = true;
    cardSprite.setColorDepth(16);
    cardSprite.setPsram(true);
    cardSpriteReady = cardSprite.createSprite(UI_SCREEN_W, CARD_H) != nullptr;
    if (!cardSpriteReady) {
        cardSprite.deleteSprite();
    }
    return cardSpriteReady;
}

// Полоса внутренней DMA-памяти для компоновки кадров слайда.
alignas(4) uint16_t slideChunk[UI_SCREEN_W * SLIDE_CHUNK_ROWS];
LGFX_Sprite slideView;
bool slideViewReady = false;

bool slideActive = false;
int8_t slideDir = 1;
uint32_t slideStartAt = 0;
uint8_t slideFrames = 0;
LGFX_Sprite* slideIncoming = nullptr;
LGFX_Sprite* slideOutgoing = nullptr;

void swapCanvases() {
    if (!altReady || frontSprite == nullptr) {
        return;
    }
    LGFX_Sprite* tmp = drawSprite;
    drawSprite = frontSprite;
    frontSprite = tmp;
}

bool ensureCanvas() {
    if (canvasInitialized) {
        return canvasReady;
    }
    canvasInitialized = true;
    canvas.setColorDepth(16);
    canvas.setPsram(true);
    canvasReady = canvas.createSprite(UI_SCREEN_W, UI_SCREEN_H) != nullptr;
    if (!canvasReady) {
        canvas.deleteSprite();
        canvas.setPsram(false);
        canvasReady = canvas.createSprite(UI_SCREEN_W, UI_SCREEN_H) != nullptr;
    }
    if (canvasReady) {
        // Второй буфер нужен только для плавного перехода, он только в PSRAM.
        canvasAlt.setColorDepth(16);
        canvasAlt.setPsram(true);
        altReady = canvasAlt.createSprite(UI_SCREEN_W, UI_SCREEN_H) != nullptr;
        if (!altReady) {
            canvasAlt.deleteSprite();
        } else {
            slideView.setColorDepth(16);
            slideView.setBuffer(slideChunk, UI_SCREEN_W, SLIDE_CHUNK_ROWS, 16);
            slideViewReady = true;
        }
        drawSprite = &canvas;
        frontSprite = altReady ? &canvasAlt : nullptr;
    }
    return canvasReady;
}

void useBody(lgfx::LovyanGFX* gfx, uint16_t color) {
    gfx->setFont(bodyFont());
    gfx->setTextColor(color);
    gfx->setTextDatum(lgfx::textdatum_t::top_left);
}

void useFont(lgfx::LovyanGFX* gfx, const lgfx::IFont* font, uint16_t color) {
    gfx->setFont(font);
    gfx->setTextColor(color);
    gfx->setTextDatum(lgfx::textdatum_t::top_left);
}

String clipText(lgfx::LovyanGFX* gfx, const String& text, int maxWidth) {
    if (text.length() == 0 || gfx->textWidth(text.c_str()) <= maxWidth) {
        return text;
    }
    String cut = text;
    while (cut.length() > 0 &&
           gfx->textWidth((cut + "...").c_str()) > maxWidth) {
        int pos = cut.length() - 1;
        while (pos > 0 && ((uint8_t)cut[pos] & 0xC0) == 0x80) {
            --pos;
        }
        cut.remove(pos);
    }
    return cut + "...";
}

String formatAge(uint32_t nowMs, uint32_t stampMs) {
    if (stampMs == 0) {
        return "—";
    }
    const uint32_t ageMs = nowMs - stampMs;
    const uint32_t age = ageMs / 1000;
    char buf[24];
    if (ageMs <= 5000) {
        snprintf(buf, sizeof(buf), "сейчас");
    } else if (age < 60) {
        snprintf(buf, sizeof(buf), "%lu с", (unsigned long)age);
    } else if (age < 3600) {
        snprintf(buf, sizeof(buf), "%lu мин", (unsigned long)(age / 60));
    } else {
        snprintf(buf, sizeof(buf), "%lu ч", (unsigned long)(age / 3600));
    }
    return String(buf);
}

String formatDuration(float seconds) {
    if (seconds < 0.0f) {
        return String("—");
    }
    uint32_t total = (uint32_t)seconds;
    char buf[24];
    if (total < 60) {
        snprintf(buf, sizeof(buf), "%lus", (unsigned long)total);
    } else if (total < 3600) {
        snprintf(buf, sizeof(buf), "%lum %02lus",
                 (unsigned long)(total / 60), (unsigned long)(total % 60));
    } else {
        snprintf(buf, sizeof(buf), "%luh %02lum",
                 (unsigned long)(total / 3600),
                 (unsigned long)((total % 3600) / 60));
    }
    return String(buf);
}

String formatTokens(uint32_t tokens) {
    char buf[24];
    if (tokens >= 1000000UL) {
        snprintf(buf, sizeof(buf), "%.1fM tok", tokens / 1000000.0);
    } else if (tokens >= 1000UL) {
        snprintf(buf, sizeof(buf), "%.1fk tok", tokens / 1000.0);
    } else {
        snprintf(buf, sizeof(buf), "%lu tok", (unsigned long)tokens);
    }
    return String(buf);
}

uint16_t statusColor(const SessionInfo& session) {
    // Цветовая схема:
    //   NEEDS (ждёт пользователя) — оранжевый;
    //   активные Act  — голубой;
    //   активные Plan — жёлтый;
    //   завершённые/остановленные (DONE/IDLE/STOP) — зелёный;
    //   ошибка/отмена (ERROR/CANCEL) — красный.
    if (session.needs) {
        return COLOR_NEEDS;
    }
    if (session.active) {
        if (session.mode == "plan") {
            return COLOR_PLAN;
        }
        return COLOR_ACT;
    }
    if (session.status == "failed" || session.status == "cancelled") {
        return COLOR_ERROR;
    }
    return COLOR_DONE;
}

const char* statusBadge(const SessionInfo& session) {
    if (session.needs) {
        return "NEEDS";
    }
    if (session.active) {
        return session.live ? "LIVE" : "STALE";
    }
    if (session.status == "failed") {
        return "ERROR";
    }
    if (session.status == "cancelled") {
        return "CANCEL";
    }
    if (session.status == "idle") {
        return "IDLE";
    }
    if (session.status == "completed") {
        return "DONE";
    }
    return "STOP";
}

const char* modeBadge(const SessionInfo& session) {
    if (session.mode == "plan") {
        return "PLAN";
    }
    if (session.mode == "act") {
        return "ACT";
    }
    return "";
}

uint16_t modeColor(const SessionInfo& session) {
    if (session.active) {
        return statusColor(session);
    }
    return COLOR_MUTED;
}

void drawCentered(lgfx::LovyanGFX* gfx, const String& text, int y,
                  uint16_t color, const lgfx::IFont* font = nullptr) {
    if (font != nullptr) {
        useFont(gfx, font, color);
    } else {
        useBody(gfx, color);
    }
    // Archangelsk шире Unifont: длинную строку обрезаем по ширине экрана,
    // иначе центрирование уводит её за край.
    const String clipped = clipText(gfx, text, UI_SCREEN_W - 24);
    int x = (UI_SCREEN_W - gfx->textWidth(clipped.c_str())) / 2;
    gfx->drawString(clipped.c_str(), x, y);
}

// Монохромная Wi-Fi иконка 24x16 (MSB-first), цвет задаётся при отрисовке.
const uint8_t WIFI_ICON[] = {
    0x00, 0x7E, 0x00, 0x03, 0xFF, 0xC0, 0x0F, 0x00,
    0xF0, 0x1C, 0x00, 0x38, 0x70, 0x00, 0x0E, 0x60,
    0xFF, 0x06, 0x03, 0xC3, 0xC0, 0x07, 0x00, 0xE0,
    0x0C, 0x00, 0x30, 0x00, 0x3C, 0x00, 0x00, 0xFF,
    0x00, 0x00, 0xC3, 0x00, 0x00, 0x18, 0x00, 0x00,
    0x18, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00,
};
constexpr int WIFI_ICON_W = 24;
constexpr int WIFI_ICON_H = 16;

// Wi-Fi в правом верхнем углу: статус цветом, уровень сигнала — полосками.
void drawWifiIndicator(lgfx::LovyanGFX* gfx, const WifiUiInfo& wifi) {
    uint16_t color = COLOR_ERROR;
    int bars = 0;
    bool crossed = false;
    switch (wifi.state) {
        case WifiUiState::Connected:
            color = COLOR_DONE;
            if (wifi.rssi < 0) {
                if (wifi.rssi >= -60) {
                    bars = 4;
                } else if (wifi.rssi >= -70) {
                    bars = 3;
                } else if (wifi.rssi >= -80) {
                    bars = 2;
                } else {
                    bars = 1;
                }
            }
            break;
        case WifiUiState::Connecting:
            color = COLOR_STALE;
            break;
        case WifiUiState::Failed:
            color = COLOR_ERROR;
            break;
        default:
            // Не настроено: красная перечёркнутая иконка.
            color = COLOR_ERROR;
            crossed = true;
            break;
    }

    constexpr int ICON_X = UI_SCREEN_W - 38;
    constexpr int ICON_Y = 12;
    constexpr int BARS_X = ICON_X - 28;
    constexpr int BARS_BOTTOM = 32;
    if (wifi.state == WifiUiState::Connected) {
        for (int i = 0; i < 4; ++i) {
            const int barHeight = 5 + i * 3;
            gfx->fillRect(
                BARS_X + i * 6, BARS_BOTTOM - barHeight, 4, barHeight,
                i < bars ? COLOR_DONE : COLOR_DONE_BORDER
            );
        }
    }

    gfx->drawBitmap(ICON_X, ICON_Y, WIFI_ICON, WIFI_ICON_W, WIFI_ICON_H, color);
    if (crossed) {
        // Тёмная подложка отделяет красную перечёркивающую линию от иконки.
        gfx->drawLine(ICON_X + 2, ICON_Y + 1, ICON_X + 22, ICON_Y + 15,
                      COLOR_HEADER);
        gfx->drawLine(ICON_X + 3, ICON_Y + 1, ICON_X + 23, ICON_Y + 15,
                      COLOR_HEADER);
        gfx->drawLine(ICON_X + 2, ICON_Y + 1, ICON_X + 22, ICON_Y + 15,
                      color);
        gfx->drawLine(ICON_X + 3, ICON_Y + 1, ICON_X + 23, ICON_Y + 15,
                      color);
    }
}

// Иконка соединения с TCP-сервером Cline Monitor (рядом с уровнем Wi-Fi).
void drawServerIndicator(lgfx::LovyanGFX* gfx, const ServerUiInfo& server) {
    uint16_t color = COLOR_ERROR;
    bool crossed = false;
    switch (server.state) {
        case ServerUiState::Connected:
            color = COLOR_DONE;
            break;
        case ServerUiState::Connecting:
            color = COLOR_STALE;
            break;
        case ServerUiState::Failed:
            color = COLOR_ERROR;
            break;
        default:
            color = COLOR_ERROR;
            crossed = true;
            break;
    }

    constexpr int X = UI_SCREEN_W - 94;
    constexpr int Y = 12;
    constexpr int W = 20;
    constexpr int H = 16;
    gfx->drawRoundRect(X, Y, W, H, 3, color);
    gfx->drawFastHLine(X + 2, Y + 8, W - 4, color);
    gfx->fillCircle(X + 5, Y + 4, 1, color);
    gfx->fillCircle(X + 5, Y + 12, 1, color);
    gfx->drawFastHLine(X + 8, Y + 4, 7, color);
    gfx->drawFastHLine(X + 8, Y + 12, 7, color);
    if (crossed) {
        gfx->drawLine(X + 1, Y + 2, X + W - 2, Y + H - 2, COLOR_HEADER);
        gfx->drawLine(X + 2, Y + 2, X + W - 1, Y + H - 2, COLOR_HEADER);
        gfx->drawLine(X + 1, Y + 2, X + W - 2, Y + H - 2, color);
        gfx->drawLine(X + 2, Y + 2, X + W - 1, Y + H - 2, color);
    }
}

void drawCard(lgfx::LovyanGFX* gfx, const SessionInfo& session, int y,
              uint32_t nowMs, uint32_t dismissAt, const UiConfig& cfg) {
    const uint16_t accent = statusColor(session);
    uint16_t cardBackground = COLOR_CARD;
    uint16_t cardBorder = COLOR_BORDER;
    uint16_t backgroundHi = cardBackground;
    uint16_t borderHi = cardBorder;
    if (session.needs) {
        cardBackground = COLOR_NEEDS_BG;
        cardBorder = COLOR_NEEDS_BORDER;
        backgroundHi = COLOR_NEEDS_BG_HI;
        borderHi = COLOR_NEEDS_BORDER_HI;
    } else if (!session.active) {
        if (session.status == "failed" || session.status == "cancelled") {
            cardBackground = COLOR_ERROR_BG;
            cardBorder = COLOR_ERROR_BORDER;
            backgroundHi = COLOR_ERROR_BG_HI;
            borderHi = COLOR_ERROR_BORDER_HI;
        } else {
            // Завершённые/остановленные задачи — с зелёным оттенком фона.
            cardBackground = COLOR_DONE_BG;
            cardBorder = COLOR_DONE_BORDER;
            backgroundHi = COLOR_DONE_BG_HI;
            borderHi = COLOR_DONE_BORDER_HI;
        }
    }
    // Плавная пульсация фона и рамки; nowMs == 0 — принудительно статичный кадр.
    const CardPulse pulse = nowMs != 0
        ? cardPulseState(session, nowMs, dismissAt, cfg)
        : CardPulse();
    if (pulse.amplitude > 0) {
        const uint32_t level =
            (uint32_t)uiPulseLevel(pulse.clockMs, pulse.periodMs) *
            pulse.amplitude / 255;
        cardBackground = blend565(cardBackground, backgroundHi, (uint8_t)level);
        cardBorder = blend565(cardBorder, borderHi, (uint8_t)level);
    }
    gfx->fillRoundRect(CARD_X, y, CARD_W, CARD_H, 8, cardBackground);
    gfx->drawRoundRect(CARD_X, y, CARD_W, CARD_H, 8, cardBorder);
    gfx->fillRoundRect(CARD_X + 2, y + 8, 5, CARD_H - 16, 2, accent);

    constexpr int LEFT = CARD_X + 16;
    constexpr int RIGHT = CARD_X + CARD_W - 14;
    constexpr int INNER_W = RIGHT - LEFT;

    // Строка 1: заголовок и бейдж статуса справа.
    const String badge = statusBadge(session);
    useBody(gfx, accent);
    const int badgeW = gfx->textWidth(badge.c_str());
    const int badgeX = RIGHT - badgeW;
    gfx->drawString(badge.c_str(), badgeX, y + 4);

    useBody(gfx, COLOR_TEXT);
    gfx->drawString(
        clipText(gfx, session.title, badgeX - 6 - LEFT).c_str(),
        LEFT, y + 4
    );

    // Строка 2: рабочая папка слева, модель справа.
    useBody(gfx, COLOR_MUTED);
    if (session.model.length() > 0) {
        const String model = clipText(gfx, session.model, 124);
        const int modelW = gfx->textWidth(model.c_str());
        gfx->drawString(model.c_str(), RIGHT - modelW, y + 22);
        gfx->drawString(
            clipText(gfx, session.workspace, INNER_W - modelW - 10).c_str(),
            LEFT, y + 22
        );
    } else {
        gfx->drawString(
            clipText(gfx, session.workspace, INNER_W).c_str(), LEFT, y + 22
        );
    }

    // Строка 3: PID, режим PLAN/ACT и токены.
    char meta[64];
    snprintf(meta, sizeof(meta), "PID %ld", (long)session.pid);
    useBody(gfx, COLOR_MUTED);
    gfx->drawString(meta, LEFT, y + 40);
    const int pidW = gfx->textWidth(meta);

    const String tokens = formatTokens(session.tokens);
    const int tokensW = gfx->textWidth(tokens.c_str());
    gfx->drawString(tokens.c_str(), RIGHT - tokensW, y + 40);

    const char* mode = modeBadge(session);
    if (mode[0] != '\0') {
        const int modeW = gfx->textWidth(mode);
        // Режим — после PID, но не поверх токенов.
        if (LEFT + pidW + 10 + modeW <= RIGHT - tokensW - 8) {
            useBody(gfx, modeColor(session));
            gfx->drawString(mode, LEFT + pidW + 10, y + 40);
        }
    }

    // Строка 4: время запроса, ожидание пользователя или причина остановки.
    const String durationText = formatDuration(session.durationSec);
    useBody(gfx, accent);
    if (session.needs) {
        String summary = session.needsText;
        if (summary.length() == 0) {
            summary = "ждёт подтверждения";
            if (session.durationSec >= 0.0f) {
                summary += " · " + durationText;
            }
        }
        gfx->drawString(clipText(gfx, summary, INNER_W).c_str(), LEFT, y + 58);
    } else if (session.active) {
        gfx->drawString(durationText.c_str(), LEFT, y + 58);
    } else {
        String reason = session.reason.length() > 0
            ? session.reason
            : "остановлена";
        // Остановленная/завершённая карточка: зафиксированное время
        // последнего запроса + причина остановки.
        String summary = reason;
        if (session.durationSec >= 0.0f) {
            summary = durationText + " · " + reason;
        }
        gfx->drawString(
            clipText(gfx, summary, INNER_W).c_str(), LEFT, y + 58
        );
    }
}

}  // namespace

namespace {

// Последняя папка пути — папка проекта: "C:\work\demo" -> "demo".
String projectFolder(const String& path) {
    String text = path;
    text.trim();
    while (text.length() > 0 &&
           (text.endsWith("/") || text.endsWith("\\"))) {
        text.remove(text.length() - 1);
    }
    int slash = text.lastIndexOf('/');
    const int backslash = text.lastIndexOf('\\');
    if (backslash > slash) {
        slash = backslash;
    }
    return slash >= 0 ? text.substring(slash + 1) : text;
}

void readSession(JsonObject item, SessionInfo& session) {
    const char* id = item["session_id"] | "";
    const char* title = item["title"] | "";
    const char* workspace = item["workspace_root"] | "";
    const char* workspaceName = item["workspace_name"] | "";
    const char* model = item["model"] | "";
    const char* mode = item["action_mode"] | "";
    const char* reason = item["stop_reason_text"] | "";
    const char* status = item["effective_status"] | "";
    if (status[0] == '\0') {
        status = item["status"] | "";
    }
    session.sessionId = id;
    session.title = title;
    // В карточке — только папка проекта; старый сервер шлёт полный путь
    // в workspace_root, поэтому имя папки извлекается на устройстве.
    session.workspace = workspaceName[0] != '\0'
        ? String(workspaceName)
        : projectFolder(String(workspace));
    session.model = model;
    session.mode = mode;
    session.reason = reason;
    session.status = status;
    session.live = item["is_live"].as<bool>();
    // NEEDS: агент ждёт действия пользователя. Сервер может прислать явный
    // флаг needs_user/needs_text либо статус needs_user/needs_attention/waiting.
    session.needs = item["needs_user"] | false;
    const char* needsText = item["needs_text"] | "";
    if (needsText[0] == '\0') {
        needsText = item["waiting_text"] | "";
    }
    session.needsText = needsText;
    if (!session.needs) {
        if (!strcmp(status, "needs_user") || !strcmp(status, "needs_attention") ||
            !strcmp(status, "waiting")) {
            session.needs = true;
        }
    }
    session.needsSince = 0;
    session.pid = item["pid"].as<int32_t>();
    float requestDuration = item["request_duration_seconds"] | -1.0f;
    if (requestDuration < 0.0f) {
        // Совместимость со старым сервером без request_duration_seconds.
        requestDuration = item["duration_seconds"] | -1.0f;
    }
    session.durationSec = requestDuration;
    session.tokens = item["total_tokens"].as<uint32_t>();
}

uint8_t readSessions(JsonArray array, SessionInfo* destination,
                     uint8_t capacity) {
    if (array.isNull()) {
        return 0;
    }
    uint8_t count = 0;
    for (JsonObject item : array) {
        if (count >= capacity) {
            break;
        }
        readSession(item, destination[count]);
        if (destination[count].sessionId.length() > 0) {
            ++count;
        }
    }
    return count;
}

void readGoMeter(JsonObject meters, const char* key, GoMeterInfo& meter) {
    meter = GoMeterInfo();
    if (meters.isNull()) {
        return;
    }
    JsonObject item = meters[key].as<JsonObject>();
    if (item.isNull()) {
        return;
    }
    meter.present = true;
    meter.percent = item["percent"] | 0;
    if (meter.percent > 100) {
        meter.percent = 100;
    }
    meter.status = item["status"] | "";
    meter.resetsLabel = item["resets_label"] | "";
    meter.resetsInSec = item["resets_in_seconds"] | (uint32_t)0;
    meter.usedUsd = item["used_usd"] | 0.0f;
    meter.limitUsd = item["limit_usd"] | 0.0f;
}

void readGo(JsonObject source, GoStatsInfo& out) {
    out = GoStatsInfo();
    out.available = source["available"] | false;
    out.plan = source["plan"] | "";
    out.subscriptionLabel = source["subscription_ends_label"] | "";
    out.cancelAtPeriodEnd = source["cancel_at_period_end"] | false;
    out.error = source["error"] | "";
    JsonVariant forecast = source["forecast_percent"];
    if (!forecast.isNull()) {
        out.hasForecast = true;
        out.forecastPercent = forecast.as<float>();
    }
    JsonObject meters = source["meters"].as<JsonObject>();
    if (!meters.isNull()) {
        readGoMeter(meters, "five_hour", out.meters[0]);
        readGoMeter(meters, "week", out.meters[1]);
        readGoMeter(meters, "month", out.meters[2]);
    }
    JsonArray models = source["models"].as<JsonArray>();
    if (!models.isNull()) {
        for (JsonObject item : models) {
            if (out.modelCount >= UI_MAX_GO_MODELS) {
                break;
            }
            GoModelInfo& model = out.models[out.modelCount];
            model = GoModelInfo();
            model.id = item["id"] | "";
            model.name = item["name"] | "";
            if (model.name.isEmpty()) {
                model.name = model.id;
            }
            model.requests = item["requests"] | (uint32_t)0;
            model.costUsd = item["cost_usd"] | 0.0f;
            model.sharePercent = item["share_percent"] | 0.0f;
            if (model.name.length() > 0) {
                ++out.modelCount;
            }
        }
    }
}

void clearGitCommit(GitCommitInfo& commit) {
    commit.hash = "";
    commit.subject = "";
    commit.day = "";
    commit.branch = "";
    commit.lane = 0;
    commit.color = -1;
    commit.flags = 0;
    commit.segCount = 0;
}

void clearGitRepo(GitRepoInfo& repo) {
    repo.name = "";
    repo.error = "";
    repo.total = 0;
    repo.shown = 0;
    repo.laneCount = 1;
    for (uint8_t i = 0; i < repo.rowCount; ++i) {
        clearGitCommit(repo.rows[i]);
    }
    repo.rowCount = 0;
}

// Добавляет сегмент графа строки с ограничением координат и цвета.
// Координаты X — в полу-дорожках (lane * 2), Y: 0 верх, 1 центр, 2 низ.
void appendGitSegment(GitCommitInfo& commit, int xa, int ya, int xb, int yb,
                      int color) {
    if (commit.segCount >= UI_MAX_GIT_SEGMENTS) {
        return;
    }
    const int maxHalf = (UI_MAX_GIT_LANES - 1) * 2;
    if (xa < 0) xa = 0;
    if (xa > maxHalf) xa = maxHalf;
    if (xb < 0) xb = 0;
    if (xb > maxHalf) xb = maxHalf;
    GitSegmentInfo& seg = commit.segs[commit.segCount++];
    seg.xa = (uint8_t)xa;
    seg.ya = (uint8_t)(ya == 0 ? 0 : 1);
    seg.xb = (uint8_t)xb;
    seg.yb = (uint8_t)(yb >= 2 ? 2 : 1);
    if (color < -1) color = -1;
    if (color > 9) color = 9;
    seg.color = (int8_t)color;
}

// Сегменты графа строки (поле "g"). Основной формат сервера — плоский поток
// пятёрок [xa, ya, xb, yb, color]; вложенные массивы (прежний формат)
// тоже принимаем, чтобы линии графа не терялись при рассинхроне версий.
void readGitSegments(JsonArray graph, GitCommitInfo& commit) {
    commit.segCount = 0;
    if (graph.isNull() || graph.size() < 5) {
        return;
    }
    if (graph[0].is<JsonArray>()) {
        for (JsonArray seg : graph) {
            if (seg.size() < 5) {
                continue;
            }
            appendGitSegment(commit, seg[0] | 0, seg[1] | 0, seg[2] | 0,
                             seg[3] | 0, seg[4] | -1);
        }
        return;
    }
    const size_t count = graph.size() / 5;
    for (size_t i = 0; i < count; ++i) {
        const size_t base = i * 5;
        appendGitSegment(commit, graph[base] | 0, graph[base + 1] | 0,
                         graph[base + 2] | 0, graph[base + 3] | 0,
                         graph[base + 4] | -1);
    }
}

void readGitCommit(JsonObject item, GitCommitInfo& commit) {
    // Очистка на месте: временный GitCommitInfo тоже не создаём.
    commit.hash = item["h"] | "";
    commit.subject = item["s"] | "";
    commit.day = item["d"] | "";
    commit.branch = item["b"] | "";
    int lane = item["l"] | 0;
    if (lane < 0) {
        lane = 0;
    }
    if (lane >= UI_MAX_GIT_LANES) {
        lane = UI_MAX_GIT_LANES - 1;
    }
    commit.lane = (uint8_t)lane;
    commit.color = (int8_t)(item["c"] | -1);
    commit.flags = (uint8_t)(item["f"] | 0);
    readGitSegments(item["g"].as<JsonArray>(), commit);
}

void clearGitInfo(GitInfo& git) {
    for (uint8_t i = 0; i < git.repoCount; ++i) {
        clearGitRepo(git.repos[i]);
    }
    git.repoCount = 0;
}

void readGit(JsonObject source, GitInfo& out) {
    // Очищаем прежние данные на месте: GitInfo занимает ~10 КБ, поэтому
    // присваивание out = GitInfo() переполнило бы стек задачи (8 КБ).
    clearGitInfo(out);
    JsonArray repos = source["repos"].as<JsonArray>();
    if (repos.isNull()) {
        return;
    }
    for (JsonObject repoJson : repos) {
        if (out.repoCount >= UI_MAX_GIT_REPOS) {
            break;
        }
        GitRepoInfo& repo = out.repos[out.repoCount];
        const uint8_t staleRows = repo.rowCount;
        repo.name = repoJson["name"] | "";
        if (repo.name.isEmpty()) {
            repo.name = String("repo ") + String((unsigned)(out.repoCount + 1));
        }
        repo.error = repoJson["error"] | "";
        repo.total = repoJson["total"] | (uint32_t)0;
        int lanes = repoJson["lanes"] | 1;
        if (lanes < 1) {
            lanes = 1;
        }
        if (lanes > UI_MAX_GIT_LANES) {
            lanes = UI_MAX_GIT_LANES;
        }
        repo.laneCount = (uint8_t)lanes;
        repo.rowCount = 0;
        JsonArray rows = repoJson["rows"].as<JsonArray>();
        if (!rows.isNull()) {
            for (JsonObject row : rows) {
                if (repo.rowCount >= UI_MAX_GIT_ROWS) {
                    break;
                }
                readGitCommit(row, repo.rows[repo.rowCount]);
                if (repo.rows[repo.rowCount].hash.length() > 0) {
                    ++repo.rowCount;
                }
            }
        }
        for (uint8_t i = repo.rowCount; i < staleRows; ++i) {
            clearGitCommit(repo.rows[i]);
        }
        repo.shown = repo.rowCount;
        ++out.repoCount;
    }
}

uint32_t clampU32(uint32_t value, uint32_t low, uint32_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

uint8_t clampPercent(int value) {
    if (value < 0) {
        return 0;
    }
    if (value > 100) {
        return 100;
    }
    return (uint8_t)value;
}

bool parseHexColor(const char* text, uint32_t& out) {
    if (text == nullptr) {
        return false;
    }
    if (text[0] == '#') {
        ++text;
    }
    if (strlen(text) != 6) {
        return false;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < 6; ++i) {
        const char c = text[i];
        uint32_t digit;
        if (c >= '0' && c <= '9') {
            digit = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            digit = (uint32_t)(c - 'A' + 10);
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    out = value;
    return true;
}

}  // namespace

bool parseSnapshot(const String& line, IncomingSnapshot& out,
                   const UiConfig& baseUi) {
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, line);
    if (error) {
        return false;
    }

    out.count = doc["count"].as<uint32_t>();
    out.liveCount = doc["live_count"].as<uint32_t>();
    out.port = doc["port"].as<uint32_t>();
    out.activeCount = readSessions(
        doc["sessions"].as<JsonArray>(), out.active, UI_MAX_INCOMING
    );
    out.recentCount = readSessions(
        doc["recent"].as<JsonArray>(), out.recent, UI_MAX_RECENT
    );
    out.supersededCount = 0;
    JsonArray superseded = doc["superseded"].as<JsonArray>();
    for (JsonVariant item : superseded) {
        if (out.supersededCount >= UI_MAX_SUPERSEDED) {
            break;
        }
        const char* id = item | "";
        if (id[0] != 0) {
            out.superseded[out.supersededCount++] = id;
        }
    }
    out.hasGo = false;
    out.go = GoStatsInfo();
    JsonObject go = doc["go"].as<JsonObject>();
    if (!go.isNull()) {
        readGo(go, out.go);
        out.hasGo = true;
    }
    // Деревья веток git: отсутствие блока очищает экраны репозиториев.
    // readGit очищает прежние данные на месте (без временного GitInfo).
    out.hasGit = false;
    JsonObject git = doc["git"].as<JsonObject>();
    if (!git.isNull()) {
        readGit(git, out.git);
        out.hasGit = true;
    } else {
        clearGitInfo(out.git);
    }
    // Настройки индикации от сервера: разреженный блок "ui" поверх текущих.
    out.ui = baseUi;
    out.hasUi = false;
    JsonObject ui = doc["ui"].as<JsonObject>();
    if (!ui.isNull()) {
        uiConfigPatchFromObject(ui, out.ui);
        out.hasUi = true;
    }
    return true;
}

namespace {

void copyPayload(SessionInfo& destination, const SessionInfo& source) {
    destination.sessionId = source.sessionId;
    destination.title = source.title;
    destination.workspace = source.workspace;
    destination.model = source.model;
    destination.status = source.status;
    destination.mode = source.mode;
    destination.reason = source.reason;
    destination.needs = source.needs;
    destination.needsText = source.needsText;
    destination.live = source.live;
    destination.pid = source.pid;
    destination.durationSec = source.durationSec;
    destination.tokens = source.tokens;
}

bool isSuperseded(const IncomingSnapshot& incoming, const String& id) {
    for (uint8_t i = 0; i < incoming.supersededCount; ++i) {
        if (incoming.superseded[i] == id) {
            return true;
        }
    }
    return false;
}

int findStateIndex(const MonitorSnapshot& state, const String& id) {
    for (uint8_t i = 0; i < state.sessionCount; ++i) {
        if (state.sessions[i].sessionId == id) {
            return i;
        }
    }
    return -1;
}

int findIncomingIndex(const IncomingSnapshot& incoming,
                      const SessionInfo* list, uint8_t count,
                      const String& id) {
    (void)incoming;
    for (uint8_t i = 0; i < count; ++i) {
        if (list[i].sessionId == id) {
            return i;
        }
    }
    return -1;
}

int oldestInactiveIndex(const MonitorSnapshot& state) {
    int result = -1;
    uint32_t oldest = UINT32_MAX;
    for (uint8_t i = 0; i < state.sessionCount; ++i) {
        const SessionInfo& session = state.sessions[i];
        if (!session.active && session.completedAt < oldest) {
            oldest = session.completedAt;
            result = i;
        }
    }
    return result;
}

// Приоритет групп: NEEDS (ждёт пользователя) → остановленные → активные.
int sessionRank(const SessionInfo& session) {
    if (session.needs) {
        return 0;
    }
    if (!session.active) {
        return 1;
    }
    return 2;
}

bool shouldPrecede(const SessionInfo& left, const SessionInfo& right) {
    const int leftRank = sessionRank(left);
    const int rightRank = sessionRank(right);
    if (leftRank != rightRank) {
        return leftRank < rightRank;
    }
    if (leftRank == 0) {
        // NEEDS: дольше ждущие — выше.
        if (left.needsSince != right.needsSince) {
            if (left.needsSince == 0) {
                return false;
            }
            if (right.needsSince == 0) {
                return true;
            }
            return (int32_t)(left.needsSince - right.needsSince) < 0;
        }
        return left.live && !right.live;
    }
    if (leftRank == 2) {
        return left.live && !right.live;
    }
    return left.completedAt > right.completedAt;
}

}  // namespace

void mergeSnapshot(MonitorSnapshot& state, const IncomingSnapshot& incoming,
                   uint32_t nowMs) {
    // 0. Удаляем сессии, замещённые Reset Chat (сервер прислал superseded).
    uint8_t kept = 0;
    for (uint8_t read = 0; read < state.sessionCount; ++read) {
        if (isSuperseded(incoming, state.sessions[read].sessionId)) {
            continue;
        }
        if (kept != read) {
            state.sessions[kept] = state.sessions[read];
        }
        ++kept;
    }
    state.sessionCount = kept;

    // 1. Обновляем/добавляем активные сессии.
    for (uint8_t i = 0; i < incoming.activeCount; ++i) {
        const SessionInfo& source = incoming.active[i];
        if (isSuperseded(incoming, source.sessionId)) {
            continue;
        }
        int index = findStateIndex(state, source.sessionId);
        if (index < 0) {
            if (state.sessionCount < UI_MAX_SESSIONS) {
                index = state.sessionCount++;
            } else {
                index = oldestInactiveIndex(state);
                if (index < 0) {
                    index = state.sessionCount - 1;
                }
            }
        }
        SessionInfo& destination = state.sessions[index];
        const bool wasNeeds = destination.needs;
        const uint32_t wasNeedsSince = destination.needsSince;
        copyPayload(destination, source);
        destination.active = true;
        destination.seenActive = true;
        destination.completedAt = 0;
        destination.reason = "";
        if (destination.status.length() == 0) {
            destination.status = "running";
        }
#if NEEDS_FROM_IDLE
        if (!destination.needs && destination.status == "idle") {
            destination.needs = true;
        }
#endif
        if (destination.needs) {
            destination.needsSince = wasNeeds ? wasNeedsSince : nowMs;
            if (destination.needsSince == 0) {
                destination.needsSince = nowMs;
            }
        } else {
            destination.needsSince = 0;
        }
    }

    // 2. Обновляем причины и помечаем исчезнувшие активные как завершённые.
    for (uint8_t i = 0; i < state.sessionCount; ++i) {
        SessionInfo& destination = state.sessions[i];
        const int activeIndex = findIncomingIndex(
            incoming, incoming.active, incoming.activeCount,
            destination.sessionId
        );
        const int recentIndex = findIncomingIndex(
            incoming, incoming.recent, incoming.recentCount,
            destination.sessionId
        );

        if (destination.active) {
            if (activeIndex >= 0) {
                continue;
            }
            destination.active = false;
            destination.live = false;
            destination.completedAt = nowMs;
            destination.needs = false;
            destination.needsSince = 0;
            if (recentIndex >= 0) {
                copyPayload(destination, incoming.recent[recentIndex]);
                destination.active = false;
                destination.live = false;
                destination.completedAt = nowMs;
                destination.needs = false;
                destination.needsSince = 0;
            }
            if (destination.status.length() == 0) {
                destination.status = "stopped";
            }
            if (destination.reason.length() == 0) {
                destination.reason = "остановлена";
            }
        } else if (recentIndex >= 0) {
            const uint32_t completedAt = destination.completedAt;
            copyPayload(destination, incoming.recent[recentIndex]);
            destination.active = false;
            destination.live = false;
            destination.needs = false;
            destination.needsSince = 0;
            destination.completedAt = completedAt > 0 ? completedAt : nowMs;
            if (destination.status.length() == 0) {
                destination.status = "stopped";
            }
            if (destination.reason.length() == 0) {
                destination.reason = "остановлена";
            }
        }
    }

    // 3. Удаляем завершённые, которые висят дольше 10 минут.
    uint8_t write = 0;
    for (uint8_t read = 0; read < state.sessionCount; ++read) {
        const SessionInfo& session = state.sessions[read];
        if (!session.active && session.completedAt != 0 &&
            (uint32_t)(nowMs - session.completedAt) >=
                RETAIN_COMPLETED_MS) {
            continue;
        }
        if (write != read) {
            state.sessions[write] = state.sessions[read];
        }
        ++write;
    }
    state.sessionCount = write;

    // 4. Активные сверху, завершённые — по времени остановки.
    for (uint8_t i = 1; i < state.sessionCount; ++i) {
        SessionInfo item = state.sessions[i];
        int j = i - 1;
        while (j >= 0 && shouldPrecede(item, state.sessions[j])) {
            state.sessions[j + 1] = state.sessions[j];
            --j;
        }
        state.sessions[j + 1] = item;
    }

    uint32_t completed = 0;
    for (uint8_t i = 0; i < state.sessionCount; ++i) {
        if (!state.sessions[i].active) {
            ++completed;
        }
    }
    state.completedCount = completed;
    state.count = incoming.count;
    state.liveCount = incoming.liveCount;
    state.port = incoming.port;
    if (incoming.hasGo) {
        state.go = incoming.go;
    }
    // Блок "git" заменяет деревья целиком: снятые в настройках репозитории
    // исчезают вместе с экранами.
    state.git = incoming.git;
    if (incoming.hasUi) {
        state.ui = incoming.ui;
    }
    state.receivedAt = nowMs;
    state.valid = true;
    state.timedOut = false;
}

uint8_t uiPageCount(const MonitorSnapshot& snapshot) {
    if (snapshot.sessionCount == 0) {
        return 1;
    }
    return (snapshot.sessionCount + UI_PAGE_SIZE - 1) / UI_PAGE_SIZE;
}

uint8_t uiScreenCount(const MonitorSnapshot& snapshot) {
    uint8_t count = (uint8_t)(2 + snapshot.git.repoCount);
    const uint8_t limit = (uint8_t)(2 + UI_MAX_GIT_REPOS);
    return count > limit ? limit : count;
}

namespace {

constexpr int GIT_MAX_VISIBLE_ROWS = 8;

// Конец окна строк, начинающегося со start: сколько строк помещается на
// экран по высоте (день-заголовок 22 px, строка коммита 38 px) и не больше
// GIT_MAX_VISIBLE_ROWS. Первая строка окна включается всегда.
uint8_t gitWindowEnd(const GitRepoInfo& repo, uint8_t start) {
    if (start >= repo.rowCount) {
        return repo.rowCount;
    }
    int used = 0;
    int rows = 0;
    uint8_t index = start;
    while (index < repo.rowCount) {
        const GitCommitInfo& row = repo.rows[index];
        const int height = UI_GIT_ROW_H +
            ((row.flags & GIT_FLAG_DAY) ? UI_GIT_DAY_H : 0);
        if (rows > 0 &&
            (used + height > UI_GIT_VIEWPORT_H ||
             rows >= GIT_MAX_VISIBLE_ROWS)) {
            break;
        }
        used += height;
        ++index;
        ++rows;
    }
    return index;
}

uint16_t gitRowHeight(const GitCommitInfo& row) {
    return (uint16_t)(UI_GIT_ROW_H +
                      ((row.flags & GIT_FLAG_DAY) ? UI_GIT_DAY_H : 0));
}

}  // namespace

uint16_t uiGitRowOffset(const GitRepoInfo& repo, uint8_t row) {
    uint16_t offset = 0;
    const uint8_t limit = row < repo.rowCount ? row : repo.rowCount;
    for (uint8_t i = 0; i < limit; ++i) {
        offset = (uint16_t)(offset + gitRowHeight(repo.rows[i]));
    }
    return offset;
}

uint16_t uiGitContentHeight(const GitRepoInfo& repo) {
    return uiGitRowOffset(repo, repo.rowCount);
}

uint16_t uiGitMaxScrollPx(const GitRepoInfo& repo) {
    const uint16_t content = uiGitContentHeight(repo);
    return content > UI_GIT_VIEWPORT_H
        ? (uint16_t)(content - UI_GIT_VIEWPORT_H)
        : 0;
}

uint8_t uiGitTopRow(const GitRepoInfo& repo, uint16_t scrollPx) {
    uint16_t offset = 0;
    for (uint8_t i = 0; i < repo.rowCount; ++i) {
        const uint16_t next =
            (uint16_t)(offset + gitRowHeight(repo.rows[i]));
        if (scrollPx < next) {
            return i;
        }
        offset = next;
    }
    return repo.rowCount > 0 ? (uint8_t)(repo.rowCount - 1) : 0;
}

uint8_t uiGitWindowEnd(const GitRepoInfo& repo, uint8_t start) {
    return gitWindowEnd(repo, start);
}

uint8_t uiGitVisibleEnd(const GitRepoInfo& repo, uint16_t scrollPx) {
    if (repo.rowCount == 0) {
        return 0;
    }
    const uint16_t bottom =
        (uint16_t)(scrollPx + UI_GIT_VIEWPORT_H - 1);
    return (uint8_t)(uiGitTopRow(repo, bottom) + 1);
}

void uiResetSnapshot(MonitorSnapshot& snapshot) {
    snapshot.valid = false;
    snapshot.timedOut = false;
    snapshot.viaWifi = false;
    snapshot.count = 0;
    snapshot.liveCount = 0;
    snapshot.completedCount = 0;
    snapshot.port = 0;
    snapshot.receivedAt = 0;
    snapshot.sessionCount = 0;
    snapshot.go = GoStatsInfo();
    // GitInfo очищаем на месте: временный GitInfo (~10 КБ) не помещается
    // на стек задачи loopTask (8 КБ) и переполняет его.
    clearGitInfo(snapshot.git);
    snapshot.ui = UiConfig();
}

bool uiCanvasActive() {
    ensureCanvas();
    return canvasReady;
}

bool uiFontsActive() {
    return ensureFonts();
}

void drawHeaderTitle(lgfx::LovyanGFX* gfx) {
    // Archangelsk 26 px: прописные занимают 7+5..7+21, baseline 28.
    useFont(gfx, titleFont(), COLOR_ACCENT);
    const int clineWidth = gfx->textWidth("CLINE");
    gfx->drawString("CLINE", 12, 7);
    // Тело 18 px — baseline на той же линии: 13 + 15 = 28.
    useBody(gfx, COLOR_MUTED);
    gfx->drawString("monitor", 12 + clineWidth + 4, 13);
}

namespace {

void drawTopBar(lgfx::LovyanGFX* gfx, const WifiUiInfo& wifi,
                const ServerUiInfo& server) {
    gfx->fillRect(0, 0, UI_SCREEN_W, 40, COLOR_HEADER);
    drawHeaderTitle(gfx);
    drawServerIndicator(gfx, server);
    drawWifiIndicator(gfx, wifi);
}

void drawFooter(lgfx::LovyanGFX* gfx, const MonitorSnapshot& snapshot,
                uint16_t page, uint8_t pages, uint8_t screen, uint32_t nowMs) {
    const bool fresh = snapshot.valid &&
        (nowMs - snapshot.receivedAt < LINK_TIMEOUT_MS);
    const bool stale = snapshot.valid && !fresh;
    useBody(gfx, stale ? COLOR_ERROR : COLOR_MUTED);
    const String ageText = snapshot.valid
        ? "обновлено " + formatAge(nowMs, snapshot.receivedAt)
        : "нет данных";
    gfx->drawString(ageText.c_str(), 12, FOOTER_Y);

    useBody(gfx, COLOR_MUTED);
    const uint8_t screens = uiScreenCount(snapshot);
    const String screenText =
        "экран " + String(screen + 1) + "/" + String(screens);
    const int screenW = gfx->textWidth(screenText.c_str());
    gfx->drawString(screenText.c_str(), UI_SCREEN_W - 12 - screenW, FOOTER_Y);
    if (screen == 0 && pages > 1) {
        gfx->drawString("тап", 12, FOOTER_Y + FOOTER_LINE_H);
        const String pageText = "стр. " + String(page + 1) + "/" +
                                String(pages);
        const int pageW = gfx->textWidth(pageText.c_str());
        gfx->drawString(pageText.c_str(), UI_SCREEN_W - 12 - pageW,
                        FOOTER_Y + FOOTER_LINE_H);
    } else if (screen >= 2 && screen - 2 < snapshot.git.repoCount) {
        const GitRepoInfo& repo = snapshot.git.repos[screen - 2];
        const uint8_t top = uiGitTopRow(repo, page);
        const uint8_t end = uiGitVisibleEnd(repo, page);
        gfx->drawString("свайп", 12, FOOTER_Y + FOOTER_LINE_H);
        if (repo.rowCount > 0) {
            const String pageText = String((unsigned)(top + 1)) + "-" +
                                    String((unsigned)end) + " из " +
                                    String((unsigned long)repo.rowCount);
            const int pageW = gfx->textWidth(pageText.c_str());
            gfx->drawString(pageText.c_str(), UI_SCREEN_W - 12 - pageW,
                            FOOTER_Y + FOOTER_LINE_H);
        }
    } else {
        gfx->drawString("свайп", 12, FOOTER_Y + FOOTER_LINE_H);
    }
}

String formatUsd(float value) {
    char buf[20];
    if (value >= 1000.0f) {
        snprintf(buf, sizeof(buf), "$%.0f", value);
    } else if (value >= 1.0f) {
        snprintf(buf, sizeof(buf), "$%.2f", value);
    } else if (value >= 0.001f) {
        snprintf(buf, sizeof(buf), "$%.3f", value);
    } else {
        snprintf(buf, sizeof(buf), "$0");
    }
    return String(buf);
}

uint16_t goMeterColor(const GoMeterInfo& meter) {
    if (!meter.present) {
        return COLOR_MUTED;
    }
    if (meter.status == "rate-limited" || meter.percent >= 100) {
        return COLOR_ERROR;
    }
    if (meter.percent >= 80) {
        return COLOR_STALE;
    }
    return COLOR_DONE;
}

void drawGoScreen(lgfx::LovyanGFX* gfx, const MonitorSnapshot& snapshot,
                  uint32_t nowMs) {
    const GoStatsInfo& go = snapshot.go;
    if (!go.available) {
        drawCentered(gfx, "OPENCODE GO", 165, COLOR_ACCENT, titleFont());
        drawCentered(gfx, "Нет данных статистики", 205, COLOR_TEXT,
                     titleFont());
        String message = go.error;
        if (message.isEmpty()) {
            message = "Укажите API key в настройках ПК";
        }
        drawCentered(gfx, clipText(gfx, message, UI_SCREEN_W - 24), 246,
                     COLOR_MUTED);
        drawCentered(gfx, "свайп вправо — сессии", 286, COLOR_ACCENT);
        return;
    }

    // Title + plan ------------------------------------------------------
    useFont(gfx, titleFont(), COLOR_ACCENT);
    gfx->drawString("OPENCODE GO", 12, 44);
    String plan = go.plan;
    if (plan.isEmpty()) {
        plan = "Go";
    }
    useBody(gfx, COLOR_TEXT);
    const int planW = gfx->textWidth(plan.c_str());
    gfx->drawString(plan.c_str(), UI_SCREEN_W - 12 - planW, 50);

    // Subscription and forecast ----------------------------------------
    useBody(gfx, COLOR_MUTED);
    String subscription = go.subscriptionLabel.isEmpty()
        ? String("подписка —")
        : (String("до ") + go.subscriptionLabel);
    if (go.cancelAtPeriodEnd) {
        subscription += " · отмена";
    }
    if (go.hasForecast) {
        char forecastBuf[40];
        snprintf(forecastBuf, sizeof(forecastBuf), "прогноз %.1f%%",
                 go.forecastPercent);
        useBody(gfx, go.forecastPercent >= 100.0f ? COLOR_ERROR : COLOR_ACCENT);
        const int forecastW = gfx->textWidth(forecastBuf);
        gfx->drawString(forecastBuf, UI_SCREEN_W - 12 - forecastW, 72);
        useBody(gfx, COLOR_MUTED);
        gfx->drawString(
            clipText(gfx, subscription, UI_SCREEN_W - 24 - forecastW - 8).c_str(),
            12, 72
        );
    } else {
        gfx->drawString(
            clipText(gfx, subscription, UI_SCREEN_W - 24).c_str(), 12, 72
        );
    }

    // Section headers ---------------------------------------------------
    useBody(gfx, COLOR_MUTED);
    gfx->drawString("ЛИМИТЫ", 12, 94);

    // Limits cards (на всю ширину экрана, вертикально) ------------------
    const char* meterLabels[3] = {"5 часов", "Неделя", "Месяц"};
    for (uint8_t i = 0; i < 3; ++i) {
        const GoMeterInfo& meter = go.meters[i];
        const int x = 10;
        const int w = UI_SCREEN_W - 20;
        const int y = 112 + (int)i * 58;
        const int h = 54;
        const uint16_t color = goMeterColor(meter);
        gfx->fillRoundRect(x, y, w, h, 8, COLOR_CARD);
        gfx->drawRoundRect(x, y, w, h, 8, COLOR_BORDER);
        gfx->fillRoundRect(x + 2, y + 8, 4, h - 16, 2, color);

        useBody(gfx, COLOR_TEXT);
        gfx->drawString(meterLabels[i], x + 14, y + 5);
        const String percentText = meter.present
            ? (String((unsigned)meter.percent) + "%")
            : String("—");
        useFont(gfx, titleFont(), color);
        const int pctW = gfx->textWidth(percentText.c_str());
        gfx->drawString(percentText.c_str(), x + w - 10 - pctW, y + 4);

        const int barX = x + 14;
        const int barY = y + 26;
        const int barW = w - 24;
        gfx->fillRect(barX, barY, barW, 5, COLOR_DETAILS);
        if (meter.present && meter.percent > 0) {
            int fill = (barW * (int)meter.percent) / 100;
            if (fill < 2) {
                fill = 2;
            }
            if (fill > barW) {
                fill = barW;
            }
            gfx->fillRect(barX, barY, fill, 5, color);
        }
        useBody(gfx, COLOR_MUTED);
        const String reset = meter.present
            ? (String("сброс ") +
               (meter.resetsLabel.isEmpty() ? String("—") : meter.resetsLabel))
            : String("нет данных");
        gfx->drawString(clipText(gfx, reset, w - 26).c_str(), barX, y + 33);
    }

    // Models table (под лимитами) ---------------------------------------
    useBody(gfx, COLOR_MUTED);
    gfx->drawString("МОДЕЛИ", 12, 288);

    // Колонки разнесены под более широкий Archangelsk 18 px:
    // имя (12..117), запросы (…170), стоимость (…245), доля (…308).
    const int nameX = 12;
    const int reqRight = 170;
    const int costRight = 245;
    const int shareRight = UI_SCREEN_W - 12;
    useBody(gfx, COLOR_MUTED);
    gfx->drawString("модель", nameX, 306);
    const String reqHead = "запр.";
    gfx->drawString(reqHead.c_str(),
                    reqRight - gfx->textWidth(reqHead.c_str()), 306);
    const String costHead = "$";
    gfx->drawString(costHead.c_str(),
                    costRight - gfx->textWidth(costHead.c_str()), 306);
    const String shareHead = "доля";
    gfx->drawString(shareHead.c_str(),
                    shareRight - gfx->textWidth(shareHead.c_str()), 306);

    if (go.modelCount == 0) {
        useBody(gfx, COLOR_MUTED);
        gfx->drawString("нет данных", nameX, 326);
        return;
    }
    for (uint8_t i = 0; i < go.modelCount; ++i) {
        const GoModelInfo& model = go.models[i];
        const int y = 324 + (int)i * 18;
        useBody(gfx, COLOR_TEXT);
        gfx->drawString(clipText(gfx, model.name, 105).c_str(), nameX, y);
        useBody(gfx, COLOR_MUTED);
        const String requests = String((unsigned long)model.requests);
        gfx->drawString(requests.c_str(),
                        reqRight - gfx->textWidth(requests.c_str()), y);
        const String cost = formatUsd(model.costUsd);
        gfx->drawString(cost.c_str(),
                        costRight - gfx->textWidth(cost.c_str()), y);
        char shareBuf[16];
        snprintf(shareBuf, sizeof(shareBuf), "%.1f%%", model.sharePercent);
        useBody(gfx, COLOR_ACCENT);
        gfx->drawString(shareBuf, shareRight - gfx->textWidth(shareBuf), y);
    }
    (void)nowMs;
}

namespace {

constexpr int GIT_LANE_STEP = 14;
constexpr int GIT_GRAPH_X = 18;

// Линия графа толщиной 2 px: вертикаль/горизонталь — прямоугольником,
// наклонная — шагами по длинной оси блоками 2x2 (непрерывно, без «лесенок»).
void drawGitLine(lgfx::LovyanGFX* gfx, int x0, int y0, int x1, int y1,
                 uint16_t color) {
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int adx = dx < 0 ? -dx : dx;
    const int ady = dy < 0 ? -dy : dy;
    if (adx == 0) {
        const int top = y0 < y1 ? y0 : y1;
        gfx->fillRect(x0 - 1, top, 2, ady + 1, color);
        return;
    }
    if (ady == 0) {
        const int left = x0 < x1 ? x0 : x1;
        gfx->fillRect(left, y0 - 1, adx + 1, 2, color);
        return;
    }
    const int steps = adx >= ady ? adx : ady;
    for (int i = 0; i <= steps; ++i) {
        const int x = x0 + (dx * i) / steps;
        const int y = y0 + (dy * i) / steps;
        gfx->fillRect(x - 1, y - 1, 2, 2, color);
    }
}

// Продолжения линий сквозь полосу заголовка дня: нижние концы сегментов
// строки (yb == 2).
void gitCarrySegments(const GitCommitInfo& row, uint8_t* xs, int8_t* colors,
                      uint8_t& count) {
    count = 0;
    for (uint8_t s = 0; s < row.segCount; ++s) {
        const GitSegmentInfo& seg = row.segs[s];
        if (seg.yb != 2 || count >= UI_MAX_GIT_SEGMENTS * 2) {
            continue;
        }
        xs[count] = seg.xb;
        colors[count] = seg.color;
        ++count;
    }
}

}  // namespace

// Экран дерева веток git одного репозитория (screen >= 2).
// scrollPx — смещение содержимого списка в пикселях (перетаскивание пальцем).
void drawGitScreen(lgfx::LovyanGFX* gfx, const MonitorSnapshot& snapshot,
                   uint8_t repoIndex, uint16_t scrollPx, uint32_t nowMs) {
    if (repoIndex >= snapshot.git.repoCount) {
        drawCentered(gfx, "GIT", 165, COLOR_ACCENT, titleFont());
        drawCentered(gfx, "Репозиторий не настроен", 205, COLOR_TEXT,
                     titleFont());
        (void)scrollPx;
        (void)nowMs;
        return;
    }
    const GitRepoInfo& repo = snapshot.git.repos[repoIndex];

    useFont(gfx, titleFont(), COLOR_ACCENT);
    gfx->drawString(clipText(gfx, repo.name, UI_SCREEN_W - 24).c_str(), 12, 44);

    if (repo.error.length() > 0) {
        useBody(gfx, COLOR_MUTED);
        gfx->drawString("дерево git недоступно", 12, 72);
        useBody(gfx, COLOR_ERROR);
        String error = repo.error;
        if (error.length() > 140) {
            error = error.substring(0, 139) + "…";
        }
        gfx->drawString(clipText(gfx, error, UI_SCREEN_W - 24).c_str(), 12, 104);
        drawCentered(gfx, "проверьте путь на ПК", 260, COLOR_MUTED);
        (void)scrollPx;
        (void)nowMs;
        return;
    }

    useBody(gfx, COLOR_MUTED);
    String subtitle = "дерево git · 14 дней";
    if (repo.total > 0) {
        subtitle += " · " + String((unsigned)repo.shown) + " из " +
                    String((unsigned long)repo.total);
    }
    gfx->drawString(clipText(gfx, subtitle, UI_SCREEN_W - 24).c_str(), 12, 72);

    if (repo.rowCount == 0) {
        drawCentered(gfx, "За 14 дней коммитов нет", 220, COLOR_TEXT,
                     titleFont());
        (void)scrollPx;
        (void)nowMs;
        return;
    }

    uint16_t scroll = scrollPx;
    const uint16_t maxScroll = uiGitMaxScrollPx(repo);
    if (scroll > maxScroll) {
        scroll = maxScroll;
    }
    const uint8_t start = uiGitTopRow(repo, scroll);

    const int laneStep = GIT_LANE_STEP;
    const int graphX = GIT_GRAPH_X;
    int textX = graphX + (int)repo.laneCount * laneStep + 8;
    if (textX > 120) {
        textX = 120;
    }
    // Продолжение линий предыдущей строки сквозь заголовок дня. Если список
    // прокручен в середину, предыдущая строка не рисовалась — берём её
    // сегменты напрямую.
    uint8_t carryCount = 0;
    uint8_t carryX[UI_MAX_GIT_SEGMENTS * 2] = {0};
    int8_t carryColor[UI_MAX_GIT_SEGMENTS * 2] = {-1};
    if (start > 0) {
        gitCarrySegments(repo.rows[start - 1], carryX, carryColor, carryCount);
    }

    // Строки рисуем только в области списка: при прокрутке крайние строки
    // обрезаются по границам 92..432 и не залезают на шапку и футер.
    gfx->setClipRect(0, UI_GIT_AREA_TOP, UI_SCREEN_W, UI_GIT_VIEWPORT_H);
    int y = UI_GIT_AREA_TOP - (int)(scroll - uiGitRowOffset(repo, start));
    for (uint8_t i = start; i < repo.rowCount; ++i) {
        if (y >= UI_GIT_AREA_BOTTOM) {
            break;
        }
        const GitCommitInfo& row = repo.rows[i];
        if (row.flags & GIT_FLAG_DAY) {
            gfx->fillRect(0, y, UI_SCREEN_W, UI_GIT_DAY_H, COLOR_DAY_HEADER);
            for (uint8_t s = 0; s < carryCount; ++s) {
                const uint16_t c =
                    (carryColor[s] >= 0 && carryColor[s] < 10)
                        ? GIT_PALETTE[(uint8_t)carryColor[s]]
                        : COLOR_GIT_DEFAULT;
                const int x = graphX + ((int)carryX[s] * laneStep) / 2;
                gfx->fillRect(x - 1, y, 2, UI_GIT_DAY_H, c);
            }
            useBody(gfx, COLOR_ACCENT);
            gfx->drawString(
                clipText(gfx, row.day, UI_SCREEN_W - 24).c_str(), 12, y + 2);
            y += UI_GIT_DAY_H;
        }
        if ((i % 2) == 1) {
            gfx->fillRect(0, y, UI_SCREEN_W, UI_GIT_ROW_H, COLOR_DETAILS);
        }
        // Сегменты графа строки: связи с родителями (слияния и ветвления)
        // и продолжения линий сквозь строку.
        gitCarrySegments(row, carryX, carryColor, carryCount);
        for (uint8_t s = 0; s < row.segCount; ++s) {
            const GitSegmentInfo& seg = row.segs[s];
            const uint16_t c = (seg.color >= 0 && seg.color < 10)
                ? GIT_PALETTE[(uint8_t)seg.color]
                : COLOR_GIT_DEFAULT;
            const int xs = graphX + ((int)seg.xa * laneStep) / 2;
            const int xe = graphX + ((int)seg.xb * laneStep) / 2;
            const int ys = y + (seg.ya == 0 ? 0 : UI_GIT_ROW_H / 2);
            const int ye = y + (seg.yb == 2 ? UI_GIT_ROW_H : UI_GIT_ROW_H / 2);
            drawGitLine(gfx, xs, ys, xe, ye, c);
        }
        const uint16_t color = (row.color >= 0 && row.color < 10)
            ? GIT_PALETTE[(uint8_t)row.color]
            : COLOR_GIT_DEFAULT;
        const int cy = y + UI_GIT_ROW_H / 2;
        const int x = graphX + (int)row.lane * laneStep;
        if (row.flags & GIT_FLAG_HEAD) {
            gfx->drawCircle(x, cy, (row.flags & GIT_FLAG_MERGE) ? 8 : 7,
                            COLOR_TEXT);
        }
        if (row.flags & GIT_FLAG_MERGE) {
            gfx->fillTriangle(x, cy - 5, x + 5, cy, x, cy + 5, color);
            gfx->fillTriangle(x, cy - 5, x - 5, cy, x, cy + 5, color);
        } else {
            gfx->fillCircle(x, cy, 4, color);
        }
        useBody(gfx, COLOR_MUTED);
        gfx->drawString(row.hash.c_str(), textX, y + 1);
        if (row.branch.length() > 0) {
            useBody(gfx, COLOR_ACCENT);
            const String label = clipText(gfx, row.branch, 78);
            gfx->drawString(
                label.c_str(),
                UI_SCREEN_W - 12 - gfx->textWidth(label.c_str()), y + 1);
        }
        useBody(gfx, COLOR_TEXT);
        gfx->drawString(
            clipText(gfx, row.subject, UI_SCREEN_W - 12 - textX).c_str(),
            textX, y + 19);
        y += UI_GIT_ROW_H;
    }
    gfx->clearClipRect();
    (void)nowMs;
}

// Полный кадр экрана в gfx (спрайт или дисплей напрямую).
// screen: 0 — карточки сессий, 1 — статистика OpenCode Go, 2.. — git.
void renderScreen(lgfx::LovyanGFX* gfx, const MonitorSnapshot& snapshot,
                  uint16_t page, const WifiUiInfo& wifi,
                  const ServerUiInfo& server, uint32_t nowMs, uint8_t screen,
                  uint32_t dismissAt) {
    gfx->fillScreen(COLOR_BG);

    drawTopBar(gfx, wifi, server);

    const uint8_t pages = uiPageCount(snapshot);
    if (screen == 1) {
        drawGoScreen(gfx, snapshot, nowMs);
        drawFooter(gfx, snapshot, page, pages, screen, nowMs);
        return;
    }
    if (screen >= 2) {
        // page — смещение прокрутки списка строк текущего репозитория (px).
        drawGitScreen(gfx, snapshot, (uint8_t)(screen - 2), page, nowMs);
        drawFooter(gfx, snapshot, page, pages, screen, nowMs);
        return;
    }
    if (page >= pages) {
        page = 0;
    }
    {
        // Counts -------------------------------------------------------
        char countText[16];
        snprintf(countText, sizeof(countText), "%lu",
                 (unsigned long)snapshot.count);
        // Archangelsk 40 px: верх цифр на COUNT_CAP_TOP ниже ячейки, поэтому
        // ячейку поднимаем, чтобы цифры заняли 45..69 (как раньше).
        useFont(gfx, countFont(), COLOR_TEXT);
        gfx->drawString(countText, 14, 45 - COUNT_CAP_TOP);
        // Подписи правее: «88» в 40 px шире прежнего FreeSansBold18.
        useBody(gfx, COLOR_TEXT);
        gfx->drawString("активных", COUNT_TEXT_X, 50);

        String liveText = "живых " + String(snapshot.liveCount);
        if (snapshot.completedCount > 0) {
            liveText += " · завершено " + String(snapshot.completedCount);
        }
        useBody(gfx, COLOR_MUTED);
        gfx->drawString(
            clipText(gfx, liveText, UI_SCREEN_W - COUNT_TEXT_X - 12).c_str(),
            COUNT_TEXT_X, 68);

        // Cards --------------------------------------------------------
        if (snapshot.sessionCount == 0) {
            const char* title = "Ожидание данных";
            const char* subtitle = "Подключение к серверу Cline Monitor";
            if (snapshot.valid) {
                title = "Нет активных сессий";
                subtitle = "Cline не сообщает о запущенных задачах";
            } else if (snapshot.timedOut) {
                title = "Данные устарели";
                subtitle = "Список очищен: нет обновлений от Cline";
            }
            drawCentered(gfx, title, 185, COLOR_TEXT, titleFont());
            drawCentered(gfx, subtitle, 226, COLOR_MUTED);
            drawCentered(gfx, "Cline Monitor по Wi-Fi", 250, COLOR_ACCENT);
        } else {
            const uint8_t first =
                (uint8_t)((uint8_t)page * UI_PAGE_SIZE);
            for (uint8_t slot = 0; slot < UI_PAGE_SIZE; ++slot) {
                const uint8_t index = first + slot;
                if (index >= snapshot.sessionCount) {
                    break;
                }
                drawCard(gfx, snapshot.sessions[index],
                         CARD_Y + slot * (CARD_H + CARD_GAP),
                         nowMs, dismissAt, snapshot.ui);
            }
        }
    }

    drawFooter(gfx, snapshot, page, pages, screen, nowMs);
}

// Компоновка и вывод кадра слайда: xIn — X-координата входящего экрана
// (0 — входящий занимает весь экран, ±W — уходящий занимает весь экран).
void pushSlideFrame(LGFX_SC01Plus& tft, int32_t xIn) {
    const uint16_t* incoming =
        static_cast<const uint16_t*>(slideIncoming->getBuffer());
    const uint16_t* outgoing =
        static_cast<const uint16_t*>(slideOutgoing->getBuffer());
    const uint16_t* leftBuf;
    const uint16_t* rightBuf;
    int32_t leftSrcX;
    int32_t leftW;
    int32_t rightSrcX;
    int32_t rightW;
    if (xIn >= 0) {
        // Входящий экран въезжает справа, уходящий уходит влево.
        leftBuf = outgoing;
        leftSrcX = UI_SCREEN_W - xIn;
        leftW = xIn;
        rightBuf = incoming;
        rightSrcX = 0;
        rightW = UI_SCREEN_W - xIn;
    } else {
        leftBuf = incoming;
        leftSrcX = -xIn;
        leftW = UI_SCREEN_W + xIn;
        rightBuf = outgoing;
        rightSrcX = 0;
        rightW = -xIn;
    }
    for (int32_t y = 0; y < UI_SCREEN_H; y += SLIDE_CHUNK_ROWS) {
        const int32_t rows = (UI_SCREEN_H - y < SLIDE_CHUNK_ROWS)
            ? (UI_SCREEN_H - y) : SLIDE_CHUNK_ROWS;
        // Предыдущий чанк мог ещё читаться DMA — дожидаемся перед записью.
        tft.waitDMA();
        for (int32_t r = 0; r < rows; ++r) {
            uint16_t* dst = slideChunk + r * UI_SCREEN_W;
            const uint16_t* lrow =
                leftBuf + (y + r) * UI_SCREEN_W + leftSrcX;
            const uint16_t* rrow =
                rightBuf + (y + r) * UI_SCREEN_W + rightSrcX;
            if (leftW > 0) {
                memcpy(dst, lrow, (size_t)leftW * sizeof(uint16_t));
            }
            if (rightW > 0) {
                memcpy(dst + leftW, rrow, (size_t)rightW * sizeof(uint16_t));
            }
        }
        slideView.pushSprite(&tft, 0, y);
    }
    tft.waitDMA();
}

}  // namespace

void uiDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
            uint16_t page, const WifiUiInfo& wifi, const ServerUiInfo& server,
            uint32_t nowMs, uint8_t screen, uint32_t dismissAt) {
    const bool spriteReady = ensureCanvas();
    if (!spriteReady) {
        renderScreen(static_cast<lgfx::LovyanGFX*>(&tft), snapshot, page, wifi,
                     server, nowMs, screen, dismissAt);
        return;
    }
    // Буфер, в который рисуем, мог ещё читаться DMA предыдущего пуша.
    tft.waitDMA();
    renderScreen(static_cast<lgfx::LovyanGFX*>(drawSprite), snapshot, page, wifi,
                 server, nowMs, screen, dismissAt);
    drawSprite->pushSprite(&tft, 0, 0);
    swapCanvases();
}

void uiSplash(LGFX_SC01Plus& tft, const char* line1, const char* line2) {
    const bool spriteReady = ensureCanvas();
    lgfx::LovyanGFX* gfx = spriteReady
        ? static_cast<lgfx::LovyanGFX*>(drawSprite)
        : static_cast<lgfx::LovyanGFX*>(&tft);
    if (spriteReady) {
        tft.waitDMA();
    }
    gfx->fillScreen(COLOR_BG);
    gfx->fillRect(0, 0, UI_SCREEN_W, 40, COLOR_HEADER);
    drawHeaderTitle(gfx);
    drawCentered(gfx, line1, 200, COLOR_TEXT, titleFont());
    drawCentered(gfx, line2, 240, COLOR_MUTED);
    if (spriteReady) {
        drawSprite->pushSprite(&tft, 0, 0);
        swapCanvases();
    }
}

bool uiSlideAvailable() {
    return ensureCanvas() && altReady && slideViewReady &&
           frontSprite != nullptr;
}

bool uiSlideActive() {
    return slideActive;
}

bool uiSlideStart(const MonitorSnapshot& snapshot, uint16_t page,
                  const WifiUiInfo& wifi, const ServerUiInfo& server,
                  uint32_t nowMs, uint8_t screen, int8_t dir,
                  uint32_t dismissAt) {
    if (slideActive || !ensureCanvas() || !altReady || !slideViewReady ||
        frontSprite == nullptr) {
        return false;
    }
    // Уходящий кадр уже лежит во frontSprite, целевой рисуем в свободный буфер.
    renderScreen(static_cast<lgfx::LovyanGFX*>(drawSprite), snapshot, page, wifi,
                 server, nowMs, screen, dismissAt);
    slideIncoming = drawSprite;
    slideOutgoing = frontSprite;
    slideDir = dir < 0 ? -1 : 1;
    // Отсчёт стартуем после рендера, чтобы первый кадр не «прыгал».
    slideStartAt = millis();
    slideFrames = 0;
    slideActive = true;
    return true;
}

bool uiSlideStep(LGFX_SC01Plus& tft, uint32_t nowMs) {
    if (!slideActive) {
        return false;
    }
    if (slideIncoming == nullptr || slideOutgoing == nullptr ||
        !slideViewReady) {
        slideActive = false;
        return false;
    }
    const uint32_t elapsed = nowMs - slideStartAt;
    if (elapsed >= SLIDE_MS) {
        // Финальный кадр — целевой экран целиком.
        slideActive = false;
        slideIncoming->pushSprite(&tft, 0, 0);
        swapCanvases();
        slideIncoming = nullptr;
        slideOutgoing = nullptr;
        if (slideFrames > 0) {
            Serial.printf("SLIDE dir=%d frames=%u ms=%lu\n", (int)slideDir,
                          (unsigned)slideFrames, (unsigned long)elapsed);
        }
        return false;
    }
    const float p = (float)elapsed / (float)SLIDE_MS;
    const float inv = 1.0f - p;
    const float eased = 1.0f - inv * inv * inv;  // ease-out cubic
    // xIn — левый край входящего экрана: в начале он полностью за кадром
    // (±W), в конце — ровно на месте (0).
    const int32_t offset = (int32_t)(eased * UI_SCREEN_W + 0.5f);
    const int32_t xIn = slideDir * (UI_SCREEN_W - offset);
    pushSlideFrame(tft, xIn);
    ++slideFrames;
    return true;
}

// ---------------------------------------------------------------------------
// Настройки индикации ("ui") и анимация пульсации карточек.

namespace {

bool readPulseU32(JsonObject pulse, const char* key, uint32_t low,
                  uint32_t high, uint32_t& target) {
    if (pulse[key].isNull()) {
        return false;
    }
    target = clampU32(pulse[key].as<uint32_t>(), low, high);
    return true;
}

bool readPulsePercent(JsonObject pulse, const char* key, uint8_t& target) {
    if (pulse[key].isNull()) {
        return false;
    }
    target = clampPercent(pulse[key].as<int>());
    return true;
}

void formatHexColor(uint32_t value, char* out, size_t size) {
    snprintf(out, size, "#%06lX", (unsigned long)(value & 0xFFFFFFUL));
}

}  // namespace

bool uiConfigPatchFromObject(JsonObject source, UiConfig& cfg) {
    if (source.isNull()) {
        return false;
    }
    bool touched = false;
    JsonObject led = source["led"].as<JsonObject>();
    if (!led.isNull()) {
        touched = true;
        if (!led["enabled"].isNull()) {
            cfg.ledEnabled = led["enabled"].as<bool>();
        }
        if (!led["brightness"].isNull()) {
            const uint32_t value =
                clampU32(led["brightness"].as<uint32_t>(), 1, 255);
            cfg.ledBrightness = (uint8_t)value;
        }
        if (!led["mode"].isNull()) {
            const String mode = led["mode"] | "";
            if (mode == "status" || mode == "sessions" || mode == "off") {
                cfg.ledMode = mode;
            }
        }
    }
    JsonObject pulse = source["pulse"].as<JsonObject>();
    if (!pulse.isNull()) {
        touched = true;
        readPulseU32(pulse, "full_ms", 1000, 600000, cfg.pulseFullMs);
        readPulseU32(pulse, "fade_ms", 0, 3600000, cfg.pulseFadeMs);
        readPulsePercent(pulse, "fade_level", cfg.pulseFadeLevel);
        readPulseU32(pulse, "needs_full_ms", 0, 600000, cfg.needsFullMs);
        readPulsePercent(pulse, "needs_level", cfg.needsLevel);
        readPulseU32(pulse, "needs_period_ms", 200, 10000, cfg.needsPeriodMs);
        readPulseU32(pulse, "done_period_ms", 200, 10000, cfg.donePeriodMs);
        readPulseU32(pulse, "needs_remind_ms", 0, 600000, cfg.needsRemindMs);
        if (!pulse["needs_remind_waves"].isNull()) {
            cfg.needsRemindWaves = (uint8_t)clampU32(
                pulse["needs_remind_waves"].as<uint32_t>(), 1, 10);
        }
        if (!pulse["dismiss_needs"].isNull()) {
            cfg.dismissNeeds = pulse["dismiss_needs"].as<bool>();
        }
    }
    JsonObject colors = source["colors"].as<JsonObject>();
    if (!colors.isNull()) {
        touched = true;
        uint32_t color = 0;
        if (!colors["work_a"].isNull() &&
            parseHexColor(colors["work_a"] | "", color)) {
            cfg.workA = color;
        }
        if (!colors["work_b"].isNull() &&
            parseHexColor(colors["work_b"] | "", color)) {
            cfg.workB = color;
        }
        if (!colors["needs"].isNull() &&
            parseHexColor(colors["needs"] | "", color)) {
            cfg.needsColor = color;
        }
        if (!colors["error"].isNull() &&
            parseHexColor(colors["error"] | "", color)) {
            cfg.errorColor = color;
        }
        if (!colors["done"].isNull() &&
            parseHexColor(colors["done"] | "", color)) {
            cfg.doneColor = color;
        }
    }
    return touched;
}

void uiConfigWriteJson(JsonObject target, const UiConfig& cfg) {
    JsonObject led = target["led"].to<JsonObject>();
    led["enabled"] = cfg.ledEnabled;
    led["brightness"] = cfg.ledBrightness;
    led["mode"] = cfg.ledMode;
    JsonObject pulse = target["pulse"].to<JsonObject>();
    pulse["full_ms"] = cfg.pulseFullMs;
    pulse["fade_ms"] = cfg.pulseFadeMs;
    pulse["fade_level"] = cfg.pulseFadeLevel;
    pulse["needs_full_ms"] = cfg.needsFullMs;
    pulse["needs_level"] = cfg.needsLevel;
    pulse["needs_period_ms"] = cfg.needsPeriodMs;
    pulse["done_period_ms"] = cfg.donePeriodMs;
    pulse["needs_remind_ms"] = cfg.needsRemindMs;
    pulse["needs_remind_waves"] = cfg.needsRemindWaves;
    pulse["dismiss_needs"] = cfg.dismissNeeds;
    JsonObject colors = target["colors"].to<JsonObject>();
    char buffer[8];
    formatHexColor(cfg.workA, buffer, sizeof(buffer));
    colors["work_a"] = String(buffer);
    formatHexColor(cfg.workB, buffer, sizeof(buffer));
    colors["work_b"] = String(buffer);
    formatHexColor(cfg.needsColor, buffer, sizeof(buffer));
    colors["needs"] = String(buffer);
    formatHexColor(cfg.errorColor, buffer, sizeof(buffer));
    colors["error"] = String(buffer);
    formatHexColor(cfg.doneColor, buffer, sizeof(buffer));
    colors["done"] = String(buffer);
}

String uiConfigToJson(const UiConfig& cfg) {
    JsonDocument doc;
    uiConfigWriteJson(doc.to<JsonObject>(), cfg);
    String out;
    serializeJson(doc, out);
    return out;
}

bool uiConfigFromJson(const String& json, UiConfig& cfg) {
    if (json.isEmpty()) {
        return false;
    }
    JsonDocument doc;
    if (deserializeJson(doc, json)) {
        return false;
    }
    JsonObject obj = doc.as<JsonObject>();
    if (obj.isNull()) {
        return false;
    }
    return uiConfigPatchFromObject(obj, cfg);
}

bool uiConfigEquals(const UiConfig& a, const UiConfig& b) {
    return a.ledEnabled == b.ledEnabled &&
           a.ledBrightness == b.ledBrightness &&
           a.ledMode == b.ledMode &&
           a.pulseFullMs == b.pulseFullMs &&
           a.pulseFadeMs == b.pulseFadeMs &&
           a.pulseFadeLevel == b.pulseFadeLevel &&
           a.needsFullMs == b.needsFullMs &&
           a.needsLevel == b.needsLevel &&
           a.needsPeriodMs == b.needsPeriodMs &&
           a.donePeriodMs == b.donePeriodMs &&
           a.needsRemindMs == b.needsRemindMs &&
           a.needsRemindWaves == b.needsRemindWaves &&
           a.dismissNeeds == b.dismissNeeds &&
           a.workA == b.workA && a.workB == b.workB &&
           a.needsColor == b.needsColor &&
           a.errorColor == b.errorColor &&
           a.doneColor == b.doneColor;
}

uint8_t uiPulseLevel(uint32_t nowMs, uint32_t periodMs) {
    if (periodMs == 0) {
        return 0;
    }
    // Полуволна синуса: 0 → 255 → 0, 32 шага на период (плавное «дыхание»).
    static const uint8_t SINE8[32] = {
        0, 2, 10, 21, 37, 57, 79, 103, 128, 152, 176, 198,
        218, 234, 245, 253, 255, 253, 245, 234, 218, 198, 176, 152,
        128, 103, 79, 57, 37, 21, 10, 2,
    };
    const uint32_t phase = nowMs % periodMs;
    const uint32_t index = (phase * 32) / periodMs;
    return SINE8[index & 31];
}

bool uiPulseNeeded(const MonitorSnapshot& snapshot, uint8_t page,
                   uint8_t screen, uint32_t nowMs, uint32_t dismissAt) {
    if (screen != 0 || !snapshot.valid || snapshot.sessionCount == 0) {
        return false;
    }
    if (!ensureCardSprite()) {
        return false;
    }
    const uint8_t first = page * UI_PAGE_SIZE;
    for (uint8_t slot = 0; slot < UI_PAGE_SIZE; ++slot) {
        const uint8_t index = first + slot;
        if (index >= snapshot.sessionCount) {
            break;
        }
        if (cardPulseState(snapshot.sessions[index], nowMs, dismissAt,
                           snapshot.ui).amplitude > 0) {
            return true;
        }
    }
    return false;
}

void uiPulseDraw(LGFX_SC01Plus& tft, const MonitorSnapshot& snapshot,
                 uint8_t page, uint32_t nowMs, uint32_t dismissAt) {
    if (!ensureCardSprite()) {
        return;
    }
    const uint8_t first = page * UI_PAGE_SIZE;
    for (uint8_t slot = 0; slot < UI_PAGE_SIZE; ++slot) {
        const uint8_t index = first + slot;
        if (index >= snapshot.sessionCount) {
            break;
        }
        const SessionInfo& session = snapshot.sessions[index];
        if (cardPulseState(session, nowMs, dismissAt, snapshot.ui).amplitude == 0) {
            continue;
        }
        const int y = CARD_Y + slot * (CARD_H + CARD_GAP);
        // Предыдущий пуш из этого спрайта мог ещё читаться DMA.
        tft.waitDMA();
        cardSprite.fillSprite(COLOR_BG);
        drawCard(static_cast<lgfx::LovyanGFX*>(&cardSprite), session, 0,
                 nowMs, dismissAt, snapshot.ui);
        cardSprite.pushSprite(&tft, 0, y);
    }
}
