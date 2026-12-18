// Integration shim and defaults for the clock styles ported from
// AnimatedPixelClock v2.4.2 (https://github.com/Keralots/AnimatedPixelClock).
// Original code Copyright (c) 2026 Keralots, MIT License.

#include "config/config.h"
#include "clocks/clock_globals.h"
#include "clocks/cycle_config.h"
#include "display/display.h"

#include <string.h>
#include <time.h>

Settings settings{};
bool wifiConnected = true;
bool ntpSynced = true;
uint8_t cycleActiveStyle = 255;

const uint16_t SPRITE_COLOR_DEFAULTS[COL_COUNT] = {
    /* COL_DIGITS         */ 0xFFFF,  // white
    /* COL_MARIO_HAT      */ 0xF800,  // red
    /* COL_MARIO_OVERALLS */ 0x001F,  // blue
    /* COL_MARIO_SKIN     */ 0xFDB8,  // tan
    /* COL_MARIO_SHOES    */ 0xA145,  // brown
    /* COL_PACMAN         */ 0xFFE0,  // yellow
    /* COL_PELLET         */ 0xFFE0,  // yellow
    /* COL_SNAKE          */ 0x07E0,  // green
    /* COL_INVADER        */ 0x07E0,  // green
    /* COL_LASER          */ 0xF800,  // red
    /* COL_SNAKE_FOOD     */ 0xF800,  // red
    /* COL_TET_I          */ 0xF81F,  // magenta
    /* COL_TET_O          */ 0x07FF,  // cyan
    /* COL_TET_T          */ 0xFFE0,  // yellow
    /* COL_TET_S          */ 0xFC00,  // orange
    /* COL_TET_Z          */ 0x07E0,  // green
    /* COL_TET_J          */ 0xF800,  // red
    /* COL_TET_L          */ 0x041F,  // sky blue
    /* COL_DINO           */ 0xFFFF,  // white
    /* COL_DINO_CACTUS    */ 0x07E0,  // green
    /* COL_DINO_PTERO     */ 0xFFFF,  // white
    /* COL_DINO_GROUND    */ 0xFFFF,  // white
    /* COL_DINO_CLOUD     */ 0xFFFF,  // white
    /* COL_AST_SHIP       */ 0x07FF,  // cyan
    /* COL_AST_ROCK       */ 0xA145,  // tan
    /* COL_PONG_BALL      */ 0xFFFF,  // white
    /* COL_PONG_PADDLE    */ 0x07FF,  // cyan
    /* COL_GOOMBA         */ 0xA145,  // brown
    /* COL_SPINY          */ 0xFC00,  // orange
    /* COL_KOOPA          */ 0x07E0,  // green
    /* COL_COIN           */ 0xFFE0,  // yellow
    /* COL_STAR           */ 0xFFE0,  // yellow
    /* COL_MUSHROOM       */ 0xF800,  // red
    /* COL_FIREBALL       */ 0xFC00,  // orange
    /* COL_STAT_TEXT      */ 0xFFFF,  // white
    /* COL_STAT_BAR       */ 0xFFFF,  // white
    /* COL_STAT_BAR_BG    */ 0xFFFF,  // white
    /* COL_MATRIX_RAIN    */ 0x07E8,  // matrix green (#00ff41)
    /* COL_MATRIX_HEAD    */ 0xDFFB,  // white-green head (#d8ffd8)
    /* COL_MC_MISSILE     */ 0xF800,  // red
    /* COL_MC_COUNTER     */ 0x07FF,  // cyan
    /* COL_MC_EXPLOSION   */ 0xFFE0,  // yellow
    /* COL_MC_CITY        */ 0x34DF,  // blue (#3399ff)
    /* COL_MC_GROUND      */ 0xBC40,  // ochre (#bf8800)
    /* COL_DIGITS_S0..S14 */ 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
                             0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
                             0xFFFF,  // per-style digits, white
    /* COL_WEATHER_ICON   */ 0xFFE0,  // yellow (sun / cloud body)
    /* COL_WEATHER_ACCENT */ 0x551F,  // light blue (rain / snow / effects)
    /* COL_WEATHER_TEMP   */ 0xFFFF,  // white
    /* COL_VIZ_LOW        */ 0x07E0,  // green
    /* COL_VIZ_MID        */ 0xFFE0,  // yellow
    /* COL_VIZ_PEAK       */ 0xF800,  // red
    /* COL_DIGITS_S15     */ 0xFCCC,  // warm brick
    /* COL_DIGITS_S16     */ 0x07FF,  // neon cyan
    /* COL_TRON_BLUE      */ 0x05FF,  // blue light cycle
    /* COL_TRON_ORANGE    */ 0xFC60,  // orange light cycle
    /* COL_SCOPE_GRID     */ 0x07E0,  // green
    /* COL_SCOPE_TRACE    */ 0xFFE0,  // yellow
    /* COL_SCOPE_PEAK     */ 0xF800,  // red
    /* COL_DOOM_EMBER     */ 0x1820,  // deep red, classic Doom ramp foot
    /* COL_DOOM_FLAME     */ 0xCB61,  // orange, classic Doom ramp middle
    /* COL_DOOM_CORE      */ 0xFFFF,  // white-hot
    /* COL_DIGITS_S17     */ 0xFFFF,  // white
    /* COL_LED_STRIP      */ 0xFD20,  // warm amber
    /* COL_LED_SECONDS    */ 0x07FF,  // cyan, reads against the amber bar
    /* COL_DATE           */ 0xFFFF,  // white
    /* COL_WEATHER_DETAIL */ 0xFFFF,  // white
};

