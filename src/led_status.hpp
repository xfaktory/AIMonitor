#pragma once

#include <Arduino.h>
#include "leds.hpp"
#include "ui.hpp"

// Лента WS2812 (LED_COUNT светодиодов) — индикатор состояния:
//   режим "status" (по умолчанию): вся лента = один индикатор,
//     приоритет NEEDS → работа → ошибка → завершено → выкл;
//   режим "sessions": светодиод i = сессия i (как на экране);
//   режим "off" / led.enabled=false: лента погашена.
// Цвета и тайминги берутся из UiConfig (блок "ui" снимка / NVS).
// Волна пульсации — общая uiPulseLevel(), поэтому NEEDS на ленте «дышит»
// в такт оранжевой карточке.

inline Rgb ledRgbFromHex(uint32_t hex) {
    Rgb color;
    color.r = (uint8_t)((hex >> 16) & 0xFF);
    color.g = (uint8_t)((hex >> 8) & 0xFF);
    color.b = (uint8_t)(hex & 0xFF);
    return color;
}

inline Rgb ledRgbMix(const Rgb& a, const Rgb& b, uint8_t t) {
    Rgb out;
    out.r = (uint8_t)(a.r + ((int)b.r - (int)a.r) * (int)t / 255);
    out.g = (uint8_t)(a.g + ((int)b.g - (int)a.g) * (int)t / 255);
    out.b = (uint8_t)(a.b + ((int)b.b - (int)a.b) * (int)t / 255);
    return out;
}

inline Rgb ledRgbScale(const Rgb& c, uint8_t level) {
    Rgb out;
    out.r = (uint8_t)(((uint16_t)c.r * level) / 255);
    out.g = (uint8_t)(((uint16_t)c.g * level) / 255);
    out.b = (uint8_t)(((uint16_t)c.b * level) / 255);
    return out;
}

// Радуга для служебного теста ленты (led_test).
inline Rgb ledWheel(uint8_t pos) {
    Rgb out;
    if (pos < 85) {
        out.r = (uint8_t)(255 - pos * 3);
        out.g = (uint8_t)(pos * 3);
        out.b = 0;
    } else if (pos < 170) {
        const uint8_t p = (uint8_t)(pos - 85);
        out.r = 0;
        out.g = (uint8_t)(255 - p * 3);
        out.b = (uint8_t)(p * 3);
    } else {
        const uint8_t p = (uint8_t)(pos - 170);
        out.r = (uint8_t)(p * 3);
        out.g = 0;
        out.b = (uint8_t)(255 - p * 3);
    }
    return out;
}

// «Дыхание»: minLevel..255 по синусу uiPulseLevel.
inline uint8_t ledBreath(uint32_t nowMs, uint32_t periodMs, uint8_t minLevel) {
    const uint16_t wave = uiPulseLevel(nowMs, periodMs);
    return (uint8_t)(minLevel + (uint16_t)((255 - minLevel) * wave / 255));
}

// Фазы пульсации ленты (в отличие от экрана, пониженная фаза только здесь):
//   0..fullMs               — полное «дыхание» (100 %);
//   далее при fadeMs == 0   — «дыхание» на lowPercent % бессрочно (NEEDS);
//   далее при fadeMs > 0    — «дыхание» на lowPercent % ещё fadeMs,
//                             затем ровная подсветка lowPercent % без анимации.
inline uint8_t ledPhaseLevel(uint32_t nowMs, uint32_t stamp, uint32_t fullMs,
                             uint32_t fadeMs, uint8_t lowPercent,
                             uint32_t periodMs, uint8_t minLevel) {
    const uint32_t age = stamp != 0 ? nowMs - stamp : 0;
    if (age < fullMs) {
        return ledBreath(nowMs, periodMs, minLevel);
    }
    if (lowPercent > 100) {
        lowPercent = 100;
    }
    const uint8_t low = (uint8_t)((uint16_t)lowPercent * 255 / 100);
    if (fadeMs == 0 || age < fullMs + fadeMs) {
        return (uint8_t)((uint16_t)ledBreath(nowMs, periodMs, minLevel) * low / 255);
    }
    return low;
}

