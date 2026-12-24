#include "../lib/ui.h"

enum { CELL_W = 8, CELL_H = 16, PAD = 8, RANGE = 0x2700 };

static const uint32_t dark_colors[16] = {
    0x16171b, 0xff6b6b, 0x6ee7a8, 0xffd84a, 0x7cc4ff, 0xd2a8ff, 0x76e3ea, 0xe6e9ee,
    0x7d858f, 0xff8f8f, 0x8ff0be, 0xffe27a, 0xa4d6ff, 0xe0c2ff, 0x9beef3, 0xffffff,
};
static const uint32_t light_colors[16] = {
    0xfafbfc, 0xc93c37, 0x1f8a4c, 0x946200, 0x2a6fb8, 0x8250df, 0x1b7c83, 0x22272e,
    0x66707b, 0xa40e26, 0x116329, 0x7d4e00, 0x0550ae, 0x6639ba, 0x136069, 0x000000,
};

static struct ui ui;
static const uint8_t *glyphs;
static uint16_t index_of[RANGE];
static uint32_t *cells;
static struct tt_pty_state state;
static int pty;

static bool load_fixed_font(void)
{
    size_t size;
    const uint8_t *data = (const uint8_t *)load_file("/usr/share/fonts/fixed.psf", &size);
    if (data == NULL) {
        return false;
    }
    size_t count = (data[2] & 1) != 0 ? 512 : 256;
    const uint8_t *p = data + 4 + count * CELL_H;
    glyphs = data + 4;
    for (size_t glyph = 0; glyph < count; ++glyph) {
        bool sequence = false;
        for (; p + 2 <= data + size; p += 2) {
            uint16_t code = (uint16_t)(p[0] | (p[1] << 8));
            if (code == 0xffff) {
                p += 2;
                break;
            }
            sequence = sequence || code == 0xfffe;
            if (!sequence && code < RANGE) {
                index_of[code] = (uint16_t)glyph;
            }
        }
    }
    return true;
}

static void draw_cell(int column, int row, uint32_t cell, bool cursor)
{
    const uint32_t *colors = ui.t.dark != 0 ? dark_colors : light_colors;
    uint32_t code = cell & 0xffff, fore = colors[(cell >> 16) & 15], back = colors[(cell >> 20) & 15];
    int left = PAD + column * CELL_W, top = PAD + row * CELL_H;
    if (cursor) {
        back = ui.t.accent;
        fore = ui.t.accent_text;
    }
    if (left + CELL_W > ui.s.width || top + CELL_H > ui.s.height) {
        return;
    }
    const uint8_t *glyph = glyphs + (code < RANGE && index_of[code] != 0 ? index_of[code] : index_of['?']) * CELL_H;
    for (int y = 0; y < CELL_H; ++y) {
        uint32_t *line = ui.s.pixels + (size_t)(top + y) * (size_t)ui.s.stride + left;
        for (int x = 0; x < CELL_W; ++x) {
            line[x] = (glyph[y] & (0x80 >> x)) != 0 ? fore : back;
        }
    }
}

static void open_size(int mode)
{
    int columns = (ui.s.width - 2 * PAD) / CELL_W, rows = (ui.s.height - 2 * PAD) / CELL_H;
    int64_t result = SYS3(SYS_PTY_OPEN, columns, rows, mode);
    if (result >= 0) {
        pty = (int)result;
        state.columns = (uint32_t)columns;
        state.rows = (uint32_t)rows;
        free(cells);
        cells = calloc((size_t)columns * (size_t)rows, sizeof(*cells));
    } else if (mode == 0) {
        exit(1);
    }
}

int main(int argc, char **argv)
{
    if (!load_fixed_font() || !ui_open(&ui, "Terminal", 736, 448, true)) {
        return 1;
    }
    open_size(0);
    const char *const shell[] = { "sh", argc > 1 ? argv[1] : NULL, NULL };
    struct tt_spawn request = { "/bin/sh", shell, -1, pty, 0 };
    int64_t child = SYS1(SYS_SPAWN, &request);
    if (child < 0) {
        return 1;
    }
    int width = ui.s.width, height = ui.s.height;
    while (ui_wait(&ui, 300)) {
        if (width != ui.s.width || height != ui.s.height) {
            width = ui.s.width;
            height = ui.s.height;
            open_size(pty + 1);
        }
        int scroll = ui.wheel * -3;
        if (ui.key != 0) {
            SYS2(SYS_PTY_INPUT, pty, ui.key == KEY_ESCAPE ? 27 : ui.key);
            scroll = -100000;
        }
        SYS4(SYS_PTY_CELLS, pty, cells, &state, scroll);
        ui_repaint(&ui);
        for (uint32_t row = 0; row < state.rows; ++row) {
            for (uint32_t column = 0; column < state.columns; ++column) {
                draw_cell((int)column, (int)row, cells[row * state.columns + column],
                          row == state.cursor_y && column == state.cursor_x);
            }
        }
        ui_end(&ui);
        /* Kabuk çıktıysa pencere de kapanır. */
        struct tt_process list[128];
        int64_t count = SYS2(SYS_PROCESSES, list, ARRAY_SIZE(list));
        bool alive = false;
        for (int64_t i = 0; i < count; ++i) {
            alive = alive || list[i].pid == (uint32_t)child;
        }
        if (!alive) {
            break;
        }
    }
    return 0;
}
