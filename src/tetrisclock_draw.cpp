#include "tetrisclock_draw.hpp"

namespace TetrisClock {

// цвета в RGB565 (как в оригинальном проекте)
static constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b){
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
static const uint16_t TCOLS[8] = {
    rgb565(255,0,0), rgb565(0,255,0), rgb565(48,73,255), rgb565(255,255,255),
    rgb565(255,255,0), rgb565(0,255,255), rgb565(255,0,255), rgb565(255,96,0)
};
// Tetromino colors for the blinking colon: magenta, cyan, yellow, orange,
// green, red, blue (no white).
static const uint8_t TDOT_COLORS[7] = {6, 5, 4, 7, 1, 0, 2};

// Сгенерировано из https://github.com/kostya4000/tetris_time (numbers.h)
struct TetrPiece { uint8_t type; uint8_t color; int8_t x; int8_t y; int8_t rot; };
static const TetrPiece TP_0[] = {
    {2,5,4,16,0}, {4,7,2,16,1}, {3,4,0,16,1}, {6,6,1,16,1}, {5,1,4,14,0}, {6,6,0,13,3}, {5,1,4,12,0},
    {5,1,0,11,0}, {6,6,4,10,1}, {6,6,0,9,1}, {5,1,1,8,1}, {2,5,3,8,3},
};
static const TetrPiece TP_1[] = {
    {2,5,2,16,0}, {3,4,2,15,1}, {3,4,3,13,3}, {2,5,2,11,2}, {0,0,2,8,0},
};
static const TetrPiece TP_2[] = {
    {0,0,4,16,0}, {3,4,0,16,1}, {1,2,1,16,3}, {1,2,1,15,0}, {3,4,1,12,2}, {1,2,0,12,1}, {2,5,3,12,3},
    {0,0,4,10,0}, {3,4,1,8,0}, {2,5,3,8,3}, {1,2,0,8,1},
};
static const TetrPiece TP_3[] = {
    {1,2,3,16,3}, {2,5,0,16,1}, {3,4,1,15,2}, {0,0,4,14,0}, {3,4,1,12,2}, {1,2,0,12,1}, {3,4,5,12,3},
    {2,5,3,11,0}, {3,4,1,8,0}, {1,2,0,8,1}, {2,5,3,8,3},
};
static const TetrPiece TP_4[] = {
    {0,0,4,16,0}, {0,0,4,14,0}, {3,4,1,12,0}, {1,2,0,12,1}, {2,5,0,10,0}, {2,5,3,12,3}, {3,4,4,10,3},
    {2,5,0,9,2}, {3,4,5,10,1},
};
static const TetrPiece TP_5[] = {
    {0,0,0,16,0}, {2,5,2,16,1}, {2,5,3,15,0}, {3,4,5,16,1}, {3,4,1,12,0}, {1,2,0,12,1}, {2,5,3,12,3},
    {0,0,0,10,0}, {3,4,1,8,2}, {1,2,0,8,1}, {2,5,3,8,3},
};
static const TetrPiece TP_6[] = {
    {2,5,0,16,1}, {5,1,2,16,1}, {6,6,0,15,3}, {6,6,4,16,3}, {5,1,4,14,0}, {3,4,1,12,2}, {2,5,0,13,2},
    {3,4,2,11,0}, {0,0,0,10,0}, {3,4,1,8,0}, {1,2,0,8,1}, {2,5,3,8,3},
};
static const TetrPiece TP_7[] = {
    {0,0,4,16,0}, {1,2,4,14,0}, {3,4,5,13,1}, {2,5,4,11,2}, {3,4,1,8,2}, {2,5,3,8,3}, {1,2,0,8,1},
};
static const TetrPiece TP_8[] = {
    {3,4,1,16,0}, {6,6,0,16,1}, {3,4,5,16,1}, {1,2,2,15,3}, {4,7,0,14,0}, {1,2,1,12,3}, {6,6,4,13,1},
    {2,5,0,11,1}, {4,7,0,10,0}, {4,7,4,11,0}, {5,1,0,8,1}, {5,1,2,8,1}, {1,2,4,9,2},
};
static const TetrPiece TP_9[] = {
    {0,0,0,16,0}, {3,4,2,16,0}, {1,2,2,15,3}, {1,2,4,15,2}, {3,4,1,12,2}, {3,4,5,12,3}, {5,1,0,12,0},
    {1,2,2,11,3}, {5,1,4,9,0}, {6,6,0,10,1}, {5,1,0,8,1}, {6,6,2,8,2},
};
static const TetrPiece* const TP_DATA[10] = { TP_0,TP_1,TP_2,TP_3,TP_4,TP_5,TP_6,TP_7,TP_8,TP_9 };
static const uint8_t TP_SIZE[10] = {
    sizeof(TP_0)/sizeof(TP_0[0]), sizeof(TP_1)/sizeof(TP_1[0]),
    sizeof(TP_2)/sizeof(TP_2[0]), sizeof(TP_3)/sizeof(TP_3[0]),
    sizeof(TP_4)/sizeof(TP_4[0]), sizeof(TP_5)/sizeof(TP_5[0]),
    sizeof(TP_6)/sizeof(TP_6[0]), sizeof(TP_7)/sizeof(TP_7[0]),
    sizeof(TP_8)/sizeof(TP_8[0]), sizeof(TP_9)/sizeof(TP_9[0])
};

struct DrawCtx { int sx, sy; };

template <typename Plot>
static inline void tpx(Plot& plot, const DrawCtx& cs, int gx, int gy, int x, int y, uint16_t c, int W, int H){
    if (x < 0 || y < 0) return;
    int sx = gx + x * cs.sx;
    int sy = gy + (y - 8) * cs.sy;
    for (int dy = 0; dy < cs.sy; ++dy) {
        int py = sy + dy;
        if (py < 0 || py >= H) continue;
        for (int dx = 0; dx < cs.sx; ++dx) {
            int px = sx + dx;
            if (px >= 0 && px < W)
                plot(px, py, c);
        }
    }
}

template <typename Plot>
static void tshape(Plot& plot, const DrawCtx& cs, int gx, int gy, int type, uint16_t c, int x, int y, int rot, int W, int H){
    if (type == 0){
        tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H);
    } else if (type == 1){
        if (rot==0){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); }
        if (rot==1){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+2,y-1,c,W,H); }
        if (rot==2){ tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-2,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); }
        if (rot==3){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y-1,c,W,H); }
    } else if (type == 2){
        if (rot==0){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-2,c,W,H); }
        if (rot==1){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); }
        if (rot==2){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); tpx(plot,cs,gx,gy,x+1,y-2,c,W,H); }
        if (rot==3){ tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+2,y-1,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); }
    } else if (type == 3){
        if (rot==0 || rot==2){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); tpx(plot,cs,gx,gy,x+3,y,c,W,H); }
        if (rot==1 || rot==3){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); tpx(plot,cs,gx,gy,x,y-3,c,W,H); }
    } else if (type == 4){
        if (rot==0 || rot==2){ tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); }
        if (rot==1 || rot==3){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+2,y-1,c,W,H); }
    } else if (type == 5){
        if (rot==0 || rot==2){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-2,c,W,H); }
        if (rot==1 || rot==3){ tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); }
    } else if (type == 6){
        if (rot==0){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x+2,y,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); }
        if (rot==1){ tpx(plot,cs,gx,gy,x,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x,y-2,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); }
        if (rot==2){ tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+2,y-1,c,W,H); }
        if (rot==3){ tpx(plot,cs,gx,gy,x+1,y,c,W,H); tpx(plot,cs,gx,gy,x,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-1,c,W,H); tpx(plot,cs,gx,gy,x+1,y-2,c,W,H); }
    }
}

