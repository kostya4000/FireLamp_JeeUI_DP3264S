#include "mod_nowplaying.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <utility>
#include <vector>

#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_handle.hpp>

#include "fonts.h"
#include "log.h"
#include "gfx_helpers.hpp"

extern ModuleManager zookeeper;

namespace {
constexpr const char* K_HA_URL   = "ha_url";
constexpr const char* K_TOKEN    = "ha_token";
constexpr const char* K_ENTITY   = "entity";
constexpr const char* K_COVER    = "cover";
constexpr const char* K_PROXY    = "use_proxy";
constexpr const char* K_SCROLL   = "scroll";
constexpr const char* K_FONT     = "font";
constexpr const char* K_COLOR    = "color";
constexpr const char* K_ALPHA    = "alpha";
constexpr const char* K_POLL_MS  = "poll_ms";
constexpr const char* K_TOKEN_SET= "token_set";

constexpr const char* NVS_KEY_TOKEN = "ha_token";

constexpr int CLOCK_SHIFT_UP = 3;

constexpr uint8_t SPEAKER_ICON[7] = {
    0x04, 0x0C, 0x1C, 0x3C, 0x1C, 0x0C, 0x04
};
} // namespace


NowPlayingModule::NowPlayingModule() : GenericModule(T_nowplaying, true) {
}

NowPlayingModule::~NowPlayingModule() {
    stop();
}

void NowPlayingModule::_ensure_mask() {
    if (_mask) return;
    auto mask = std::make_unique<Arduino_Canvas_Mono>(TEXT_W, TEXT_H, nullptr);
    if (!mask->begin() || !mask->getFramebuffer()) {
        LOGE(T_nowplaying, println, "text canvas allocation failed");
        return;
    }
    mask->setUTF8Print(true);
    mask->setTextWrap(false);
    _mask = std::move(mask);

    if (!_clock_src) {
        auto src = std::make_unique<Arduino_Canvas_Mono>(CLOCK_W, CLOCK_SRC_H, nullptr);
        if (src->begin() && src->getFramebuffer()) {
            src->setUTF8Print(true);
            src->setTextWrap(false);
            _clock_src = std::move(src);
        }
    }
    if (!_clock_mask) {
        auto clk = std::make_unique<Arduino_Canvas_Mono>(CLOCK_W, CLOCK_H, nullptr);
        if (clk->begin() && clk->getFramebuffer()) {
            clk->setUTF8Print(true);
            clk->setTextWrap(false);
            _clock_mask = std::move(clk);
        }
    }
}

void NowPlayingModule::_load_token_nvs() {
    esp_err_t err;
    auto handle = nvs::open_nvs_handle(T_nowplaying, NVS_READONLY, &err);
    if (err != ESP_OK) return;

    size_t len = 0;
    if (handle->get_item_size(nvs::ItemType::SZ, NVS_KEY_TOKEN, len) != ESP_OK || !len)
        return;

    std::vector<char> buf(len);
    if (handle->get_string(NVS_KEY_TOKEN, buf.data(), len) == ESP_OK)
        _ha_token = buf.data();
}

void NowPlayingModule::_save_token_nvs() {
    if (_ha_token.isEmpty()) return;

    esp_err_t err;
    auto handle = nvs::open_nvs_handle(T_nowplaying, NVS_READWRITE, &err);
    if (err != ESP_OK) {
        LOGW(T_nowplaying, printf, "NVS open failed: %s\n", esp_err_to_name(err));
        return;
    }
    if (handle->set_string(NVS_KEY_TOKEN, _ha_token.c_str()) == ESP_OK)
        handle->commit();
}

void NowPlayingModule::_save_auto_nvs() {
    esp_err_t err;
    auto handle = nvs::open_nvs_handle(T_nowplaying, NVS_READWRITE, &err);
    if (err != ESP_OK) return;
    handle->set_item("saved_clock", (uint8_t)_saved_clock);
    handle->set_item("saved_tetris", (uint8_t)_saved_tetris);
    handle->set_item("saved_pixelclock", (uint8_t)_saved_pixelclock);
    handle->commit();
}