void pixelclock_init_defaults() {
    static bool s_inited = false;
    if (s_inited) return;
    s_inited = true;

    settings = Settings{};
    strlcpy(settings.cycleConfig, CYCLE_DEFAULT, sizeof(settings.cycleConfig));

    settings.clockStyle = 0;
    settings.use24Hour = true;
    settings.hideAmPm = false;
    settings.dateFormat = 0;
    settings.dateShow = true;
    settings.dateStyle = 0;
    settings.dateLang = 0;
    settings.dateMonFull = true;
    settings.dateX = -1;
    settings.dateY = -1;
    settings.weekdayFmt = 2;
    settings.weekdayX = -1;
    settings.weekdayY = -1;
    settings.clockX = -1;
    settings.clockY = -1;
    settings.cycleClkDx = 0;
    settings.cycleClkDy = 0;
    settings.cycleSeconds = 300;
    settings.colonBlinkMode = 1;
    settings.colonBlinkRate = 10;
    settings.tronBikeStyle = 0;

    settings.weatherEnabled = true;
    settings.weatherLat = 0;
    settings.weatherLon = 0;
    settings.weatherUseFahrenheit = false;
    settings.weatherLayout = 0;

    settings.marioBounceHeight = 35;
    settings.marioBounceSpeed = 6;
    settings.marioSmoothAnimation = false;
    settings.marioWalkSpeed = 20;
    settings.marioIdleEncounters = false;
    settings.marioEncounterFreq = 1;
    settings.marioEncounterSpeed = 1;

    settings.spaceCharacterType = 1;
    settings.spacePatrolSpeed = 5;
    settings.spaceAttackSpeed = 25;
    settings.spaceLaserSpeed = 40;
    settings.spaceExplosionGravity = 5;

    settings.pongBallSpeed = 18;
    settings.pongBounceStrength = 3;
    settings.pongBounceDamping = 85;
    settings.pongPaddleWidth = 20;
    settings.pongHorizontalBounce = true;
    settings.pongDigitShatter = true;

    settings.pacmanSpeed = 10;
    settings.pacmanEatingSpeed = 20;
    settings.pacmanMouthSpeed = 10;
    settings.pacmanPelletCount = 8;
    settings.pacmanPelletRandomSpacing = true;
    settings.pacmanBounceEnabled = true;

    settings.snakeSpeed = 12;
    settings.snakeLength = 8;
    settings.snakeWallBorder = false;
    settings.snakeShowDate = false;

    settings.tetrisFallSpeed = 12;
    settings.tetrisBlockStyle = 0;
    settings.tetrisIdleTumble = true;
    settings.tetrisAnimStyle = 1;
    settings.tetrisShowDate = true;
    settings.tetrisDatePosition = 1;
    settings.tetrisDotSpeed = 12;
    settings.tetrisDotOrder = 0;
    settings.tetrisDigitBounce = true;
    settings.tetrisSmoothGame = false;
    settings.tetrisSmallClock = false;
    settings.tetrisSmallClockPos = 1;

    settings.asteroidsShipSpeed = 12;
    settings.asteroidsRockCount = 2;
    settings.asteroidsRockSpeed = 8;
    settings.asteroidsShowDate = false;
    settings.asteroidsTransparent = true;

    settings.dinoSpeed = 12;
    settings.dinoCactusFreq = 1;
    settings.dinoShowClouds = true;
    settings.dinoShowDate = false;

    settings.matrixRainSpeed = 12;
    settings.matrixRainDensity = 1;
    settings.matrixShowDate = false;
    settings.matrixTransparent = true;
    settings.matrixSmoothScroll = false;
    settings.matrixSmallClock = false;

    settings.doomFlameHeight = 20;
    settings.doomGroundHeight = 13;
    settings.doomWind = 0;
    settings.doomShowDate = false;
    settings.doomBurningDigits = true;
    settings.doomSmoothFire = false;

    settings.vizShowClock = false;
    settings.vizPunchy = true;
    settings.vizStyle = 0;
    settings.scopeGrid = true;
    settings.scopeFill = false;
    settings.scopeFlat = false;
    settings.scopeTrail = SCOPE_TRAIL_DEFAULT;
    settings.scopeGain = SCOPE_GAIN_DEFAULT;

    for (int i = 0; i < COL_COUNT; ++i)
        settings.spriteColors[i] = SPRITE_COLOR_DEFAULTS[i];
}

bool getTimeWithTimeout(struct tm* timeinfo, unsigned long /*timeout_ms*/) {
    if (!timeinfo) return false;
    time_t now = time(nullptr);
    if (now < 1700000000) return false;
    localtime_r(&now, timeinfo);
    return true;
}

bool peekLocalTime(struct tm* info) {
    if (!info) return false;
    time_t now = time(nullptr);
    localtime_r(&now, info);
    return now >= 1700000000;
}
