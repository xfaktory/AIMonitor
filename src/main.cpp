// WT32-SC01 Plus firmware: Cline Monitor over Wi-Fi.
//
// Data path: the board polls the Cline Monitor TCP server directly and parses
// one JSON snapshot per connection. Wi-Fi credentials and the server endpoint
// are stored in NVS; setup commands come as small {"cmd":...} JSON lines.

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <fcntl.h>
#include <errno.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#include <nvs_flash.h>
#include <sys/select.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "display.hpp"
#include "led_status.hpp"
#include "leds.hpp"
#include "ui.hpp"

namespace {

constexpr size_t MAX_LINE_BYTES = 32768;
constexpr uint32_t ALIVE_INTERVAL_MS = 10000;
constexpr uint32_t REDRAW_MS = 1000;
constexpr uint32_t AUTO_PAGE_MS = 5000;
constexpr uint32_t TOUCH_DEBOUNCE_MS = 350;
constexpr uint16_t SWIPE_MIN_PX = 60;
// Порог начала перетаскивания списка git (палец сдвинулся по вертикали).
constexpr uint16_t GIT_DRAG_START_PX = 8;
constexpr uint32_t WIFI_POLL_MS = 2000;
constexpr uint32_t WIFI_RETRY_MS = 30000;
constexpr uint32_t SERVER_RETRY_MS = 30000;
constexpr uint32_t WIFI_FRESH_MS = 10000;
constexpr uint32_t SERVER_FRESH_MS = 10000;
constexpr uint32_t WIFI_FAIL_MS = 25000;
constexpr uint16_t DEFAULT_SERVER_PORT = 63536;
constexpr uint32_t LED_FRAME_MS = 50;
constexpr uint32_t LED_TEST_MS = 2000;
constexpr uint32_t PULSE_LOG_MS = 5000;

LGFX_SC01Plus tft;
MonitorSnapshot snapshot;
IncomingSnapshot incoming;
String incomingLine;
bool lineOverflow = false;

Preferences preferences;
String wifiSsid;
String wifiPassword;
String serverHost;
uint16_t serverPort = DEFAULT_SERVER_PORT;
volatile bool wifiConfigured = false;
volatile bool wifiScanInProgress = false;
volatile uint32_t lastWifiDataAt = 0;
volatile bool serverConnecting = false;
volatile bool serverReachable = false;
volatile bool serverFailed = false;
uint32_t wifiConnectStarted = 0;
SemaphoreHandle_t netMutex = nullptr;
String pendingWifiLine;
volatile bool pendingWifiLineReady = false;
esp_netif_t* wifiNetif = nullptr;
bool wifiHardwareReady = false;
uint32_t lastWifiRetryAt = 0;

uint8_t page = 0;
uint8_t screen = 0;  // 0 — сессии, 1 — статистика OpenCode Go, 2.. — git
uint16_t gitScrollPx = 0;  // прокрутка списка строк git (пиксели содержимого)
uint16_t gitDragStartScroll = 0;  // прокрутка на момент начала перетаскивания
bool gitDragActive = false;       // палец тянет список строк git
uint32_t lastAliveAt = 0;
uint32_t lastDrawAt = 0;
uint32_t lastPageSwitchAt = 0;
uint32_t lastTouchAt = 0;
bool touchActive = false;
bool touchHandled = false;
uint16_t touchStartX = 0;
uint16_t touchStartY = 0;
uint16_t touchLastX = 0;
uint16_t touchLastY = 0;
uint32_t touchStartAt = 0;
bool dirty = true;

// Тап-приглушение пульсации: события со штампом не новее pulseDismissAt
// больше не мигают; новые события запускают пульсацию заново.
uint32_t pulseDismissAt = 0;
uint32_t lastPulseAt = 0;
uint32_t pulseLogAt = 0;
uint32_t pulseLogFrames = 0;
uint32_t pulseLogMsSum = 0;
uint32_t pulseLogMsMax = 0;

// Лента WS2812 и последняя сохранённая в NVS конфигурация индикации.
Ws2812Strip ledStrip;
UiConfig persistedUi;
uint32_t lastLedAt = 0;
uint32_t ledTestUntil = 0;

bool takeNet(uint32_t waitMs = 200) {
    if (netMutex == nullptr) {
        return false;
    }
    return xSemaphoreTake(netMutex, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}

void giveNet() {
    if (netMutex != nullptr) {
        xSemaphoreGive(netMutex);
    }
}

void sendJson(JsonDocument& doc) {
    if (!Serial) {
        return;
    }
    serializeJson(doc, Serial);
    Serial.write('\n');
}

void sendError(const char* message) {
    JsonDocument doc;
    doc["event"] = "error";
    doc["message"] = message;
    sendJson(doc);
}

bool parseIpv4(const String& text, uint32_t* out = nullptr) {
    if (text.isEmpty()) {
        return false;
    }
    const uint32_t addr = inet_addr(text.c_str());
    if (addr == INADDR_NONE) {
        return false;
    }
    if (out != nullptr) {
        *out = addr;
    }
    return true;
}

bool wifiIpInfo(esp_netif_ip_info_t& info) {
    if (!wifiHardwareReady || wifiNetif == nullptr) {
        return false;
    }
    if (esp_netif_get_ip_info(wifiNetif, &info) != ESP_OK) {
        return false;
    }
    return info.ip.addr != 0;
}

bool wifiConnected() {
    esp_netif_ip_info_t info;
    return wifiIpInfo(info);
}

String wifiIpString() {
    esp_netif_ip_info_t info;
    if (!wifiIpInfo(info)) {
        return String();
    }
    const uint32_t ip = info.ip.addr;
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "%u.%u.%u.%u",
             (unsigned)(ip & 0xff), (unsigned)((ip >> 8) & 0xff),
             (unsigned)((ip >> 16) & 0xff), (unsigned)((ip >> 24) & 0xff));
    return String(buffer);
}

int32_t wifiRssi() {
    if (!wifiConnected()) {
        return 0;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return 0;
}

String wifiMacString() {
    uint8_t mac[6] = {0, 0, 0, 0, 0, 0};
    if (wifiHardwareReady) {
        esp_wifi_get_mac(WIFI_IF_STA, mac);
    }
    char buffer[18];
    snprintf(buffer, sizeof(buffer), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return String(buffer);
}

bool wifiTransportActive() {
    return wifiConfigured && wifiConnected() &&
           lastWifiDataAt != 0 &&
           (uint32_t)(millis() - lastWifiDataAt) < WIFI_FRESH_MS;
}

const char* wifiStateText() {
    if (!wifiHardwareReady) {
        return "failed";
    }
    if (!wifiConfigured) {
        return "unconfigured";
    }
    if (wifiConnected()) {
        wifiConnectStarted = millis();
        return "connected";
    }
    if (wifiConnectStarted != 0 &&
        (uint32_t)(millis() - wifiConnectStarted) > WIFI_FAIL_MS) {
        return "failed";
    }
    return "connecting";
}

void sendStatus(const char* eventName, bool ok = false) {
    JsonDocument doc;
    doc["event"] = eventName;
    doc["fw"] = "aimonitor";
    doc["version"] = 2;
    doc["chip"] = "ESP32-S3";
    doc["mac"] = wifiMacString();
    if (ok) {
        doc["ok"] = true;
    }
    JsonObject wifi = doc["wifi"].to<JsonObject>();
    wifi["configured"] = wifiConfigured;
    wifi["state"] = wifiStateText();
    wifi["ssid"] = wifiSsid;
    wifi["ip"] = wifiIpString();
    wifi["rssi"] = wifiRssi();
    wifi["host"] = serverHost;
    wifi["port"] = serverPort;
    wifi["last_data_age"] =
        lastWifiDataAt ? (int32_t)((millis() - lastWifiDataAt) / 1000) : -1;
    wifi["transport"] = wifiTransportActive() ? "wifi" : "none";
    // Текущая конфигурация индикации: то, что реально применено на плате.
    uiConfigWriteJson(doc["ui"].to<JsonObject>(), snapshot.ui);
    sendJson(doc);
}

void loadWifiSettings() {
    preferences.begin("aimonitor", false);
    wifiSsid = preferences.getString("ssid", "");
    wifiPassword = preferences.getString("pass", "");
    serverHost = preferences.getString("host", "");
    serverPort = preferences.getUShort("port", DEFAULT_SERVER_PORT);
    wifiConfigured = !wifiSsid.isEmpty() && serverPort != 0 &&
                     parseIpv4(serverHost);
}

// Настройки индикации: дефолты → сохранённый в NVS JSON. Серверный блок "ui"
// в снимке накладывается поверх и при изменении сохраняется.
void loadUiSettings() {
    snapshot.ui = UiConfig();
    const String stored = preferences.getString("ui_cfg", "");
    if (stored.length() > 0) {
        UiConfig loaded = UiConfig();
        if (uiConfigFromJson(stored, loaded)) {
            snapshot.ui = loaded;
        }
    }
    persistedUi = snapshot.ui;
}

void saveUiSettings() {
    preferences.putString("ui_cfg", uiConfigToJson(snapshot.ui));
    persistedUi = snapshot.ui;
}

void initLeds() {
    const bool ok = ledStrip.begin(LED_GPIO, LED_COUNT);
    Serial.printf(
        "LED ready=%d gpio=%d count=%d br=%u mode=%s\n",
        ok ? 1 : 0, (int)LED_GPIO, (int)LED_COUNT,
        (unsigned)snapshot.ui.ledBrightness, snapshot.ui.ledMode.c_str()
    );
}

// Кадр ленты: приоритет NEEDS → работа → ошибка → завершено.
void updateLeds(uint32_t now) {
    if (!ledStrip.ready()) {
        return;
    }
    Rgb frame[LED_COUNT];
    if (ledTestUntil != 0) {
        if ((int32_t)(now - ledTestUntil) < 0) {
            // Служебный тест: бегущая радуга ~2 с.
            for (uint8_t i = 0; i < LED_COUNT; ++i) {
                const uint8_t pos =
                    (uint8_t)((now / 6 + (uint32_t)i * 256 / LED_COUNT) & 0xFF);
                frame[i] = ledWheel(pos);
            }
            ledStrip.show(frame, snapshot.ui.ledBrightness);
            return;
        }
        ledTestUntil = 0;
    }
    computeLedFrame(snapshot, snapshot.ui, now, frame);
    ledStrip.show(frame, snapshot.ui.ledBrightness);
}

void initWifiHardware() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    const esp_err_t netifErr = esp_netif_init();
    if (netifErr != ESP_OK && netifErr != ESP_ERR_INVALID_STATE) {
        Serial.printf("ERR esp_netif_init=%d\n", (int)netifErr);
    }
    const esp_err_t loopErr = esp_event_loop_create_default();
    if (loopErr != ESP_OK && loopErr != ESP_ERR_INVALID_STATE) {
        Serial.printf("ERR event loop=%d\n", (int)loopErr);
    }
    wifiNetif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t initConfig = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&initConfig);
    if (err != ESP_OK) {
        Serial.printf("ERR esp_wifi_init=%d\n", (int)err);
        wifiHardwareReady = false;
        return;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    err = esp_wifi_start();
    if (err != ESP_OK) {
        Serial.printf("ERR esp_wifi_start=%d\n", (int)err);
        wifiHardwareReady = false;
        return;
    }
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (wifiNetif != nullptr) {
        esp_netif_set_hostname(wifiNetif, "aimonitor");
    }
    wifiHardwareReady = true;
}

void connectWifiConfigured() {
    if (!wifiHardwareReady || !wifiConfigured) {
        return;
    }
    wifi_config_t config = {};
    const size_t ssidLen = wifiSsid.length() > 32 ? 32 : wifiSsid.length();
    const size_t passLen =
        wifiPassword.length() > 64 ? 64 : wifiPassword.length();
    memcpy(config.sta.ssid, wifiSsid.c_str(), ssidLen);
    memcpy(config.sta.password, wifiPassword.c_str(), passLen);
    config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &config);
    esp_wifi_connect();
    lastWifiRetryAt = millis();
}

void beginWifiStation() {
    initWifiHardware();
    if (!wifiHardwareReady) {
        return;
    }
    if (wifiConfigured) {
        Serial.printf(
            "WIFI autoconnect ssid=%s server=%s:%u\n",
            wifiSsid.c_str(), serverHost.c_str(), serverPort
        );
        wifiConnectStarted = millis();
        connectWifiConfigured();
    }
}

void applyWifiConfig(const String& ssid, const String& password,
                     const String& host, uint16_t port) {
    if (takeNet(500)) {
        wifiSsid = ssid;
        wifiPassword = password;
        serverHost = host;
        serverPort = port;
        wifiConfigured = true;
        pendingWifiLine = "";
        pendingWifiLineReady = false;
        lastWifiDataAt = 0;
        serverConnecting = false;
        serverReachable = false;
        serverFailed = false;
        giveNet();
    }
    preferences.putString("ssid", ssid);
    preferences.putString("pass", password);
    preferences.putString("host", host);
    preferences.putUShort("port", port);
    wifiConnectStarted = millis();
    connectWifiConfigured();
}

void sendWifiScan() {
    wifiScanInProgress = true;
    JsonDocument doc;
    doc["event"] = "wifi_scan";
    JsonArray networks = doc["networks"].to<JsonArray>();

    struct Entry {
        String ssid;
        int32_t rssi;
        bool open;
    };
    Entry entries[24];
    uint8_t count = 0;

    if (!wifiHardwareReady) {
        doc["count"] = 0;
        doc["error"] = "wifi not initialized";
        sendJson(doc);
        wifiScanInProgress = false;
        return;
    }

    wifi_scan_config_t scanConfig = {};
    scanConfig.show_hidden = true;
    const esp_err_t scanErr = esp_wifi_scan_start(&scanConfig, true);
    uint16_t apCount = 0;
    if (scanErr == ESP_OK) {
        esp_wifi_scan_get_ap_num(&apCount);
        if (apCount > 0) {
            wifi_ap_record_t* records = (wifi_ap_record_t*)calloc(
                apCount, sizeof(wifi_ap_record_t)
            );
            if (records != nullptr) {
                uint16_t fetched = apCount;
                if (esp_wifi_scan_get_ap_records(&fetched, records) == ESP_OK) {
                    for (uint16_t i = 0; i < fetched && count < 24; ++i) {
                        char ssidBuffer[33];
                        memcpy(ssidBuffer, records[i].ssid, 32);
                        ssidBuffer[32] = '\0';
                        String ssid(ssidBuffer);
                        if (ssid.isEmpty()) {
                            continue;
                        }
                        const int32_t rssi = records[i].rssi;
                        const bool open = records[i].authmode == WIFI_AUTH_OPEN;
                        int existing = -1;
                        for (uint8_t j = 0; j < count; ++j) {
                            if (entries[j].ssid == ssid) {
                                existing = j;
                                break;
                            }
                        }
                        if (existing >= 0) {
                            if (rssi > entries[existing].rssi) {
                                entries[existing].rssi = rssi;
                                entries[existing].open = open;
                            }
                        } else {
                            entries[count].ssid = ssid;
                            entries[count].rssi = rssi;
                            entries[count].open = open;
                            ++count;
                        }
                    }
                }
                free(records);
            }
        }
        esp_wifi_clear_ap_list();
    } else {
        doc["error"] = "scan failed";
    }

    for (uint8_t i = 1; i < count; ++i) {
        Entry item = entries[i];
        int j = i - 1;
        while (j >= 0 && entries[j].rssi < item.rssi) {
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = item;
    }

    doc["count"] = count;
    const uint8_t limit = count < 20 ? count : 20;
    for (uint8_t i = 0; i < limit; ++i) {
        JsonObject item = networks.add<JsonObject>();
        item["ssid"] = entries[i].ssid;
        item["rssi"] = entries[i].rssi;
        item["open"] = entries[i].open;
    }
    sendJson(doc);
    wifiScanInProgress = false;
}

void handleControlLine(const String& line) {
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, line);
    if (error) {
        sendError("bad json");
        return;
    }
    const char* command = doc["cmd"] | "";
    if (!strcmp(command, "hello") || !strcmp(command, "status")) {
        sendStatus(!strcmp(command, "hello") ? "hello" : "status");
        return;
    }
    if (!strcmp(command, "wifi_scan")) {
        sendWifiScan();
        return;
    }
    if (!strcmp(command, "wifi_config")) {
        String ssid = doc["ssid"] | "";
        String password = doc["password"] | "";
        String host = doc["host"] | "";
        const uint32_t port = doc["port"] | 0;
        if (ssid.isEmpty() || host.isEmpty() || port == 0 || port > 65535 ||
            !parseIpv4(host)) {
            sendError("ssid/host/port invalid (host must be IPv4)");
            return;
        }
        applyWifiConfig(ssid, password, host, (uint16_t)port);
        sendStatus("wifi_config", true);
        return;
    }
    if (!strcmp(command, "wifi_forget")) {
        preferences.remove("ssid");
        preferences.remove("pass");
        if (takeNet(500)) {
            wifiSsid = "";
            wifiPassword = "";
            wifiConfigured = false;
            pendingWifiLine = "";
            pendingWifiLineReady = false;
            lastWifiDataAt = 0;
            serverConnecting = false;
            serverReachable = false;
            serverFailed = false;
            giveNet();
        }
        if (wifiHardwareReady) {
            esp_wifi_disconnect();
        }
        wifiConnectStarted = 0;
        sendStatus("wifi_forget", true);
        return;
    }
    // Настройки индикации локально (отладка/без сервера): те же секции
    // led/pulse/colors, что и в блоке "ui" снимка. Серверный блок "ui"
    // при следующем снимке имеет приоритет.
    if (!strcmp(command, "led") || !strcmp(command, "ui_config")) {
        if (!uiConfigPatchFromObject(doc.as<JsonObject>(), snapshot.ui)) {
            sendError("no led/pulse/colors sections");
            return;
        }
        saveUiSettings();
        Serial.printf(
            "UI cfg led=%d br=%u mode=%s\n", snapshot.ui.ledEnabled ? 1 : 0,
            (unsigned)snapshot.ui.ledBrightness, snapshot.ui.ledMode.c_str()
        );
        sendStatus(command, true);
        return;
    }
    if (!strcmp(command, "led_test")) {
        ledTestUntil = millis() + LED_TEST_MS;
        Serial.println("LED test");
        sendStatus("led_test", true);
        return;
    }
    sendError("unknown cmd");
}

bool fetchTcpSnapshot(const String& host, uint16_t port, String& out) {
    uint32_t address = 0;
    if (!parseIpv4(host, &address) || port == 0) {
        return false;
    }
    const int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) {
        return false;
    }