void NowPlayingModule::_load_auto_nvs() {
    uint8_t clk = 0, tet = 0, pc = 0;
    esp_err_t err;
    auto handle = nvs::open_nvs_handle(T_nowplaying, NVS_READONLY, &err);
    if (err == ESP_OK) {
        handle->get_item("saved_clock", clk);
        handle->get_item("saved_tetris", tet);
        handle->get_item("saved_pixelclock", pc);
    }
    _saved_clock = clk;
    _saved_tetris = tet;
    _saved_pixelclock = pc;
    _auto_mode = clk || tet || pc;
}

void NowPlayingModule::load_cfg(JsonVariantConst cfg) {
    std::lock_guard<std::mutex> lock(_mtx);

    const String old_entity = _entity;

    if (cfg[K_HA_URL].is<const char*>())
        _ha_url = cfg[K_HA_URL].as<const char*>();
    if (cfg[K_ENTITY].is<const char*>())
        _entity = cfg[K_ENTITY].as<const char*>();

    const char* token = cfg[K_TOKEN] | "";
    if (token && *token) {
        _ha_token = token;
        _save_token_nvs();
    } else if (_ha_token.isEmpty()) {
        _load_token_nvs();
    }
    _load_auto_nvs();

    #if defined(NOWPLAYING_COVER) && NOWPLAYING_COVER
    _cover_enabled = cfg[K_COVER] | _cover_enabled;
    #else
    _cover_enabled = false;
    #endif
    _use_proxy = cfg[K_PROXY] | _use_proxy;
    _scroll = cfg[K_SCROLL] | _scroll;
    _font = (uint8_t)(cfg[K_FONT] | _font);
    if (_font >= fonts.size()) _font = 0;
    _color = (uint16_t)(cfg[K_COLOR] | _color);
    _alpha = (uint8_t)(cfg[K_ALPHA] | _alpha);
    _poll_ms = (uint16_t)(cfg[K_POLL_MS] | _poll_ms);
    if (_poll_ms < 1000) _poll_ms = 1000;
    if (_poll_ms > 10000) _poll_ms = 10000;

    _line_gap = (uint8_t)(cfg["line_gap"] | _line_gap);
    if (_line_gap < 6) _line_gap = 6;
    if (_line_gap > 14) _line_gap = 14;
    _clock_color = (uint16_t)(cfg["clock_color"] | _clock_color);
    _clock_x = (int16_t)(cfg["clock_x"] | _clock_x);
    _clock_y = (int16_t)(cfg["clock_y"] | _clock_y);
    if (_clock_x < 0) _clock_x = 0;
    if (_clock_x > (int16_t)(128 - CLOCK_W)) _clock_x = 128 - CLOCK_W;
    if (_clock_y < 0) _clock_y = 0;
    if (_clock_y > (int16_t)(64 - CLOCK_H)) _clock_y = 64 - CLOCK_H;

    if (_entity != old_entity) {
        _cover_key = "";
        _cover_ready = false;
        _cover_buf.reset();
        _active = false;
    }

    _ensure_mask();
}

void NowPlayingModule::generate_cfg(JsonVariant cfg) const {
    std::lock_guard<std::mutex> lock(_mtx);
    cfg[K_HA_URL] = _ha_url;
    cfg[K_ENTITY] = _entity;
    cfg[K_COVER] = _cover_enabled;
    cfg[K_PROXY] = _use_proxy;
    cfg[K_SCROLL] = _scroll;
    cfg[K_FONT] = _font;
    cfg[K_COLOR] = _color;
    cfg[K_ALPHA] = _alpha;
    cfg[K_POLL_MS] = _poll_ms;
    cfg["line_gap"] = _line_gap;
    cfg["clock_color"] = _clock_color;
    cfg["clock_x"] = _clock_x;
    cfg["clock_y"] = _clock_y;
    cfg[K_TOKEN_SET] = !_ha_token.isEmpty();
    // The token is intentionally not written here. It lives in NVS and can
    // be replaced from the module page by entering a new value.
}

