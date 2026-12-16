#pragma once

#include <memory>
#include <mutex>
#include <vector>

#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

#if defined(NOWPLAYING_COVER) && NOWPLAYING_COVER
#include <JPEGDEC.h>
#endif

/**
 * @brief Overlay module that shows the current Home Assistant media_player track.
 *
 * Data is read from the HA REST API (/api/states/<entity_id>).  The module is
 * intentionally independent from the Yandex cloud: the HA Yandex.Station
 * integration already maintains the local connection and the OAuth session.
 *
 * Layout: 64x64 cover on the left, title/artist/time on the right, progress
 * bar at the bottom.  Cover decoding is enabled only for the 16 MB build.
 */
class NowPlayingModule : public GenericModule {
    static constexpr uint16_t COVER_SIZE = 40;
    static constexpr uint16_t COVER_Y    = 12;
    static constexpr uint16_t TEXT_X     = COVER_SIZE + 2;
    static constexpr uint16_t TEXT_Y     = 10;
    static constexpr uint16_t TEXT_W     = 128 - TEXT_X;
    static constexpr uint16_t TEXT_H     = 44;
    static constexpr uint16_t CLOCK_W    = 40;
    static constexpr uint16_t CLOCK_H    = 11;
    static constexpr uint16_t CLOCK_SRC_H = 7;

    // configuration
    String _ha_url;
    String _ha_token;
    String _entity;
    bool _cover_enabled{true};
    bool _use_proxy{true};
    bool _scroll{true};
    uint8_t _font{0};
    uint16_t _color{0xFFFF};
    uint8_t _alpha{128};
    uint16_t _poll_ms{2000};
    uint8_t _line_gap{9};
    uint16_t _clock_color{0xFFFF};
    int16_t _clock_x{4};
    int16_t _clock_y{0};

    // current track state (protected by _mtx)
    mutable std::mutex _mtx;
    String _title;
    String _artist;
    String _cover_key;
    double _position{0};
    double _duration{0};
    uint32_t _pos_ms{0};
    bool _playing{false};
    bool _paused{false};
    float _volume{-1.0f};
    bool _auto_mode{false};
    bool _auto_hidden{false};
    bool _saved_clock{false};
    bool _saved_tetris{false};
    bool _saved_pixelclock{false};
    uint32_t _paused_since{0};
    bool _active{false};
    uint32_t _title_ms{0};
    uint32_t _artist_ms{0};

    // cover
    std::unique_ptr<uint16_t[]> _cover_buf;
    bool _cover_ready{false};
#if defined(NOWPLAYING_COVER) && NOWPLAYING_COVER
    uint16_t* _dec_buf{nullptr};
    int _dec_w{0};
    int _dec_h{0};
#endif

    // overlay
    overlay_cb_t _cb{};
    bool _attached{false};
    std::unique_ptr<Arduino_Canvas_Mono> _mask;
    std::unique_ptr<Arduino_Canvas_Mono> _clock_src;
    std::unique_ptr<Arduino_Canvas_Mono> _clock_mask;

    // background HTTP task
    TaskHandle_t _task{nullptr};
    volatile bool _run{false};

    void _run_task();
    void _poll();
    void _fetch_cover(const String& url);
    bool _http_get(const String& url, const String& bearer, String* text, std::vector<uint8_t>* bin);
    void _draw(LedFB_GFX* gfx);
    void _load_token_nvs();
    void _save_token_nvs();
    void _load_auto_nvs();
    void _save_auto_nvs();
    void _restore_clocks();
    void _check_pause_timeout();
    void _ensure_mask();
    static void _task_entry(void* arg);
#if defined(NOWPLAYING_COVER) && NOWPLAYING_COVER
    static int _jpeg_draw_cb(JPEGDRAW* pDraw);
#endif
    static bool _has_non_ascii(const String& s);
    static String _resolve_url(const String& url, const String& base);
    static void _fmt_time(String& out, double seconds);
    const uint8_t* _pick_font(const String& text) const;
    int16_t _text_width(const String& text, const uint8_t* font) const;

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    NowPlayingModule();
    ~NowPlayingModule() override;

    void start() override;
    void stop() override;
};
