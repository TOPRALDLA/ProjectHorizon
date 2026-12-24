#include "../../user/lib/ui.h"

/* Resimler 24 bit PPM (P6) olarak ~/Resimler klasörüne kaydedilir. */

enum { W = 640, H = 400, TOP = 52 };

static const uint32_t colors[] = { 0x16171b, 0xffffff, 0xe5534b, 0xf0a35a, 0xe6c84a, 0x57ab5a, 0x5ab4f0, 0xb083f0 };

static struct ui ui;
static uint32_t canvas[W * H];
static char message[96];

static void dot(int cx, int cy, int radius, uint32_t color)
{
    for (int y = -radius; y <= radius; ++y) {
        for (int x = -radius; x <= radius; ++x) {
            int px = cx + x, py = cy + y;
            if (x * x + y * y <= radius * radius && px >= 0 && py >= 0 && px < W && py < H) {
                canvas[py * W + px] = color;
            }
        }
    }
}

static void line(int x0, int y0, int x1, int y1, int radius, uint32_t color)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steps = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    for (int i = 0; i <= steps; ++i) {
        dot(x0 + (steps != 0 ? dx * i / steps : 0), y0 + (steps != 0 ? dy * i / steps : 0), radius, color);
    }
}

static void save(void)
{
    char home[TT_PATH_MAX], path[TT_PATH_MAX];
    struct tt_stat stat;
    home_path(home, sizeof(home));
    int number = 1;
    do {
        snprintf(path, sizeof(path), "%s/Resimler/resim-%d.ppm", home, number++);
    } while (SYS2(SYS_STAT, path, &stat) == 0);
    uint8_t *data = malloc(W * H * 3 + 16);
    if (data == NULL) {
        return;
    }
    size_t used = (size_t)snprintf((char *)data, 16, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; ++i) {
        data[used++] = (uint8_t)(canvas[i] >> 16);
        data[used++] = (uint8_t)(canvas[i] >> 8);
        data[used++] = (uint8_t)canvas[i];
    }
    int64_t result = store_file(path, data, used, TT_TRUNCATE);
    free(data);
    snprintf(message, sizeof(message), "%s", result == 0 ? base_name(path) : error_text(result));
}

int main(int argc, char **argv)
{
    int color = 0, radius = 4, last_x = -1, last_y = 0;
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Boya", W, H + TOP, false)) {
        return 1;
    }
    memset(canvas, 0xff, sizeof(canvas));
    while (ui_wait(&ui, 0)) {
        int x = ui.x, y = ui.y - TOP;
        if (ui.down && ui.press_y >= TOP) {
            line(last_x < 0 ? x : last_x, last_x < 0 ? y : last_y, x, y, radius, colors[color]);
            last_x = x;
            last_y = y;
        } else {
            last_x = -1;
        }
        do {
            ui_repaint(&ui);
            for (int i = 0; i < (int)ARRAY_SIZE(colors); ++i) {
                struct rect r = { 12 + i * 34, 11, 28, 28 };
                gfx_round(&ui.s, r, 14, OPAQUE(colors[i]));
                gfx_border(&ui.s, r, 14, i == color ? 3 : 1, OPAQUE(i == color ? ui.t.accent : ui.t.border));
                if (ui_clicked(&ui, r)) {
                    color = i;
                    ui.again = true;
                }
            }
            static const char *const sizes[] = { "İnce", "Orta", "Kalın" };
            for (int i = 0; i < 3; ++i) {
                int size = 1 + i * i * 2 + i;
                if (ui_button(&ui, (struct rect){ 292 + i * 58, 10, 54, 32 }, NULL, sizes[i], radius == size)) {
                    radius = size;
                }
            }
            if (ui_button(&ui, (struct rect){ 476, 10, 68, 32 }, NULL, "Temizle", false)) {
                memset(canvas, 0xff, sizeof(canvas));
            }
            if (ui_button(&ui, (struct rect){ 550, 10, 78, 32 }, NULL, "Kaydet", true)) {
                save();
                SYS1(SYS_NOTIFY, message);
            }
            gfx_blit(&ui.s, (struct rect){ 0, TOP, W, H }, canvas, W, 0, CORNER_ALL);
        } while (ui_end(&ui));
    }
    return 0;
}