    const int flags = fcntl(sock, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    }
    struct sockaddr_in destination = {};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(port);
    destination.sin_addr.s_addr = address;

    bool connected = false;
    int rc = connect(sock, (struct sockaddr*)&destination, sizeof(destination));
    if (rc == 0) {
        connected = true;
    } else if (errno == EINPROGRESS) {
        fd_set writeSet;
        FD_ZERO(&writeSet);
        FD_SET(sock, &writeSet);
        struct timeval wait;
        wait.tv_sec = 1;
        wait.tv_usec = 0;
        rc = select(sock + 1, nullptr, &writeSet, nullptr, &wait);
        if (rc > 0) {
            int socketError = 0;
            socklen_t errorLength = sizeof(socketError);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &socketError,
                           &errorLength) == 0 &&
                socketError == 0) {
                connected = true;
            }
        }
    }

    bool fetched = false;
    if (connected) {
        if (flags >= 0) {
            fcntl(sock, F_SETFL, flags);
        }
        struct timeval receiveTimeout;
        receiveTimeout.tv_sec = 1;
        receiveTimeout.tv_usec = 0;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout,
                   sizeof(receiveTimeout));

        String line;
        line.reserve(4096);
        char buffer[512];
        bool complete = false;
        const uint32_t startedAt = millis();
        while (!complete && (uint32_t)(millis() - startedAt) < 2500) {
            const int received = recv(sock, buffer, sizeof(buffer), 0);
            if (received <= 0) {
                break;
            }
            for (int i = 0; i < received; ++i) {
                const char ch = buffer[i];
                if (ch == '\n') {
                    complete = true;
                    break;
                }
                if (ch != '\r' && line.length() < MAX_LINE_BYTES) {
                    line += ch;
                }
            }
        }
        if (line.startsWith("{") && line.indexOf("\"protocol\"") >= 0) {
            out = line;
            fetched = true;
        }
    }
    close(sock);
    return fetched;
}

