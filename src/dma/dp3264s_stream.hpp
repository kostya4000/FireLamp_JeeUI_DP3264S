#pragma once

#include <cstddef>
#include <cstdint>

// Build one DP3264S frame as a two-word-per-panel-clock LCD_CAM stream.
// Word bits: 0..5 RGB, 6 LAT, 7 OE/ROW, 8..11 A-D, 12 CLK.
// Returns the number of 16-bit words written (2 per panel clock).
size_t dp3264s_build_stream(const uint16_t* frame, uint16_t* out, size_t max_words, uint8_t& config_index);
