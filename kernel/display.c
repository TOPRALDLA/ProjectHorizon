#include <ttos/lib.h>
#include <ttos/memory.h>
#include <ttos/multiboot.h>
#include <ttos/tty.h>

enum { FB_RGB = 1, FB_TEXT = 2, GLYPH_WIDTH = 8, UNICODE_RANGE = 0x2700 };

extern const uint8_t font_start[], font_end[];

static struct framebuffer_info fb;
static bool present;
static unsigned int columns, rows, scale = 1, glyph_height;
static const uint8_t *glyphs;
static uint16_t glyph_index[UNICODE_RANGE];
static uint32_t colors[16];

static const uint32_t palette[16] = {
    0x0d1117, 0xe5534b, 0x57ab5a, 0xc69026, 0x539bf5, 0xb083f0, 0x39c5cf, 0xc9d1d9,
    0x636e7b, 0xff7b72, 0x7ee787, 0xf2cc60, 0x79c0ff, 0xd2a8ff, 0x76e3ea, 0xffffff,
};

static uint32_t pack(uint32_t rgb)
{
    uint32_t red = (rgb >> 16) & 255, green = (rgb >> 8) & 255, blue = rgb & 255;
    return (red >> (8 - fb.red_size)) << fb.red_shift
         | (green >> (8 - fb.green_size)) << fb.green_shift
         | (blue >> (8 - fb.blue_size)) << fb.blue_shift;
}

/* PSF1: 4 baytlık başlık, glifler, sonra 0xffff ile biten Unicode listeleri. */
static void load_font(void)
{
    size_t count = (font_start[2] & 1) != 0 ? 512 : 256;
    glyph_height = font_start[3];
    glyphs = font_start + 4;
    const uint8_t *p = glyphs + count * glyph_height;
    for (size_t glyph = 0; glyph < count; ++glyph) {
        bool sequence = false;
        for (; p + 2 <= font_end; p += 2) {
            uint16_t unicode = (uint16_t)(p[0] | (p[1] << 8));
            if (unicode == 0xffff) {
                p += 2;
                break;
            }
            sequence = sequence || unicode == 0xfffe;
            if (!sequence && unicode < UNICODE_RANGE) {
                glyph_index[unicode] = (uint16_t)glyph;
            }
        }
    }
    for (size_t i = 0; i < UNICODE_RANGE; ++i) {
        if (glyph_index[i] == 0 && i != 0) {
            glyph_index[i] = glyph_index['?'];
        }
    }
}

void display_init(void)
{
    if (!boot_info.has_framebuffer) {
        return;
    }
    fb = boot_info.framebuffer;
    if (fb.type == FB_TEXT) {
        columns = fb.width;
        rows = fb.height;
        present = columns >= 40 && rows >= 10;
        return;
    }
    if (fb.type != FB_RGB || (fb.bpp != 32 && fb.bpp != 24 && fb.bpp != 16 && fb.bpp != 15)
        || fb.red_size == 0 || fb.red_size > 8 || fb.green_size == 0 || fb.green_size > 8
        || fb.blue_size == 0 || fb.blue_size > 8) {
        return;
    }
    load_font();
    scale = fb.width >= 2560 ? 2 : 1;
    columns = fb.width / (GLYPH_WIDTH * scale);
    rows = fb.height / (glyph_height * scale);
    if (columns < 40 || rows < 10) {
        return;
    }
    paging_map(fb.address, (uint64_t)fb.pitch * fb.height, PAGE_WRITE | PAGE_WRITE_COMBINE);
    for (size_t i = 0; i < 16; ++i) {
        colors[i] = pack(palette[i]);
    }
    present = true;
    display_clear();
}

static void put_pixel(uint64_t address, unsigned int bytes, uint32_t color)
{
    if (bytes == 4) {
        *(volatile uint32_t *)address = color;
        return;
    }
    for (unsigned int b = 0; b < bytes; ++b) {
        ((volatile uint8_t *)address)[b] = (uint8_t)(color >> (b * 8));
    }
}

void display_clear(void)
{
    unsigned int bytes = (fb.bpp + 7U) / 8;
    if (fb.type != FB_RGB) {
        return;
    }
    for (unsigned int y = 0; y < fb.height; ++y) {
        uint64_t line = fb.address + (uint64_t)y * fb.pitch;
        for (unsigned int x = 0; x < fb.width; ++x) {
            put_pixel(line + x * bytes, bytes, colors[0]);
        }
    }
}