void wifiClientTask(void*) {
    for (;;) {
        if (!wifiConfigured || wifiScanInProgress || !wifiConnected()) {
            serverConnecting = false;
            serverReachable = false;
            serverFailed = false;
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        String host;
        uint16_t port = 0;
        if (takeNet(200)) {
            host = serverHost;
            port = serverPort;
            giveNet();
        }
        serverConnecting = true;
        String line;
        const bool fetched = !host.isEmpty() && port != 0 &&
                             fetchTcpSnapshot(host, port, line);
        serverConnecting = false;
        if (!fetched) {
            // Сервер недоступен/ошибка подключения — следующая попытка через 30 с.
            serverReachable = false;
            serverFailed = true;
            vTaskDelay(pdMS_TO_TICKS(SERVER_RETRY_MS));
            continue;
        }
        if (takeNet(200)) {
            pendingWifiLine = line;
            pendingWifiLineReady = true;
            lastWifiDataAt = millis();
            giveNet();
        }
        serverReachable = true;
        serverFailed = false;
        vTaskDelay(pdMS_TO_TICKS(WIFI_POLL_MS));
    }
}

namespace {

void processSnapshotLine(const String& line, bool viaWifi) {
    if (line.length() > MAX_LINE_BYTES) {
        Serial.println("ERR parse too long");
        return;
    }
    if (!parseSnapshot(line, incoming, snapshot.ui)) {
        Serial.printf("ERR parse len=%u\n", (unsigned)line.length());
        return;
    }
    const bool first = !snapshot.valid;
    mergeSnapshot(snapshot, incoming, millis());
    snapshot.viaWifi = viaWifi;
    // Блок "ui" от сервера: при изменении сохраняем в NVS (переживает
    // перезагрузку и работает без сервера).
    if (incoming.hasUi && !uiConfigEquals(snapshot.ui, persistedUi)) {
        saveUiSettings();
        Serial.printf(
            "UI cfg led=%d br=%u mode=%s\n", snapshot.ui.ledEnabled ? 1 : 0,
            (unsigned)snapshot.ui.ledBrightness, snapshot.ui.ledMode.c_str()
        );
    }
    const uint8_t pages = uiPageCount(snapshot);
    if (page >= pages) {
        page = 0;
    }
    const uint8_t screens = uiScreenCount(snapshot);
    if (screen >= screens) {
        screen = 0;
        gitScrollPx = 0;
    } else if (screen >= 2) {
        const uint8_t repoIndex = (uint8_t)(screen - 2);
        if (repoIndex < snapshot.git.repoCount) {
            const uint16_t maxScroll =
                uiGitMaxScrollPx(snapshot.git.repos[repoIndex]);
            if (gitScrollPx > maxScroll) {
                gitScrollPx = maxScroll;
            }
        }
    }
    dirty = true;
    Serial.printf(
        "OK active=%u recent=%u total=%u done=%u first=%d sprite=%d ui=%d git=%u via=%s\n",
        (unsigned)incoming.activeCount, (unsigned)incoming.recentCount,
        (unsigned)snapshot.sessionCount, (unsigned)snapshot.completedCount,
        first ? 1 : 0, uiCanvasActive() ? 1 : 0, incoming.hasUi ? 1 : 0,
        (unsigned)snapshot.git.repoCount,
        viaWifi ? "wifi" : "none"
    );
}

void feedStream(Stream& stream) {
    while (stream.available()) {
        const int value = stream.read();
        if (value < 0) {
            break;
        }
        const char ch = (char)value;
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            if (lineOverflow) {
                lineOverflow = false;
                incomingLine = "";
                continue;
            }
            if (incomingLine.length() == 0) {
                continue;
            }
            String line = incomingLine;
            incomingLine = "";
            const bool isCommand =
                line.indexOf("\"cmd\"") >= 0 && line.indexOf("\"protocol\"") < 0;
            if (isCommand) {
                handleControlLine(line);
            } else if (!wifiTransportActive()) {
                processSnapshotLine(line, false);
            }
            continue;
        }
        if (lineOverflow) {
            continue;
        }
        if (incomingLine.length() >= MAX_LINE_BYTES) {
            lineOverflow = true;
            incomingLine = "";
            Serial.println("ERR line overflow");
            continue;
        }
        incomingLine += ch;
    }
}

WifiUiInfo currentWifiUiInfo() {
    WifiUiInfo info;
    if (!wifiHardwareReady) {
        info.state = WifiUiState::Failed;
        return info;
    }
    if (!wifiConfigured) {
        info.state = WifiUiState::Unconfigured;
        return info;
    }
    if (wifiConnected()) {
        info.state = WifiUiState::Connected;
        info.rssi = wifiRssi();
        return info;
    }
    info.state = strcmp(wifiStateText(), "failed") == 0
        ? WifiUiState::Failed
        : WifiUiState::Connecting;
    return info;
}

ServerUiInfo currentServerUiInfo() {
    ServerUiInfo info;
    if (!wifiHardwareReady) {
        info.state = ServerUiState::Failed;
        return info;
    }
    if (!wifiConfigured || serverHost.isEmpty() || serverPort == 0) {
        info.state = ServerUiState::Unconfigured;
        return info;
    }
    if (!wifiConnected()) {
        info.state = strcmp(wifiStateText(), "failed") == 0
            ? ServerUiState::Failed
            : ServerUiState::Connecting;
        return info;
    }
    const uint32_t now = millis();
    if (serverReachable && lastWifiDataAt != 0 &&
        (uint32_t)(now - lastWifiDataAt) < SERVER_FRESH_MS) {
        info.state = ServerUiState::Connected;
        return info;
    }
    if (serverConnecting) {
        info.state = ServerUiState::Connecting;
        return info;
    }
    if (lastWifiDataAt == 0 && !serverFailed) {
        info.state = ServerUiState::Connecting;
        return info;
    }
    info.state = ServerUiState::Failed;
    return info;
}

}  // namespace
}  // namespace

