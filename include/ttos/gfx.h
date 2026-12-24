#ifndef TTOS_GFX_H
#define TTOS_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Çekirdek ve programların ortak yazılım çizicisi. Renkler 0xAARRGGBB'dir. */

struct rect {
    int x, y, w, h;
};

struct surface {
    uint32_t *pixels;
    int width, height, stride;
    struct rect clip;
};

enum font_face { FONT_BODY, FONT_BOLD, FONT_CAPTION, FONT_TITLE, FONT_HEADING, FONT_CLOCK, FONT_COUNT };
enum corners { CORNER_TOP = 1, CORNER_BOTTOM = 2, CORNER_ALL = 3 };

#define OPAQUE(color) (0xff000000U | (color))
#define ALPHA(color, alpha) (((uint32_t)(alpha) << 24) | ((color) & 0xffffffU))

bool gfx_set_font(const void *data);
struct surface gfx_surface(uint32_t *pixels, int width, int height);
bool rect_contains(struct rect r, int x, int y);
struct rect rect_union(struct rect a, struct rect b);
struct rect rect_intersect(struct rect a, struct rect b);
uint32_t gfx_mix(uint32_t from, uint32_t to, unsigned int amount);

void gfx_fill(struct surface *s, struct rect r, uint32_t color);
void gfx_round(struct surface *s, struct rect r, int radius, uint32_t color);
void gfx_border(struct surface *s, struct rect r, int radius, int width, uint32_t color);
void gfx_shadow(struct surface *s, struct rect r, int radius, int spread, unsigned int alpha);
void gfx_blit(struct surface *s, struct rect r, const uint32_t *source, int stride, int radius,
              enum corners corners);
void gfx_glyph16(struct surface *s, int x, int y, int scale_percent, uint32_t color, const uint16_t *glyph);
void gfx_icon(struct surface *s, struct rect r, uint32_t color, const uint16_t *glyph);

int gfx_font_height(enum font_face face);
int gfx_text_width(enum font_face face, const char *text);
int gfx_text(struct surface *s, enum font_face face, int x, int y, uint32_t color, const char *text);
void gfx_text_fit(struct surface *s, enum font_face face, int x, int y, int width, uint32_t color,
                  const char *text);
void gfx_text_center(struct surface *s, enum font_face face, struct rect r, uint32_t color,
                     const char *text);

struct app_entry {
    char name[48], exec[128], package[32];
    uint32_t color;
    uint16_t glyph[16];
    bool desktop, pinned;
};

const uint16_t *glyph_find(const char *name);
bool app_parse(const char *text, struct app_entry *app);

#endif
