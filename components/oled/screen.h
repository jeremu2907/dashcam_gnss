#pragma once

#include <stdbool.h>
#include <stdint.h>

#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_PAGES (OLED_HEIGHT / 8)

typedef struct
{
    bool recording;
    char detail[8];
} screen_t;

screen_t screen_status(void);
void screen_render(const screen_t *status, uint8_t pixels[OLED_PAGES][OLED_WIDTH]);