void NowPlayingModule::start() {
    _ensure_mask();

    if (!_attached) {
        _cb.id = (uint32_t)(uintptr_t)this;
        _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
        display.attachOverlay(_cb);
        _attached = true;
    }

    if (!_task) {
        _run = true;
        if (xTaskCreatePinnedToCore(_task_entry, "nowplaying", 32768, this, 1, &_task, 1) != pdPASS) {
            _task = nullptr;
            _run = false;
            LOGE(T_nowplaying, println, "failed to create HTTP task");
        }
    }
    LOGI(T_nowplaying, println, "now playing overlay attached");
}

void NowPlayingModule::stop() {
    _run = false;

    for (int i = 0; i < 20 && _task; ++i)
        vTaskDelay(pdMS_TO_TICKS(100));

    if (_task) {
        vTaskDelete(_task);
        _task = nullptr;
    }

    if (_attached) {
        display.detachOverlay(_cb.id);
        _attached = false;
    }

    {
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
    }
    LOGI(T_nowplaying, println, "now playing overlay detached");
}

void NowPlayingModule::_task_entry(void* arg) {
    static_cast<NowPlayingModule*>(arg)->_run_task();
}

void NowPlayingModule::_run_task() {
    while (_run) {
        _poll();

        uint16_t interval;
        {
            std::lock_guard<std::mutex> lock(_mtx);
            interval = _poll_ms;
        }
        for (uint16_t waited = 0; _run && waited < interval; waited += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
            _check_pause_timeout();
        }
    }

    _task = nullptr;
    vTaskDelete(nullptr);
}

String NowPlayingModule::_resolve_url(const String& url, const String& base) {
    if (url.startsWith("http://") || url.startsWith("https://"))
        return url;

    String b = base;
    if (b.endsWith("/")) b.remove(b.length() - 1);

    if (url.startsWith("/")) return b + url;
    return b + "/" + url;
}

void NowPlayingModule::_restore_clocks() {
    const bool clk = _saved_clock;
    const bool tet = _saved_tetris;
    const bool pc = _saved_pixelclock;
    _saved_clock = false;
    _saved_tetris = false;
    _saved_pixelclock = false;
    _auto_mode = false;
    _paused_since = 0;
    _save_auto_nvs();
    if (clk) zookeeper.start(T_clock);
    if (tet) zookeeper.start(T_tetrisclock);
    if (pc) zookeeper.start(T_pixelclock);
}

void NowPlayingModule::_check_pause_timeout() {
    bool restore = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        if (!_paused_since || _auto_hidden) return;
        if (millis() - _paused_since <= 10000) return;
        _auto_hidden = true;
        _paused_since = 0;
        restore = _auto_mode;
    }
    if (restore) _restore_clocks();
}

