/*
 * Shared panel frame clock: lets overlays (text scroller) compute their
 * animation position for the exact refresh frame on which the snapshot will
 * be shown, so scrolling is not aliased by the faster effect-render loop.
 */
#pragma once
#include <stdint.h>
#include <esp_attr.h>

void IRAM_ATTR display_frame_clock_mark(int64_t now_us, int64_t period_us);
int64_t display_next_frame_time_us();
int64_t display_frame_period_us();
uint32_t display_frame_counter();
