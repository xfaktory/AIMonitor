#pragma once

#include <Arduino.h>
#include <driver/rmt_tx.h>

// Цвет одного светодиода WS2812 (24 бита).
struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

// Драйвер ленты WS2812B/SK6812 (RGB) на ESP-IDF RMT TX (arduino-esp32 3.x).
// Ноль зависимостей помимо ядра: 10 МГц RMT (100 нс/тик), bytes-encoder,
// T0H=0.3 мкс / T0L=0.9 мкс, T1H=0.9 мкс / T1L=0.3 мкс, порядок байт GRB.
class Ws2812Strip {
public:
    static constexpr uint8_t MAX_LEDS = 16;

    bool begin(int gpio, uint8_t count) {
        if (ready_) {
            return true;
        }
        if (count == 0 || count > MAX_LEDS) {
            return false;
        }
        count_ = count;
        rmt_tx_channel_config_t channelConfig = {};
        channelConfig.gpio_num = (gpio_num_t)gpio;
        channelConfig.clk_src = RMT_CLK_SRC_DEFAULT;
        channelConfig.resolution_hz = 10000000;  // 100 нс на тик
        channelConfig.mem_block_symbols = 48;
        channelConfig.trans_queue_depth = 1;
        if (rmt_new_tx_channel(&channelConfig, &channel_) != ESP_OK) {
            channel_ = nullptr;
            return false;
        }
        rmt_bytes_encoder_config_t encoderConfig = {};
        encoderConfig.bit0.level0 = 1;
        encoderConfig.bit0.duration0 = 3;
        encoderConfig.bit0.level1 = 0;
        encoderConfig.bit0.duration1 = 9;
        encoderConfig.bit1.level0 = 1;
        encoderConfig.bit1.duration0 = 9;
        encoderConfig.bit1.level1 = 0;
        encoderConfig.bit1.duration1 = 3;
        encoderConfig.flags.msb_first = 1;
        if (rmt_new_bytes_encoder(&encoderConfig, &encoder_) != ESP_OK) {
            rmt_del_channel(channel_);
            channel_ = nullptr;
            return false;
        }
        if (rmt_enable(channel_) != ESP_OK) {
            rmt_del_encoder(encoder_);
            rmt_del_channel(channel_);
            encoder_ = nullptr;
            channel_ = nullptr;
            return false;
        }
        ready_ = true;
        return true;
    }

    bool ready() const { return ready_; }
    uint8_t count() const { return count_; }

    // Отправляет кадр: GRB на каждый светодиод, яркость 0..255 общая.
    // Ждёт окончания передачи (для 5 LED ~0.2 мс), буфер кадра — член класса.
    void show(const Rgb* leds, uint8_t brightness) {
        if (!ready_ || leds == nullptr) {
            return;
        }
        for (uint8_t i = 0; i < count_; ++i) {
            frame_[i * 3 + 0] = scaled(leds[i].g, brightness);
            frame_[i * 3 + 1] = scaled(leds[i].r, brightness);
            frame_[i * 3 + 2] = scaled(leds[i].b, brightness);
        }
        rmt_transmit_config_t txConfig = {};
        txConfig.loop_count = 0;
        if (rmt_transmit(channel_, encoder_, frame_, (size_t)count_ * 3,
                         &txConfig) != ESP_OK) {
            return;
        }
        rmt_tx_wait_all_done(channel_, 20);
    }

private:
    static uint8_t scaled(uint8_t value, uint8_t brightness) {
        return (uint8_t)(((uint16_t)value * brightness) / 255);
    }

    uint8_t frame_[MAX_LEDS * 3] = {};
    rmt_channel_handle_t channel_ = nullptr;
    rmt_encoder_handle_t encoder_ = nullptr;
    uint8_t count_ = 0;
    bool ready_ = false;
};