template <typename Plot>
static void tblock(Plot& plot, const DrawCtx& cs, int gx, int gy, int x, int y, int w, int h, uint16_t c, int W, int H){
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            tpx(plot, cs, gx, gy, x+i, y+j, c, W, H);
}

template <typename Plot>
static void draw_impl(Plot& plot, int W, int H, const State& st, const struct tm& t,
                      int16_t off_x, int16_t off_y, uint8_t scale, uint8_t scale_y){
    int scx = scale;
    int scy = scale_y;
    if (!scx){
        scx = W / 32;
        int hs = H / 16;
        if (hs < scx) scx = hs;
        if (scx < 1) scx = 1;
    }
    if (!scy) scy = scx;
    const DrawCtx cs{scx, scy};
    const int gx = off_x + (W - 32 * scx) / 2;
    const int gy = off_y + (H - 8 * scy) / 2;

    for (int i = 0; i < 4; ++i){
        uint8_t cnt = TP_SIZE[st.digits[i]];
        const TetrPiece* tab = TP_DATA[st.digits[i]];
        int xshift = (i == 0) ? 1 : (i == 1) ? 8 : (i == 2) ? 18 : 25;

        for (int k = 0; k < st.block[i] && k < cnt; ++k)
            tshape(plot, cs, gx, gy, tab[k].type, TCOLS[tab[k].color], tab[k].x + xshift, tab[k].y - 1, tab[k].rot, W, H);

        if (st.block[i] < cnt){
            const TetrPiece& p = tab[st.block[i]];
            uint8_t rot = p.rot;
            if (rot == 1 && st.fall[i] < (int)(p.y / 2)) rot = 0;
            if (rot == 2){ if (st.fall[i] < (int)(p.y / 3)) rot = 0; if (st.fall[i] < (int)(p.y / 3 * 2)) rot = 1; }
            if (rot == 3){ if (st.fall[i] < (int)(p.y / 4)) rot = 0; if (st.fall[i] < (int)(p.y / 4 * 2)) rot = 1; if (st.fall[i] < (int)(p.y / 4 * 3)) rot = 2; }
            tshape(plot, cs, gx, gy, p.type, TCOLS[p.color], p.x + xshift, (int)st.fall[i] - 1, rot, W, H);
        }
    }

    if (t.tm_sec & 1){
        // Visible on odd seconds: pick a new color pair for every blink.
        uint8_t phase = (uint8_t)((t.tm_sec / 2) % 7);
        tblock(plot, cs, gx, gy, 15, 8,  2, 2, TCOLS[TDOT_COLORS[phase]], W, H);
        tblock(plot, cs, gx, gy, 15, 12, 2, 2, TCOLS[TDOT_COLORS[(phase + 3) % 7]], W, H);
    }
}

