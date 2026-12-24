#include <ttos/gfx.h>
#include <ttos/glyphs.h>
#include <ttos/lib.h>

#define FONT_MAGIC 0x464e5454U

struct font_header {
    uint32_t magic, faces;
};

struct font_info {
    uint16_t height, ascent, count, reserved;
    uint32_t glyphs;
};

struct font_glyph {
    uint16_t codepoint;
    int8_t x, y;
    uint8_t width, height, advance, reserved;
    uint32_t data;
};

static const uint8_t *font;

bool gfx_set_font(const void *data)
{
    const struct font_header *header = data;
    if (header->magic != FONT_MAGIC || header->faces != FONT_COUNT) {
        return false;
    }
    font = data;
    return true;
}

struct surface gfx_surface(uint32_t *pixels, int width, int height)
{
    return (struct surface){ pixels, width, height, width, { 0, 0, width, height } };
}

bool rect_contains(struct rect r, int x, int y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

struct rect rect_intersect(struct rect a, struct rect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return (struct rect){ x, y, right > x ? right - x : 0, bottom > y ? bottom - y : 0 };
}

struct rect rect_union(struct rect a, struct rect b)
{
    if (a.w <= 0 || a.h <= 0) {
        return b;
    }
    if (b.w <= 0 || b.h <= 0) {
        return a;
    }
    int x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
    int right = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return (struct rect){ x, y, right - x, bottom - y };
}

uint32_t gfx_mix(uint32_t from, uint32_t to, unsigned int amount)
{
    uint32_t inverse = 256 - amount;
    uint32_t rb = ((from & 0xff00ff) * inverse + (to & 0xff00ff) * amount) >> 8;
    uint32_t g = ((from & 0x00ff00) * inverse + (to & 0x00ff00) * amount) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

static void blend(uint32_t *pixel, uint32_t color, unsigned int coverage)
{
    unsigned int alpha = ((color >> 24) * coverage + 127) / 255;
    if (alpha >= 255) {
        *pixel = color & 0xffffff;
    } else if (alpha != 0) {
        *pixel = gfx_mix(*pixel, color, alpha + (alpha >> 7));
    }
}

/* Köşe karesindeki pikselin 4x4 örneklemeyle yuvarlak içinde kalan payı. */
static unsigned int corner_coverage(int dx, int dy, int radius)
{
    int far_x = dx + 1, far_y = dy + 1;
    if (far_x * far_x + far_y * far_y <= radius * radius) {
        return 255;
    }
    if (dx * dx + dy * dy >= radius * radius) {
        return 0;
    }
    unsigned int inside = 0;
    int limit = radius * radius * 64;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            int sx = dx * 8 + x * 2 + 1, sy = dy * 8 + y * 2 + 1;
            inside += sx * sx + sy * sy <= limit ? 1 : 0;
        }
    }
    return inside * 255 / 16;
}

static unsigned int coverage(struct rect r, int radius, int x, int y, enum corners corners)
{
    int dx = x < r.x + radius ? r.x + radius - 1 - x : x >= r.x + r.w - radius ? x - (r.x + r.w - radius) : -1;
    int dy = y < r.y + radius ? r.y + radius - 1 - y : y >= r.y + r.h - radius ? y - (r.y + r.h - radius) : -1;
    if (dx < 0 || dy < 0 || (y < r.y + radius && (corners & CORNER_TOP) == 0)
        || (y >= r.y + r.h - radius && (corners & CORNER_BOTTOM) == 0)) {
        return 255;
    }
    return corner_coverage(dx, dy, radius);
}

static int limit_radius(struct rect r, int radius)
{
    int half = (r.w < r.h ? r.w : r.h) / 2;
    return radius > half ? half : radius;
}

void gfx_fill(struct surface *s, struct rect r, uint32_t color)
{
    struct rect c = rect_intersect(r, s->clip);
    for (int y = c.y; y < c.y + c.h; ++y) {
        uint32_t *line = s->pixels + (size_t)y * (size_t)s->stride;
        for (int x = c.x; x < c.x + c.w; ++x) {
            blend(&line[x], color, 255);
        }
    }
}

void gfx_round(struct surface *s, struct rect r, int radius, uint32_t color)
{
    radius = limit_radius(r, radius);
    struct rect c = rect_intersect(r, s->clip);
    for (int y = c.y; y < c.y + c.h; ++y) {
        uint32_t *line = s->pixels + (size_t)y * (size_t)s->stride;
        bool edge = y < r.y + radius || y >= r.y + r.h - radius;
        for (int x = c.x; x < c.x + c.w; ++x) {
            blend(&line[x], color, edge ? coverage(r, radius, x, y, CORNER_ALL) : 255);
        }
    }
}