inline void computeLedFrame(const MonitorSnapshot& snapshot, const UiConfig& cfg,
                            uint32_t nowMs, Rgb out[LED_COUNT]) {
    for (uint8_t i = 0; i < LED_COUNT; ++i) {
        out[i] = Rgb();
    }
    if (!cfg.ledEnabled || cfg.ledMode == "off") {
        return;
    }
    if (!snapshot.valid || snapshot.timedOut) {
        return;  // нет данных / таймаут — лента погашена
    }

    const Rgb needsColor = ledRgbFromHex(cfg.needsColor);
    const Rgb errorColor = ledRgbFromHex(cfg.errorColor);
    const Rgb doneColor = ledRgbFromHex(cfg.doneColor);
    const Rgb workA = ledRgbFromHex(cfg.workA);
    const Rgb workB = ledRgbFromHex(cfg.workB);

    if (cfg.ledMode == "sessions") {
        for (uint8_t i = 0; i < LED_COUNT && i < snapshot.sessionCount; ++i) {
            const SessionInfo& session = snapshot.sessions[i];
            if (session.needs) {
                const uint8_t level = ledPhaseLevel(
                    nowMs, session.needsSince, cfg.needsFullMs, 0,
                    cfg.needsLevel, cfg.needsPeriodMs, 60);
                out[i] = ledRgbScale(needsColor, level);
            } else if (!session.active) {
                if (session.status == "failed" ||
                    session.status == "cancelled") {
                    const uint8_t level = ledPhaseLevel(
                        nowMs, session.completedAt, cfg.pulseFullMs,
                        cfg.pulseFadeMs, cfg.pulseFadeLevel, 2000, 50);
                    out[i] = ledRgbScale(errorColor, level);
                } else {
                    const uint8_t level = ledPhaseLevel(
                        nowMs, session.completedAt, cfg.pulseFullMs,
                        cfg.pulseFadeMs, cfg.pulseFadeLevel,
                        cfg.donePeriodMs, 40);
                    out[i] = ledRgbScale(doneColor, level);
                }
            } else if (session.live) {
                // Активная сессия: голубой (act) / жёлтый (plan).
                const Rgb tone = session.mode == "plan" ? Rgb{250, 204, 21}
                                                        : Rgb{56, 189, 248};
                out[i] = ledRgbScale(tone, ledBreath(nowMs, 1500, 60));
            } else {
                // STALE: тусклый фиолетовый без анимации.
                out[i] = ledRgbScale(workA, 90);
            }
        }
        return;
    }

    // Режим "status": вся лента — один индикатор.
    // Штампы нужны для фаз «дыхания» (10 с на 100 %, дальше 35 %): берём
    // самый свежий событийный штамп соответствующей группы.
    bool hasNeeds = false;
    bool hasError = false;
    bool hasDone = false;
    bool hasLive = false;
    bool hasStale = false;
    uint32_t needsStamp = 0;
    uint32_t errorStamp = 0;
    uint32_t doneStamp = 0;
    for (uint8_t i = 0; i < snapshot.sessionCount; ++i) {
        const SessionInfo& session = snapshot.sessions[i];
        if (session.needs) {
            hasNeeds = true;
            if (session.needsSince > needsStamp) {
                needsStamp = session.needsSince;
            }
        } else if (session.active) {
            if (session.live) {
                hasLive = true;
            } else {
                hasStale = true;
            }
        } else if (session.status == "failed" ||
                   session.status == "cancelled") {
            hasError = true;
            if (session.completedAt > errorStamp) {
                errorStamp = session.completedAt;
            }
        } else {
            hasDone = true;
            if (session.completedAt > doneStamp) {
                doneStamp = session.completedAt;
            }
        }
    }

    if (hasNeeds) {
        // Оранжевое «дыхание» в такт карточке: 10 с на 100 %, затем 35 %
        // бессрочно (пониженная фаза — только на ленте).
        const uint8_t level = ledPhaseLevel(
            nowMs, needsStamp, cfg.needsFullMs, 0, cfg.needsLevel,
            cfg.needsPeriodMs, 60);
        for (uint8_t i = 0; i < LED_COUNT; ++i) {
            out[i] = ledRgbScale(needsColor, level);
        }
        return;
    }
    if (hasLive || hasStale) {
        // Медленный бегущий перелив фиолетовый ↔ голубой по ленте.
        constexpr uint32_t FLOW_PERIOD_MS = 3600;
        const uint8_t baseLevel = hasLive ? 200 : 80;
        for (uint8_t i = 0; i < LED_COUNT; ++i) {
            const uint32_t shift =
                (uint32_t)i * FLOW_PERIOD_MS / LED_COUNT;
            const uint8_t mix = uiPulseLevel(nowMs + shift, FLOW_PERIOD_MS);
            out[i] = ledRgbScale(ledRgbMix(workA, workB, mix), baseLevel);
        }
        return;
    }
    if (hasError) {
        // Красное «дыхание»: 10 с на 100 %, 60 с на 35 %, затем ровные 35 %.
        const uint8_t level = ledPhaseLevel(
            nowMs, errorStamp, cfg.pulseFullMs, cfg.pulseFadeMs,
            cfg.pulseFadeLevel, 2000, 50);
        for (uint8_t i = 0; i < LED_COUNT; ++i) {
            out[i] = ledRgbScale(errorColor, level);
        }
        return;
    }
    if (hasDone) {
        // Зелёное «дыхание»: 10 с на 100 %, 60 с на 35 %, затем ровные 35 %.
        const uint8_t level = ledPhaseLevel(
            nowMs, doneStamp, cfg.pulseFullMs, cfg.pulseFadeMs,
            cfg.pulseFadeLevel, cfg.donePeriodMs, 40);
        for (uint8_t i = 0; i < LED_COUNT; ++i) {
            out[i] = ledRgbScale(doneColor, level);
        }
    }
}