bool NowPlayingModule::_http_get(const String& url, const String& bearer, String* text, std::vector<uint8_t>* bin) {
    if (!url.startsWith("http://")) return false;

    String rest = url.substring(7);
    int slash = rest.indexOf('/');
    String hostport = slash >= 0 ? rest.substring(0, slash) : rest;
    String path = slash >= 0 ? rest.substring(slash) : String("/");

    String host = hostport;
    uint16_t port = 80;
    int colon = hostport.lastIndexOf(':');
    if (colon > 0) {
        host = hostport.substring(0, colon);
        int p = hostport.substring(colon + 1).toInt();
        if (p > 0 && p < 65536) port = (uint16_t)p;
    }
    if (host.isEmpty()) return false;

    WiFiClient client;
    client.setTimeout(5000);
    if (!client.connect(host.c_str(), port, 3000)) {
        client.stop();
        return false;
    }

    client.print("GET "); client.print(path); client.println(" HTTP/1.0");
    client.print("Host: "); client.println(hostport);
    if (bearer.length()) {
        client.print("Authorization: Bearer "); client.println(bearer);
    }
    client.println("Connection: close");
    client.println();

    String status = client.readStringUntil('\n');
    status.trim();
    int sp = status.indexOf(' ');
    int code = sp >= 0 ? status.substring(sp + 1).toInt() : 0;

    long content_length = -1;
    bool chunked = false;
    while (client.connected() || client.available()) {
        String line = client.readStringUntil('\n');
        line.trim();
        if (!line.length()) break;
        String lower = line;
        lower.toLowerCase();
        if (lower.startsWith("content-length:"))
            content_length = line.substring(15).toInt();
        else if (lower.startsWith("transfer-encoding:") && lower.indexOf("chunked") >= 0)
            chunked = true;
    }

    if (code != 200) {
        client.stop();
        return false;
    }

    std::vector<uint8_t> body;
    if (content_length >= 0) {
        body.resize((size_t)content_length);
        size_t got = 0;
        uint32_t last_data = millis();
        while (got < body.size() && (client.connected() || client.available())) {
            int n = client.read(body.data() + got, body.size() - got);
            if (n > 0) {
                got += n;
                last_data = millis();
            } else {
                if (millis() - last_data > 5000) break;
                vTaskDelay(pdMS_TO_TICKS(1));
            }
        }
        body.resize(got);
    } else if (chunked) {
        while (client.connected() || client.available()) {
            String szline = client.readStringUntil('\n');
            szline.trim();
            if (!szline.length()) continue;
            long sz = strtol(szline.c_str(), nullptr, 16);
            if (sz <= 0) break;
            size_t start = body.size();
            body.resize(start + (size_t)sz);
            size_t got = client.readBytes(body.data() + start, (size_t)sz);
            body.resize(start + got);
            client.readStringUntil('\n');
        }
    } else {
        uint8_t buf[512];
        while (client.connected() || client.available()) {
            int n = client.read(buf, sizeof(buf));
            if (n <= 0) {
                vTaskDelay(pdMS_TO_TICKS(1));
                continue;
            }
            body.insert(body.end(), buf, buf + n);
            if (body.size() > 300000) break;
        }
    }
    client.stop();

    if (bin) {
        *bin = std::move(body);
    } else if (text) {
        text->reserve(body.size());
        for (uint8_t c : body) *text += (char)c;
    }
    return true;
}

void NowPlayingModule::_poll() {
    String url;
    String token;
    String entity;
    bool proxy;
    bool cover;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        url = _ha_url;
        token = _ha_token;
        entity = _entity;
        proxy = _use_proxy;
        cover = _cover_enabled;
    }

    url.trim();
    if (url.isEmpty() || token.isEmpty() || entity.isEmpty()) {
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        return;
    }

    if (WiFi.status() != WL_CONNECTED) {
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        return;
    }

    String api = url;
    if (api.endsWith("/")) api.remove(api.length() - 1);
    api += "/api/states/";
    api += entity;

    if (api.startsWith("https://")) {
        LOGW(T_nowplaying, println, "HTTPS is not supported; use HA over HTTP");
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        return;
    }

    String payload;
    if (!_http_get(api, token, &payload, nullptr)) {
        LOGW(T_nowplaying, println, "HA state request failed");
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload);
    if (err) {
        LOGW(T_nowplaying, printf, "HA JSON parse failed: %s\n", err.c_str());
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        return;
    }

    const char* state = doc["state"] | "";
    JsonObjectConst attrs = doc["attributes"];
    String title = attrs["media_title"] | "";
    String artist = attrs["media_artist"] | "";
    double position = attrs["media_position"] | 0.0;
    double duration = attrs["media_duration"] | 0.0;
    float volume = attrs["volume_level"] | -1.0f;

    bool playing = strcmp(state, "playing") == 0;
    bool paused = strcmp(state, "paused") == 0;
    bool active = (playing || paused) && title.length();

    // Auto-switch: while music plays, hide the clock/Tetris modules and show
    // this overlay. After a pause longer than 10 seconds, restore them.
    if (playing && title.length()) {
        {
            std::lock_guard<std::mutex> lock(_mtx);
            _auto_hidden = false;
            _paused_since = 0;
        }
        if (!_auto_mode) {
            const bool clk = zookeeper.getModuleStatus(T_clock);
            const bool tet = zookeeper.getModuleStatus(T_tetrisclock);
            const bool pc = zookeeper.getModuleStatus(T_pixelclock);
            if (clk || tet || pc) {
                _saved_clock = clk;
                _saved_tetris = tet;
                _saved_pixelclock = pc;
                _auto_mode = true;
                _save_auto_nvs();
                if (clk) zookeeper.stop(T_clock);
                if (tet) zookeeper.stop(T_tetrisclock);
                if (pc) zookeeper.stop(T_pixelclock);
            }
        }
    } else if (paused) {
        std::lock_guard<std::mutex> lock(_mtx);
        if (!_auto_hidden && !_paused_since)
            _paused_since = millis();
    } else {
        bool restore;
        {
            std::lock_guard<std::mutex> lock(_mtx);
            restore = _auto_mode;
            _auto_hidden = true;
            _paused_since = 0;
        }
        if (restore) _restore_clocks();
    }

    String cover_key = attrs["entity_picture"] | "";
    if (cover_key.isEmpty()) cover_key = attrs["media_content_id"] | "";
    if (cover_key.isEmpty()) cover_key = title;

    String cover_url;
    if (proxy) cover_url = attrs["entity_picture_local"] | "";
    if (cover_url.isEmpty()) cover_url = attrs["entity_picture"] | "";
    cover_url = _resolve_url(cover_url, url);

    bool fetch_cover = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        if (title != _title) {
            _title = title;
            _title_ms = millis();
        }
        if (artist != _artist) {
            _artist = artist;
            _artist_ms = millis();
        }
        _playing = playing;
        _paused = paused;
        _active = active && !_auto_hidden;
        _position = position;
        _duration = duration;
        _volume = volume;
        _pos_ms = millis();

        if (active && cover && !cover_url.isEmpty() && cover_key != _cover_key) {
            _cover_key = cover_key;
            fetch_cover = true;
        }
    }

    if (fetch_cover)
        _fetch_cover(cover_url);
}