void gfx_border(struct surface *s, struct rect r, int radius, int width, uint32_t color)
{
    radius = limit_radius(r, radius);
    struct rect inner = { r.x + width, r.y + width, r.w - 2 * width, r.h - 2 * width };
    int inner_radius = radius > width ? radius - width : 0;
    struct rect c = rect_intersect(r, s->clip);
    for (int y = c.y; y < c.y + c.h; ++y) {
        uint32_t *line = s->pixels + (size_t)y * (size_t)s->stride;
        for (int x = c.x; x < c.x + c.w; ++x) {
            unsigned int outer = coverage(r, radius, x, y, CORNER_ALL), hole = 0;
            if (rect_contains(inner, x, y)) {
                hole = coverage(inner, inner_radius, x, y, CORNER_ALL);
                if (hole == 255 && x < r.x + r.w - radius - 1 && x > r.x + radius) {
                    x = r.x + r.w - radius - 1;
                    continue;
                }
            }
            blend(&line[x], color, outer > hole ? outer - hole : 0);
        }
    }
}

static int square_root(int value)
{
    int root = 0;
    for (int bit = 1 << 14; bit != 0; bit >>= 1) {
        if ((root + bit) * (root + bit) <= value) {
            root += bit;
        }
    }
    return root;
}

void gfx_shadow(struct surface *s, struct rect r, int radius, int spread, unsigned int alpha)
{
    struct rect area = { r.x - spread, r.y - spread, r.w + 2 * spread, r.h + 2 * spread };
    struct rect c = rect_intersect(area, s->clip);
    for (int y = c.y; y < c.y + c.h; ++y) {
        uint32_t *line = s->pixels + (size_t)y * (size_t)s->stride;
        int dy = y < r.y + radius ? r.y + radius - y : y >= r.y + r.h - radius ? y - (r.y + r.h - radius) + 1 : 0;
        for (int x = c.x; x < c.x + c.w; ++x) {
            int dx = x < r.x + radius ? r.x + radius - x
                   : x >= r.x + r.w - radius ? x - (r.x + r.w - radius) + 1 : 0;
            if (dy == 0 && dx == 0) {
                x = r.x + r.w - radius - 1;
                continue;
            }
            int distance = (dx == 0 ? dy : dy == 0 ? dx : square_root(dx * dx + dy * dy)) - radius;
            if (distance < spread) {
                int strength = distance <= 0 ? spread : spread - distance;
                blend(&line[x], ALPHA(0, alpha * (unsigned int)(strength * strength)
                                            / (unsigned int)(spread * spread)), 255);
            }
        }
    }
}

void gfx_blit(struct surface *s, struct rect r, const uint32_t *source, int stride, int radius,
              enum corners corners)
{
    struct rect c = rect_intersect(r, s->clip);
    for (int y = c.y; y < c.y + c.h; ++y) {
        uint32_t *line = s->pixels + (size_t)y * (size_t)s->stride;
        const uint32_t *from = source + (size_t)(y - r.y) * (size_t)stride;
        bool edge = radius != 0 && (y < r.y + radius || y >= r.y + r.h - radius);
        if (!edge) {
            memcpy(&line[c.x], &from[c.x - r.x], (size_t)c.w * 4);
            continue;
        }
        for (int x = c.x; x < c.x + c.w; ++x) {
            blend(&line[x], OPAQUE(from[x - r.x]), coverage(r, radius, x, y, corners));
        }
    }
}

/* 16x16 tek renkli simge; scale_percent 100 iken 16 piksel. */
void gfx_glyph16(struct surface *s, int x, int y, int scale, uint32_t color, const uint16_t *glyph)
{
    for (int row = 0; row < 16; ++row) {
        for (int column = 0; column < 16; ++column) {
            if ((glyph[row] & (0x8000U >> column)) != 0) {
                int left = column * scale / 100, top = row * scale / 100;
                struct rect cell = { x + left, y + top, (column + 1) * scale / 100 - left,
                                     (row + 1) * scale / 100 - top };
                gfx_fill(s, cell, color);
            }
        }
    }
}

void gfx_icon(struct surface *s, struct rect r, uint32_t color, const uint16_t *glyph)
{
    int radius = r.w * 28 / 100, scale = r.w >= 40 ? r.w / 20 * 100 : 100;
    gfx_round(s, r, radius, OPAQUE(color));
    gfx_border(s, r, radius, 1, ALPHA(0xffffff, 40));
    int size = 16 * scale / 100;
    gfx_glyph16(s, r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, scale, OPAQUE(0xffffff), glyph);
}

static const struct font_info *info(enum font_face face)
{
    return (const struct font_info *)(font + sizeof(struct font_header)) + face;
}

static const struct font_glyph *find(enum font_face face, uint32_t codepoint)
{
    const struct font_info *f = info(face);
    const struct font_glyph *glyphs = (const struct font_glyph *)(font + f->glyphs);
    int low = 0, high = f->count - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        if (glyphs[middle].codepoint == codepoint) {
            return &glyphs[middle];
        }
        if (glyphs[middle].codepoint < codepoint) {
            low = middle + 1;
        } else {
            high = middle - 1;
        }
    }
    return codepoint == '?' ? glyphs : find(face, '?');
}

int gfx_font_height(enum font_face face)
{
    return info(face)->height;
}