void setup() {
    Serial.setRxBufferSize(MAX_LINE_BYTES);
    Serial.begin(115200);
    Serial0.begin(115200);
    delay(50);

    netMutex = xSemaphoreCreateMutex();
    loadWifiSettings();
    loadUiSettings();
    initLeds();
    beginWifiStation();
    BaseType_t taskOk = xTaskCreatePinnedToCore(
        wifiClientTask, "wifi-client", 8192, nullptr, 1, nullptr, 0
    );
    (void)taskOk;

    tft.init();
    tft.setRotation(SCREEN_ROTATION);
    tft.fillScreen(TFT_BLACK);
    uiSplash(tft, "CLINE monitor", wifiConfigured ? "Wi-Fi" : "Wi-Fi не настроен");

    const uint32_t now = millis();
    lastAliveAt = now;
    lastDrawAt = 0;
    lastPageSwitchAt = now;
    lastTouchAt = 0;
    dirty = true;

    Serial.printf(
        "BOOT fw=aimonitor v2 psram=%u wifi=%d state=%s\n",
        (unsigned)ESP.getPsramSize(), wifiConfigured ? 1 : 0, wifiStateText()
    );
    Serial.printf(
        "LCD %dx%d sprite=%d slide=%d ready\n", tft.width(), tft.height(),
        uiCanvasActive() ? 1 : 0, uiSlideAvailable() ? 1 : 0
    );
    Serial.printf("FONTS archangelsk=%d\n", uiFontsActive() ? 1 : 0);
}