#if defined(NOWPLAYING_COVER) && NOWPLAYING_COVER
int NowPlayingModule::_jpeg_draw_cb(JPEGDRAW* pDraw) {
    auto* self = static_cast<NowPlayingModule*>(pDraw->pUser);
    if (!self || !self->_dec_buf || !pDraw->pPixels) return 0;

    const int stride = pDraw->iWidth;
    const int cols = pDraw->iWidthUsed > 0 ? pDraw->iWidthUsed : pDraw->iWidth;

    for (int row = 0; row < pDraw->iHeight; ++row) {
        const int y = pDraw->y + row;
        if (y < 0 || y >= self->_dec_h) continue;
        for (int col = 0; col < cols; ++col) {
            const int x = pDraw->x + col;
            if (x < 0 || x >= self->_dec_w) continue;
            self->_dec_buf[(size_t)y * self->_dec_w + x] =
                pDraw->pPixels[(size_t)row * stride + col];
        }
    }
    return 1;
}
#endif

void NowPlayingModule::_fetch_cover(const String& url) {
    #if !defined(NOWPLAYING_COVER) || !NOWPLAYING_COVER
    (void)url;
    return;
    #else
    if (url.isEmpty()) return;

    if (url.startsWith("https://")) {
        LOGW(T_nowplaying, println, "HTTPS cover is not supported; enable HA proxy");
        return;
    }

    std::vector<uint8_t> data;
    if (!_http_get(url, "", nullptr, &data)) {
        LOGW(T_nowplaying, println, "cover download failed");
        return;
    }
    if (data.empty()) {
        LOGW(T_nowplaying, println, "cover download is empty");
        return;
    }

    JPEGDEC jpeg;
    if (!jpeg.openRAM(data.data(), (int)data.size(), _jpeg_draw_cb)) {
        LOGW(T_nowplaying, println, "JPEG open failed");
        return;
    }
    // openRAM() zeroes JPEGIMAGE, so the user pointer must be set afterwards.
    jpeg.setUserPointer(this);
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);

    const int w = jpeg.getWidth();
    const int h = jpeg.getHeight();
    int scale = JPEG_SCALE_QUARTER;
    int div = 4;
    if (w / 4 > 160 || h / 4 > 160) {
        scale = JPEG_SCALE_EIGHTH;
        div = 8;
    }

    const int sw = w / div;
    const int sh = h / div;
    if (sw < 1 || sh < 1 || sw > 160 || sh > 160) {
        jpeg.close();
        return;
    }

    std::vector<uint16_t> tmp((size_t)sw * sh);
    _dec_buf = tmp.data();
    _dec_w = sw;
    _dec_h = sh;
    int ok = jpeg.decode(0, 0, scale);
    _dec_buf = nullptr;
    jpeg.close();

    if (!ok) {
        LOGW(T_nowplaying, println, "JPEG decode failed");
        return;
    }

    auto out = std::unique_ptr<uint16_t[]>(new uint16_t[COVER_SIZE * COVER_SIZE]);
    const int side = std::min(sw, sh);
    const int ox = (sw - side) / 2;
    const int oy = (sh - side) / 2;

    for (int y = 0; y < COVER_SIZE; ++y) {
        const int sy = oy + (y * side) / COVER_SIZE;
        for (int x = 0; x < COVER_SIZE; ++x) {
            const int sx = ox + (x * side) / COVER_SIZE;
            out[(size_t)y * COVER_SIZE + x] = tmp[(size_t)sy * sw + sx];
        }
    }

    {
        std::lock_guard<std::mutex> lock(_mtx);
        _cover_buf.swap(out);
        _cover_ready = true;
    }
    #endif
}

