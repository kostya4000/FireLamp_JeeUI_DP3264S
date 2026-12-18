/*
 * AnimatedPixelClock - Clock Display Module
 *
 * All clock style implementations (Mario, Standard, Space, Pong, Pac-Man).
 */

#ifndef CLOCKS_H
#define CLOCKS_H

#include "../config/config.h"

// ========== Common Clock Helpers ==========

// Get time with timeout (defined in main.cpp)
bool getTimeWithTimeout(struct tm* timeinfo, unsigned long timeout_ms = 100);

// Single non-blocking read of the system clock, for render paths (main.cpp)
bool peekLocalTime(struct tm* info);

// Animation detection for adaptive refresh rate
bool isAnimationActive();

// Helper to determine if colon should be displayed (blinking mode)
bool shouldShowColon();

// Convert 24-hour time to the configured display representation
void formatTimeForDisplay(int hour24, int minute, int& displayHour,
                          int& displayMin, bool& isPM);

// Sync the shared rendered clock state from real time
void syncDisplayedTime(const struct tm* timeinfo);

// Advance the shared rendered clock state by exactly one minute
void advanceDisplayedTimeOneMinute();

// Check whether the rendered clock state matches the supplied real time
bool displayedTimeMatches(const struct tm* timeinfo);

// Read or update individual rendered digits
uint8_t getDisplayedDigitValue(uint8_t digitIndex);
void updateDisplayedTimeDigit(uint8_t digitIndex, uint8_t newValue);

// Animated-clock time-override maintenance (clears stuck overrides)
void maintainTimeOverride(const struct tm* timeinfo, bool animationIdle);

// Reset every clock's animation state to a clean baseline (used on
// touch-button cycle, /save, and /api/import when clockStyle changes).
void resetClockAnimationState();

// Draw a compact AM/PM indicator when 12-hour mode is active
bool showMeridiem();
void drawMeridiemIndicator(int x, int y, bool isPM);

// Date, weekday and AM/PM color, shared by every style
uint16_t dateColor();
// Pixel width of the formatted date string in the shared date font
uint16_t datePixelWidth(const struct tm* t);
// Effective date position (settings override or per-style automatic)
int dateResolveX(int auto_x, int w);
int dateResolveY(int auto_y);
// Date at (x, y) in dateColor(), localized per date settings
void formatDate(char* buf, size_t len, const struct tm* t);
void drawDate(int x, int y, const struct tm* t);
// Same date with a 1-pixel dark outline (Doom Fire style)
void drawDateOutline(int x, int y, const struct tm* t);
// Localized weekday text (short/full, RU/EN) at configured/auto position.
// outline=true adds a 1px dark contour (Doom Fire). No-op when weekdayFmt==0.
void drawWeekday(int auto_y, const struct tm* t, bool outline = false);

// Web-panel language is Russian (used by weather clock labels).
bool clockLangRu();
// Draw a UTF-8 string (RU/EN) at (x, y) with the 5x8 U8G2 font; returns width in px.
int localizedTextWidth(const char* s);
int drawLocalizedText(int x, int y, const char* s, uint16_t color);

// Digit bounce animation shared by multiple clocks
void triggerDigitBounce(int digitIndex);
void updateDigitBounce();

// Calculate target digits for minute changes
void calculateTargetDigits(int current_hour, int current_min, bool current_is_pm);

// ========== Standard Clock ==========
void displayStandardClock();

// ========== Large Clock ==========
void displayLargeClock();

// ========== Mario Clock ==========
void displayClockWithMario();
void updateMarioAnimation(struct tm* timeinfo);
void drawMario(int x, int y, bool facingRight, int frame, bool jumping);

// ========== Space Invaders Clock ==========
void displayClockWithSpaceInvader();
// forceType: -1 = use settings.spaceCharacterType, 0 = invader, 1 = ship.
// The ambient Space Invaders effect passes 0 so it never draws the ship variant.
void drawSpaceCharacter(int x, int y, int frame, int forceType = -1);
void updateSpaceAnimation(struct tm* timeinfo);
void handleSpacePatrolState();
void handleSpaceSlidingState();
void handleSpaceShootingState();
void handleSpaceExplodingState();
void handleSpaceMovingNextState();
void handleSpaceReturningState();
bool allSpaceFragmentsInactive();

// ========== Pong Clock ==========
void displayClockWithPong();
void initPongAnimation();
void resetPongAnimation();
void updatePongAnimation(struct tm* timeinfo);
void drawPongBall();
void drawPongDigits();
void drawBreakoutPaddle();
void drawPongFragments();
void updatePongBall(int ballIndex);
void checkPongCollisions(int ballIndex);
void updateBreakoutPaddle();
void updatePongFragments();
void updateAssemblyFragments();
void updateDigitTransitions();
void updateDigitBouncePong();
void spawnPongBall(int ballIndex);
void triggerDigitTransition(int digitIndex, char oldChar, char newChar);

// ========== Pac-Man Clock ==========
void displayClockWithPacman();
void updatePacmanAnimation(struct tm* timeinfo);
void updatePacmanPatrol();
void updatePacmanEating();
void startEatingDigit(uint8_t digitIndex, uint8_t digitValue);
void finishEatingDigit();
void generatePellets();
void updatePellets();
void drawPellets();
void drawPacman(int x, int y, int direction, int mouthFrame);

// ========== Snake Clock ==========
void displayClockWithSnake();
void resetSnakeAnimation();

// ========== Tetris Clock ==========
void displayClockWithTetris();
void resetTetrisAnimation();
bool tetrisIsAnimating();

// ========== Asteroids Clock ==========
void displayClockWithAsteroids();
void resetAsteroidsAnimation();

// ========== Dino Runner Clock ==========
void displayClockWithDino();
void resetDinoAnimation();

// ========== Matrix Rain Clock ==========
void displayClockWithMatrixRain();
void resetMatrixRainAnimation();

void displayClockWithBomberman();
void resetBombermanAnimation();

void displayClockWithTron();
void resetTronAnimation();

// ========== Doom Fire Clock ==========
void displayClockWithDoom();
void resetDoomAnimation();

// ========== Weather Clock (OpenWeatherMap) ==========
void displayClockWithWeather();

#endif // CLOCKS_H
