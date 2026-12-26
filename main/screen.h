// Draws the OLED pages into a framebuffer. No hardware access, so the host
// test can render the same pixels to a file.
#pragma once
#include "app.h"

#define SCREEN_W 128
#define SCREEN_H 64

typedef struct {
    const char *ssid, *pass;
} net_info_t;

extern uint8_t screen_fb[SCREEN_H / 8][SCREEN_W]; // SSD1306 page layout: bit 0 is the top pixel

void screen_draw_main(const status_t *s);
void screen_draw_info(const status_t *s, const net_info_t *net);
