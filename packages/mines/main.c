#include "../../user/lib/ui.h"

enum { N = 10, MINES = 14, CELL = 36, TOP = 56 };

static struct ui ui;
static bool mine[N * N], opened[N * N], flag[N * N];
static bool placed, lost;
static int left;

static int around(int cell)
{
    int count = 0;
    for (int y = cell / N - 1; y <= cell / N + 1; ++y) {
        for (int x = cell % N - 1; x <= cell % N + 1; ++x) {
            count += x >= 0 && y >= 0 && x < N && y < N && mine[y * N + x] ? 1 : 0;
        }
    }
    return count;
}

static void restart(void)
{
    memset(mine, 0, sizeof(mine));
    memset(opened, 0, sizeof(opened));
    memset(flag, 0, sizeof(flag));
    placed = lost = false;
    left = N * N - MINES;
}

static void open_cell(int cell)
{
    if (opened[cell] || flag[cell]) {
        return;
    }
    opened[cell] = true;
    if (mine[cell]) {
        lost = true;
        return;
    }
    --left;
    if (around(cell) == 0) {
        for (int y = cell / N - 1; y <= cell / N + 1; ++y) {
            for (int x = cell % N - 1; x <= cell % N + 1; ++x) {
                if (x >= 0 && y >= 0 && x < N && y < N) {
                    open_cell(y * N + x);
                }
            }
        }
    }
}

int main(int argc, char **argv)
{
    static const uint32_t colors[] = { 0, 0x5ab4f0, 0x4fb477, 0xe06c6c, 0xa07be0, 0xd9a03a, 0x46b5b5, 0x909090, 0x909090 };
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Mayın Tarlası", N * CELL + 24, N * CELL + TOP + 12, false)) {
        return 1;
    }
    restart();
    bool right = false;
    while (ui_wait(&ui, 0)) {
        right = ui.pressed ? ui.right : right;
        do {
            char text[64];
            bool done = lost || left == 0;
            ui_repaint(&ui);
            if (lost) {
                strlcpy(text, "Mayına bastın!", sizeof(text));
            } else if (left == 0) {
                strlcpy(text, "Kazandın!", sizeof(text));
            } else {
                snprintf(text, sizeof(text), "%d güvenli kare kaldı", left);
            }
            ui_label(&ui, FONT_BOLD, 14, 18, lost ? ui.t.danger : ui.t.text, text);
            if (ui_button(&ui, (struct rect){ ui.s.width - 104, 10, 92, 34 }, NULL, "Yeni oyun", done)) {
                restart();
                continue;
            }
            for (int i = 0; i < N * N; ++i) {
                struct rect r = { 12 + i % N * CELL, TOP + i / N * CELL, CELL - 2, CELL - 2 };
                bool show_mine = lost && mine[i];
                gfx_round(&ui.s, r, 6, OPAQUE(show_mine ? ui.t.danger : opened[i] ? ui.t.base
                                              : ui_hover(&ui, r) ? ui.t.hover : ui.t.raised));
                if (show_mine) {
                    gfx_glyph16(&ui.s, r.x + 9, r.y + 9, 100, OPAQUE(0xffffff), glyph_find("mine"));
                } else if (opened[i] && around(i) != 0) {
                    char number[2] = { (char)('0' + around(i)), '\0' };
                    gfx_text_center(&ui.s, FONT_BOLD, r, OPAQUE(colors[around(i)]), number);
                } else if (flag[i]) {
                    gfx_round(&ui.s, (struct rect){ r.x + 11, r.y + 11, 12, 12 }, 6, OPAQUE(ui.t.accent));
                }
                if (!done && ui_clicked(&ui, r)) {
                    ui.again = true;
                    if (right) {
                        flag[i] = !flag[i] && !opened[i];
                        continue;
                    }
                    for (int m = 0; !placed && m < MINES;) {
                        int spot = (int)random_number(N * N);
                        if (spot != i && !mine[spot]) {
                            mine[spot] = true;
                            ++m;
                        }
                    }
                    placed = true;
                    open_cell(i);
                }
            }
        } while (ui_end(&ui));
    }
    return 0;
}
