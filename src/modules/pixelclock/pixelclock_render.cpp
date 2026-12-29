#include "clocks/clocks.h"
#include "clocks/clock_globals.h"
#include "clocks/cycle_config.h"
#include "config/config.h"
#include "display/display.h"

namespace {

void renderStyle(uint8_t style) {
    switch (style) {
        case 0:  displayClockWithMario(); break;
        case 1:  displayStandardClock(); break;
        case 2:  displayLargeClock(); break;
        case 3:
        case 4:  displayClockWithSpaceInvader(); break;
        case 5:  displayClockWithPong(); break;
        case 6:  displayClockWithPacman(); break;
        case 7:  displayClockWithSnake(); break;
        case 8:  displayClockWithTetris(); break;
        case 10: displayClockWithAsteroids(); break;
        case 11: displayClockWithDino(); break;
        case 12: displayClockWithMatrixRain(); break;
        case 15: displayClockWithBomberman(); break;
        case 16: displayClockWithTron(); break;
        case 17: displayClockWithDoom(); break;
        default: displayStandardClock(); break;
    }
}

void renderCycle() {
    static char previous[128] = "";
    static uint16_t lastSeconds = 0;
    static CycleEntry entries[CYCLE_COUNT];
    static unsigned index = 0;
    static uint32_t started = 0;
    uint32_t now = millis();
    uint16_t cycleSec = settings.cycleSeconds;
    if (cycleSec < 5) cycleSec = 5;

    // Parse/restart only when the rotation settings really change. Rendering
    // pauses while a solo screen (Calendar/WeatherClock) is shown; the current
    // style index and elapsed time must survive those gaps.
    if (strcmp(previous, settings.cycleConfig) || lastSeconds != cycleSec) {
        if (!parseCycleConfig(settings.cycleConfig, entries))
            parseCycleConfig(CYCLE_DEFAULT, entries);
        strlcpy(previous, settings.cycleConfig, sizeof(previous));
        lastSeconds = cycleSec;
        index = 0;
        started = now;
    }

    if (entries[index].seconds && now - started >= (uint32_t)cycleSec * 1000UL) {
        index = (index + 1) % CYCLE_COUNT;
        started = now;
    }
    for (unsigned n = 0; n < CYCLE_COUNT; ++n) {
        if (entries[index].seconds) break;
        index = (index + 1) % CYCLE_COUNT;
        started = now;
    }

    static int lastStyle = -1;
    if (lastStyle != (int)entries[index].style) {
        resetClockAnimationState();
        pc_display.clearDisplay();
        lastStyle = entries[index].style;
    }
    cycleActiveStyle = entries[index].style;
    renderStyle(entries[index].style);
}

int s_lastStyle = -1;
}

void pixelclock_reset_state() {
    resetClockAnimationState();
    s_lastStyle = -1;
}

void pixelclock_render(uint8_t style) {
    if (style == 9) {
        renderCycle();
        return;
    }

    cycleActiveStyle = 255;
    if ((int)style != s_lastStyle) {
        resetClockAnimationState();
        s_lastStyle = style;
    }
    renderStyle(style);
}