void update(State& st, const struct tm& t, uint32_t now_ms, uint8_t speed){
    uint8_t nd[4] = {
        (uint8_t)(t.tm_hour / 10), (uint8_t)(t.tm_hour % 10),
        (uint8_t)(t.tm_min / 10),  (uint8_t)(t.tm_min % 10)
    };

    bool changed = !st.started;
    st.started = true;
    for (int i = 0; i < 4; ++i){
        if (nd[i] != st.digits[i]){
            st.digits[i] = nd[i];
            st.block[i] = 0;
            st.fall[i] = 0;
            changed = true;
        }
    }
    if (changed)
        st.next_step = now_ms;

    if (speed < 1) speed = 1;
    if (speed > 10) speed = 10;
    const uint32_t step_ms = 250 / speed;
    if ((int32_t)(now_ms - st.next_step) >= 0){
        st.next_step += step_ms;
        for (int i = 0; i < 4; ++i){
            uint8_t cnt = TP_SIZE[st.digits[i]];
            if (st.block[i] < cnt){
                st.fall[i]++;
                if (st.fall[i] > (uint8_t)TP_DATA[st.digits[i]][st.block[i]].y){
                    st.fall[i] = 0;
                    st.block[i]++;
                }
            }
        }
    }
}

void draw_gfx(LedFB_GFX* gfx, const State& st, const struct tm& t,
              int16_t off_x, int16_t off_y, uint8_t scale, uint8_t scale_y){
    const int W = gfx->width();
    const int H = gfx->height();
    auto plot = [gfx](int x, int y, uint16_t c){ gfx->drawPixel(x, y, c); };
    draw_impl(plot, W, H, st, t, off_x, off_y, scale, scale_y);
}

void draw_fb(LedFB<CRGB>* fb, const State& st, const struct tm& t,
             int16_t off_x, int16_t off_y, uint8_t scale, uint8_t scale_y){
    const int W = fb->w();
    const int H = fb->h();
    auto plot = [fb](int x, int y, uint16_t c){ fb->at(x, y) = LedFB_GFX::colorCRGB(c); };
    draw_impl(plot, W, H, st, t, off_x, off_y, scale, scale_y);
}

} // namespace TetrisClock