bool NowPlayingModule::_has_non_ascii(const String& s) {
    for (size_t i = 0; i < s.length(); ++i)
        if ((uint8_t)s[i] >= 0x80) return true;
    return false;
}

const uint8_t* NowPlayingModule::_pick_font(const String& text) const {
    uint8_t fi = _font;
    if (fi >= fonts.size()) fi = 0;
    if (_has_non_ascii(text) && !(fi == 0 || fi == 1 || fi == 2 || fi == 20))
        fi = 0;
    return fonts[fi];
}

int16_t NowPlayingModule::_text_width(const String& text, const uint8_t* font) const {
    if (!_mask || !font) return 0;
    _mask->setFont(font);
    int16_t x1, y1;
    uint16_t w, h;
    _mask->getTextBounds(text.c_str(), 0, 0, &x1, &y1, &w, &h);
    return (int16_t)w;
}

void NowPlayingModule::_fmt_time(String& out, double seconds) {
    int total = (int)(seconds + 0.5);
    if (total < 0) total = 0;
    char buf[20];
    if (total >= 3600)
        snprintf(buf, sizeof(buf), "%d:%02d:%02d", total / 3600, (total / 60) % 60, total % 60);
    else
        snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    out = buf;
}

void NowPlayingModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    std::lock_guard<std::mutex> lock(_mtx);
    if (!_active || _auto_hidden || !_mask || !_mask->getFramebuffer()) return;

    if (_cover_ready && _cover_buf)
        gfx->Arduino_GFX::draw16bitRGBBitmap(0, COVER_Y, _cover_buf.get(), COVER_SIZE, COVER_SIZE);
    else
        gfxh::fillRect(gfx, 0, COVER_Y, COVER_SIZE, COVER_SIZE, 0x0000);

    _mask->fillScreen(0);

    const uint8_t* text_font = _pick_font(_artist + _title);
    _mask->setFont(text_font);
    _mask->setTextColor(0xFFFF);

    // Artist first, track title directly below it (tight line spacing).
    // Long lines enter from the right like the ticker; short lines stay static.
    int16_t ax = 0;
    int16_t aw = _text_width(_artist, text_font);
    if (_scroll && aw > TEXT_W) {
        uint32_t span = (uint32_t)TEXT_W + (uint32_t)aw + 16;
        uint32_t p = ((millis() - _artist_ms) / 80) % span;
        ax = (int16_t)TEXT_W - (int16_t)p;
    }
    _mask->setCursor(ax, 9);
    _mask->print(_artist);

    int16_t tx = 0;
    int16_t tw = _text_width(_title, text_font);
    if (_scroll && tw > TEXT_W) {
        uint32_t span = (uint32_t)TEXT_W + (uint32_t)tw + 16;
        uint32_t p = ((millis() - _title_ms) / 60) % span;
        tx = (int16_t)TEXT_W - (int16_t)p;
    }
    _mask->setCursor(tx, 9 + _line_gap);
    _mask->print(_title);

    String cur, total, times;
    _fmt_time(cur, _position);
    times = cur;
    if (_duration > 0) {
        _fmt_time(total, _duration);
        times += "/";
        times += total;
    }
    _mask->setFont(fonts[5]);   // compact 3x7 font for digits
    int16_t time_w = _text_width(times, fonts[5]);
    _mask->setCursor(0, 30);
    _mask->print(times);

    // Speaker icon and current HA volume right after the playback time.
    int16_t icon_x = time_w + 8;
    if (icon_x > TEXT_W - 22) icon_x = TEXT_W - 22;
    if (icon_x < 0) icon_x = 0;
    _mask->drawBitmap(icon_x, 23, SPEAKER_ICON, 7, 7, 0xFFFF);
    _mask->fillRect(icon_x, 25, 2, 3, 0xFFFF);
    String vol;
    if (_volume >= 0.0f) {
        int lvl = (int)(_volume * 10.0f + 0.5f);
        if (lvl < 1) lvl = 1;
        if (lvl > 10) lvl = 10;
        vol = String(lvl);
    } else {
        vol = "--";
    }
    _mask->setFont(fonts[5]);
    _mask->setCursor(icon_x + 9, 30);
    _mask->print(vol);

    // Play/pause state icon to the left of the progress bar.
    if (_paused) {
        _mask->fillRect(0, 35, 2, 7, 0xFFFF);
        _mask->fillRect(4, 35, 2, 7, 0xFFFF);
    } else {
        for (int i = 0; i < 7; ++i) {
            int wdt = 1 + std::min(i, 6 - i);
            _mask->fillRect(0, 35 + i, wdt, 1, 0xFFFF);
        }
    }

    if (_duration > 0) {
        double pos = _position;
        if (_playing) pos += (millis() - _pos_ms) / 1000.0;
        if (pos < 0) pos = 0;
        if (pos > _duration) pos = _duration;
        int bar = (int)(pos * (TEXT_W - 8) / _duration);
        if (bar > 0)
            _mask->fillRect(8, 37, bar, 3, 0xFFFF);
    }

    gfx->drawBitmap_bgfade(TEXT_X, TEXT_Y, _mask->getFramebuffer(),
                           TEXT_W, TEXT_H, _color, _alpha);

    // Current time and date in the left top corner, above the cover.
    if (_clock_src && _clock_src->getFramebuffer() &&
        _clock_mask && _clock_mask->getFramebuffer()) {
        time_t now = time(nullptr);
        struct tm tmv;
        localtime_r(&now, &tmv);
        char clk[24];
        snprintf(clk, sizeof(clk), "%02d:%02d %02d.%02d",
                 tmv.tm_hour, tmv.tm_min, tmv.tm_mday, tmv.tm_mon + 1);

        _clock_src->fillScreen(0);
        _clock_src->setFont(fonts[5]);
        _clock_src->setTextColor(0xFFFF);
        _clock_src->setCursor(0, CLOCK_SRC_H);
        _clock_src->print(clk);

        _clock_mask->fillScreen(0);
        const uint8_t* src = _clock_src->getFramebuffer();
        const int src_w = (CLOCK_W + 7) / 8;
        for (int y = 0; y < CLOCK_H; ++y) {
            int sy = (y + CLOCK_SHIFT_UP) * CLOCK_SRC_H / CLOCK_H;
            if (sy >= CLOCK_SRC_H) continue;
            for (int x = 0; x < CLOCK_W; ++x) {
                if (src[sy * src_w + (x / 8)] & (0x80 >> (x & 7)))
                    _clock_mask->writePixel(x, y, 0xFFFF);
            }
        }
        gfx->drawBitmap_bgfade(_clock_x, _clock_y, _clock_mask->getFramebuffer(),
                               CLOCK_W, CLOCK_H, _clock_color, _alpha);
    }
}