bool display_pixels(unsigned int *width, unsigned int *height)
{
    *width = fb.width;
    *height = fb.height;
    return present && fb.type == FB_RGB;
}

/* Koordinatlar mantıksaldır; factor, her pikselin ekranda kaplayacağı kare kenarıdır. */
void display_blit(const uint32_t *pixels, unsigned int stride, unsigned int x, unsigned int y,
                  unsigned int width, unsigned int height, unsigned int factor)
{
    unsigned int bytes = (fb.bpp + 7U) / 8;
    bool direct = bytes == 4 && factor == 1 && fb.red_shift == 16 && fb.green_shift == 8
               && fb.blue_shift == 0 && fb.red_size == 8;
    for (unsigned int row = y * factor; row < (y + height) * factor; ++row) {
        uint64_t line = fb.address + (uint64_t)row * fb.pitch + (uint64_t)x * factor * bytes;
        const uint32_t *source = pixels + (size_t)(row / factor) * stride + x;
        if (direct) {
            memcpy((void *)line, source, width * 4UL);
            continue;
        }
        for (unsigned int column = 0; column < width * factor; ++column, line += bytes) {
            put_pixel(line, bytes, pack(source[column / factor]));
        }
    }
}

bool display_present(void)
{
    return present;
}

void display_geometry(unsigned int *width, unsigned int *height)
{
    *width = columns;
    *height = rows;
}

void display_describe(char *buffer, size_t size)
{
    if (!present) {
        strlcpy(buffer, "none (serial only)", size);
    } else if (fb.type == FB_TEXT) {
        snprintf(buffer, size, "VGA text %ux%u", columns, rows);
    } else {
        snprintf(buffer, size, "%ux%u, %u bpp", fb.width, fb.height, fb.bpp);
    }
}

static uint8_t to_cp437(uint32_t codepoint)
{
    if (codepoint < 0x80) {
        return (uint8_t)codepoint;
    }
    switch (codepoint) {
    case L'ç': return 0x87;
    case L'Ç': return 0x80;
    case L'ö': return 0x94;
    case L'Ö': return 0x99;
    case L'ü': return 0x81;
    case L'Ü': return 0x9a;
    case L'ğ': return 'g';
    case L'Ğ': return 'G';
    case L'ı': return 'i';
    case L'İ': return 'I';
    case L'ş': return 's';
    case L'Ş': return 'S';
    case L'█': return 0xdb;
    case L'═': return 0xcd;
    case L'║': return 0xba;
    case L'╔': return 0xc9;
    case L'╗': return 0xbb;
    case L'╚': return 0xc8;
    case L'╝': return 0xbc;
    case L'─': return 0xc4;
    default: return '?';
    }
}

static uint8_t vga_color(uint8_t color)
{
    return (uint8_t)((color & 0x0a) | ((color & 1) << 2) | ((color >> 2) & 1));
}

void display_draw(unsigned int column, unsigned int row, uint32_t codepoint,
                  uint8_t foreground, uint8_t background)
{
    if (fb.type == FB_TEXT) {
        volatile uint16_t *cell =
            (volatile uint16_t *)(fb.address + (uint64_t)row * fb.pitch) + column;
        uint8_t attribute = (uint8_t)(vga_color(foreground) | ((vga_color(background) & 7) << 4));
        *cell = (uint16_t)(to_cp437(codepoint) | (attribute << 8));
        return;
    }
    const uint8_t *glyph =
        glyphs + (size_t)glyph_index[codepoint < UNICODE_RANGE ? codepoint : '?'] * glyph_height;
    unsigned int bytes = (fb.bpp + 7U) / 8;
    uint64_t base = fb.address + (uint64_t)row * glyph_height * scale * fb.pitch
                  + (uint64_t)column * GLYPH_WIDTH * scale * bytes;
    for (unsigned int y = 0; y < glyph_height * scale; ++y) {
        uint8_t bits = glyph[y / scale];
        uint64_t pixel = base + (uint64_t)y * fb.pitch;
        for (unsigned int x = 0; x < GLYPH_WIDTH * scale; ++x, pixel += bytes) {
            uint32_t color = colors[(bits & (0x80 >> (x / scale))) != 0 ? foreground : background];
            if (bytes == 4) {
                *(volatile uint32_t *)pixel = color;
            } else {
                for (unsigned int b = 0; b < bytes; ++b) {
                    ((volatile uint8_t *)pixel)[b] = (uint8_t)(color >> (b * 8));
                }
            }
        }
    }
}
