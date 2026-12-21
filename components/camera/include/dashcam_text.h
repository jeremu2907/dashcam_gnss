#pragma once

#include <stdint.h>

// Five bits per row. '@' represents a degree sign on both displays.
extern const uint8_t dashcam_font[128][7];

// "029@ NE" or an empty string if the GPS has no course.
void format_heading(char text[8], float heading);