int gfx_text_width(enum font_face face, const char *text)
{
    struct utf8_decoder decoder = { 0 };
    uint32_t codepoint;
    int width = 0;
    for (; *text != '\0'; ++text) {
        if (utf8_decode(&decoder, (uint8_t)*text, &codepoint)) {
            width += find(face, codepoint)->advance;
        }
    }
    return width;
}

static int draw_glyph(struct surface *s, enum font_face face, int x, int y, uint32_t color,
                      uint32_t codepoint)
{
    const struct font_glyph *g = find(face, codepoint);
    struct rect r = { x + g->x, y + g->y, g->width, g->height };
    struct rect c = rect_intersect(r, s->clip);
    const uint8_t *data = font + g->data;
    for (int row = c.y; row < c.y + c.h; ++row) {
        uint32_t *line = s->pixels + (size_t)row * (size_t)s->stride;
        for (int column = c.x; column < c.x + c.w; ++column) {
            unsigned int alpha = data[(row - r.y) * r.w + column - r.x];
            if (alpha != 0) {
                blend(&line[column], color, alpha);
            }
        }
    }
    return g->advance;
}

int gfx_text(struct surface *s, enum font_face face, int x, int y, uint32_t color, const char *text)
{
    struct utf8_decoder decoder = { 0 };
    uint32_t codepoint;
    for (; *text != '\0'; ++text) {
        if (utf8_decode(&decoder, (uint8_t)*text, &codepoint)) {
            x += draw_glyph(s, face, x, y, color, codepoint);
        }
    }
    return x;
}

void gfx_text_fit(struct surface *s, enum font_face face, int x, int y, int width, uint32_t color,
                  const char *text)
{
    if (gfx_text_width(face, text) <= width) {
        gfx_text(s, face, x, y, color, text);
        return;
    }
    struct utf8_decoder decoder = { 0 };
    uint32_t codepoint;
    int end = x + width - find(face, 0x2026)->advance;
    for (; *text != '\0'; ++text) {
        if (utf8_decode(&decoder, (uint8_t)*text, &codepoint)) {
            if (x + find(face, codepoint)->advance > end) {
                break;
            }
            x += draw_glyph(s, face, x, y, color, codepoint);
        }
    }
    draw_glyph(s, face, x, y, color, 0x2026);
}

void gfx_text_center(struct surface *s, enum font_face face, struct rect r, uint32_t color, const char *text)
{
    int width = gfx_text_width(face, text), x = r.x + (r.w - width) / 2;
    gfx_text_fit(s, face, width > r.w ? r.x : x, r.y + (r.h - gfx_font_height(face)) / 2,
                 r.w, color, text);
}

const uint16_t *glyph_find(const char *name)
{
    for (size_t i = 0; i < ARRAY_SIZE(glyph_table); ++i) {
        if (strcmp(glyph_table[i].name, name) == 0) {
            return glyph_table[i].rows;
        }
    }
    return NULL;
}

static uint32_t hex_value(const char *text, size_t digits)
{
    uint32_t value = 0;
    for (size_t i = 0; i < digits && text[i] != '\0'; ++i) {
        char c = text[i];
        value = value * 16 + (uint32_t)(c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                      : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
    }
    return value;
}

/* Satır biçimi "anahtar=değer". icon, hazır simge adı ya da 64 onaltılık basamaktır. */
bool app_parse(const char *text, struct app_entry *app)
{
    char line[160];
    memset(app, 0, sizeof(*app));
    app->color = 0x5ab4f0;
    memcpy(app->glyph, glyph_find("app"), sizeof(app->glyph));
    while (*text != '\0') {
        size_t length = 0;
        while (text[length] != '\0' && text[length] != '\n') {
            ++length;
        }
        strlcpy(line, text, length + 1 < sizeof(line) ? length + 1 : sizeof(line));
        text += length + (text[length] == '\n' ? 1 : 0);
        char *value = line;
        while (*value != '\0' && *value != '=') {
            ++value;
        }
        if (*value == '\0') {
            continue;
        }
        *value++ = '\0';
        if (strcmp(line, "name") == 0) {
            strlcpy(app->name, value, sizeof(app->name));
        } else if (strcmp(line, "exec") == 0) {
            strlcpy(app->exec, value, sizeof(app->exec));
        } else if (strcmp(line, "color") == 0) {
            app->color = hex_value(value, 6);
        } else if (strcmp(line, "desktop") == 0) {
            app->desktop = strcmp(value, "1") == 0;
        } else if (strcmp(line, "pinned") == 0) {
            app->pinned = strcmp(value, "1") == 0;
        } else if (strcmp(line, "icon") == 0) {
            const uint16_t *known = glyph_find(value);
            if (known != NULL) {
                memcpy(app->glyph, known, sizeof(app->glyph));
            } else if (strlen(value) == 64) {
                for (size_t i = 0; i < 16; ++i) {
                    app->glyph[i] = (uint16_t)hex_value(value + i * 4, 4);
                }
            }
        }
    }
    return app->name[0] != '\0' && app->exec[0] == '/';
}
