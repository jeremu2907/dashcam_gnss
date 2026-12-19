#pragma once
#include <stdint.h>

// Draw on a packed UYY/VYY frame before encoding or downsampling.
void gps_overlay(uint8_t *frame, int width, int height);