void loop() {
    uint32_t now = millis();
    feedStream(Serial);
    feedStream(Serial0);
    // Снимок мог прийти по USB прямо в feedStream: receivedAt = millis()
    // окажется больше прежнего now, и проверка таймаута ниже ушла бы
    // в беззнаковое переполнение (мгновенный CLEAR timeout).
    now = millis();

    if (pendingWifiLineReady && takeNet(200)) {
        String line = pendingWifiLine;
        pendingWifiLine = "";
        pendingWifiLineReady = false;
        giveNet();
        processSnapshotLine(line, true);
        now = millis();
    }

    if (wifiConfigured && wifiHardwareReady) {
        if (wifiConnected()) {
            // Пока связь есть, отсчёт до повтора держим свежим: после обрыва
            // первая повторная попытка будет через 30 с.
            lastWifiRetryAt = now;
        } else if ((uint32_t)(now - lastWifiRetryAt) >= WIFI_RETRY_MS) {
            lastWifiRetryAt = now;
            // Новая попытка: показываем жёлтый статус «идёт подключение».
            wifiConnectStarted = now;
            Serial.printf("WIFI retry %lu\n", (unsigned long)(now / 1000));
            esp_wifi_connect();
        }
    }

    if (snapshot.valid &&
        (uint32_t)(now - snapshot.receivedAt) >= SNAPSHOT_TIMEOUT_MS) {
        uiResetSnapshot(snapshot);
        snapshot.timedOut = true;
        incomingLine = "";
        page = 0;
        gitScrollPx = 0;
        if (screen >= 2) {
            screen = 0;
        }
        dirty = true;
        Serial.println("CLEAR timeout");
    }

    // Плавный переход между экранами: пока идёт анимация, обычная перерисовка
    // не запускается, а новые свайпы игнорируются.
    if (uiSlideActive()) {
        if (!uiSlideStep(tft, now)) {
            // Анимация завершена — обновим кадр свежим снимком.
            lastDrawAt = now;
            dirty = true;
        }
        now = millis();
    }

    uint16_t touchX = 0;
    uint16_t touchY = 0;
    const bool touching = tft.getTouch(&touchX, &touchY);
    if (touching) {
        if (!touchActive) {
            touchActive = true;
            touchHandled = false;
            gitDragActive = false;
            touchStartX = touchX;
            touchStartY = touchY;
            touchLastX = touchX;
            touchLastY = touchY;
            touchStartAt = now;
            gitDragStartScroll = gitScrollPx;
        }
        touchLastX = touchX;
        touchLastY = touchY;
        const bool gitScreen =
            screen >= 2 && (screen - 2) < snapshot.git.repoCount;
        const int deltaX = (int)touchX - (int)touchStartX;
        const int deltaY = (int)touchY - (int)touchStartY;
        const int absX = deltaX < 0 ? -deltaX : deltaX;
        const int absY = deltaY < 0 ? -deltaY : deltaY;
        if (!touchHandled) {
            if (gitScreen && !gitDragActive && absY > absX &&
                absY >= GIT_DRAG_START_PX) {
                // Палец повёл по вертикали — тянем список строк.
                gitDragActive = true;
            }
            if (gitDragActive) {
                // Перетаскивание: содержимое следует за пальцем (вверх —
                // к более новым коммитам, вниз — к более старым).
                const GitRepoInfo& repo = snapshot.git.repos[screen - 2];
                const uint16_t maxScroll = uiGitMaxScrollPx(repo);
                int target = (int)gitDragStartScroll - deltaY;
                if (target < 0) {
                    target = 0;
                }
                if (target > (int)maxScroll) {
                    target = (int)maxScroll;
                }
                if ((uint16_t)target != gitScrollPx) {
                    gitScrollPx = (uint16_t)target;
                    dirty = true;
                }
                lastPageSwitchAt = now;
            } else if ((uint32_t)(now - touchStartAt) >= 30 &&
                       absX >= SWIPE_MIN_PX && absX > absY + 10) {
                touchHandled = true;
                if (!uiSlideActive()) {
                    // Экраны: сессии (0), статистика Go (1), репозитории git (2..).
                    // При двух экранах свайп в любую сторону переключает их;
                    // при большем числе направление следует за пальцем.
                    const uint8_t screens = uiScreenCount(snapshot);
                    uint8_t next;
                    if (screens <= 2 || deltaX < 0) {
                        next = (uint8_t)((screen + 1) % screens);
                    } else {
                        next = (uint8_t)((screen + screens - 1) % screens);
                    }
                    const int8_t dir = deltaX < 0 ? 1 : -1;
                    // Для входящего git-экрана всегда открываем первую строку.
                    const uint8_t targetPage = next >= 2 ? 0 : page;
                    const bool animated = uiSlideStart(
                        snapshot, targetPage, currentWifiUiInfo(),
                        currentServerUiInfo(), now, next, dir,
                        pulseDismissAt
                    );
                    screen = next;
                    if (next >= 2) {
                        gitScrollPx = 0;
                    }
                    lastPageSwitchAt = now;
                    if (!animated) {
                        // Нет второго буфера — переключаем экран мгновенно.
                        dirty = true;
                    }
                    Serial.printf("SCREEN %u\n", (unsigned)(screen + 1));
                }
            }
        }
    } else if (touchActive) {
        touchActive = false;
        const bool wasDrag = gitDragActive;
        gitDragActive = false;
        const int travelX = (int)touchLastX - (int)touchStartX;
        const int travelY = (int)touchLastY - (int)touchStartY;
        const int absTravelX = travelX < 0 ? -travelX : travelX;
        const int absTravelY = travelY < 0 ? -travelY : travelY;
        // Палец дрогнул меньше порога перетаскивания — это тап: случайную
        // микропрокрутку отменяем, чтобы тап-листание не терялось.
        const bool tapLike = !wasDrag ||
            (absTravelX < GIT_DRAG_START_PX &&
             absTravelY < GIT_DRAG_START_PX);
        if (wasDrag && tapLike) {
            gitScrollPx = gitDragStartScroll;
            dirty = true;
        }
        if (!touchHandled && tapLike) {
            const uint32_t duration = now - touchStartAt;
            const int deltaX = (int)touchLastX - (int)touchStartX;
            const int absX = deltaX < 0 ? -deltaX : deltaX;
            if (duration <= 700 && absX < SWIPE_MIN_PX) {
                // Тап: приглушаем пульсацию уже показанных событий
                // (новые события снова запускают анимацию).
                pulseDismissAt = now;
                dirty = true;
                if ((uint32_t)(now - lastTouchAt) >= TOUCH_DEBOUNCE_MS) {
                    if (screen == 0) {
                        lastTouchAt = now;
                        const uint8_t pages = uiPageCount(snapshot);
                        if (pages > 1) {
                            page = (uint8_t)((page + 1) % pages);
                            lastPageSwitchAt = now;
                        }
                    } else if (screen >= 2 &&
                               screen - 2 < snapshot.git.repoCount) {
                        lastTouchAt = now;
                        const GitRepoInfo& repo = snapshot.git.repos[screen - 2];
                        const uint8_t top = uiGitTopRow(repo, gitScrollPx);
                        const uint8_t end = uiGitWindowEnd(repo, top);
                        const uint16_t maxScroll = uiGitMaxScrollPx(repo);
                        // Тап: следующая «страница» строк или возврат к началу.
                        if (end < repo.rowCount && gitScrollPx < maxScroll) {
                            uint16_t target = uiGitRowOffset(repo, end);
                            if (target > maxScroll) {
                                target = maxScroll;
                            }
                            gitScrollPx = target;
                        } else {
                            gitScrollPx = 0;
                        }
                        lastPageSwitchAt = now;
                    }
                }
            }
        }
        touchHandled = false;
    }

    if (screen == 0 && !uiSlideActive() &&
        (uint32_t)(now - lastPageSwitchAt) >= AUTO_PAGE_MS) {
        const uint8_t pages = uiPageCount(snapshot);
        if (pages > 1) {
            page = (uint8_t)((page + 1) % pages);
            dirty = true;
        }
        lastPageSwitchAt = now;
    }

    if (!uiSlideActive()) {
        if (dirty || (uint32_t)(now - lastDrawAt) >= REDRAW_MS) {
            const uint16_t activePage = screen == 0 ? page : gitScrollPx;
            uiDraw(tft, snapshot, activePage, currentWifiUiInfo(),
                   currentServerUiInfo(), now, screen, pulseDismissAt);
            lastDrawAt = now;
            lastPulseAt = now;
            dirty = false;
        } else if (screen == 0 &&
                   (uint32_t)(now - lastPulseAt) >= UI_PULSE_FRAME_MS &&
                   uiPulseNeeded(snapshot, page, screen, now,
                                 pulseDismissAt)) {
            // Частичная перерисовка пульсирующих карточек (~14 кадров/с).
            const uint32_t startedAt = millis();
            uiPulseDraw(tft, snapshot, page, now, pulseDismissAt);
            const uint32_t tookMs = millis() - startedAt;
            lastPulseAt = now;
            ++pulseLogFrames;
            pulseLogMsSum += tookMs;
            if (tookMs > pulseLogMsMax) {
                pulseLogMsMax = tookMs;
            }
            if ((uint32_t)(millis() - pulseLogAt) >= PULSE_LOG_MS) {
                Serial.printf(
                    "PULSE frames=%lu avg=%lu max=%lu ms\n",
                    (unsigned long)pulseLogFrames,
                    (unsigned long)(pulseLogFrames > 0
                        ? pulseLogMsSum / pulseLogFrames : 0),
                    (unsigned long)pulseLogMsMax
                );
                pulseLogAt = millis();
                pulseLogFrames = 0;
                pulseLogMsSum = 0;
                pulseLogMsMax = 0;
            }
        }
    }

    // Лента WS2812: индикация состояния (независимо от экрана и свайпов).
    if ((uint32_t)(now - lastLedAt) >= LED_FRAME_MS) {
        lastLedAt = now;
        updateLeds(now);
    }

    if ((uint32_t)(now - lastAliveAt) >= ALIVE_INTERVAL_MS) {
        Serial.printf("ALIVE %lu\n", (unsigned long)(now / 1000));
        lastAliveAt = now;
    }
    delay(5);
}
