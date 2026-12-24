#include "../../user/lib/ui.h"

enum { W = 28, H = 20, CELL = 20 };

static struct ui ui;
static int body[W * H], length, food, direction, next_direction, score, best;
static bool over, started;

static void place_food(void)
{
    bool taken;
    do {
        food = (int)random_number(W * H);
        taken = false;
        for (int i = 0; i < length; ++i) {
            taken = taken || body[i] == food;
        }
    } while (taken);
}

static void restart(void)
{
    length = 4;
    for (int i = 0; i < length; ++i) {
        body[i] = H / 2 * W + W / 2 - i;
    }
    direction = next_direction = KEY_RIGHT;
    score = 0;
    over = false;
    place_food();
}

static void step(void)
{
    int x = body[0] % W, y = body[0] / W;
    direction = next_direction;
    x += direction == KEY_RIGHT ? 1 : direction == KEY_LEFT ? -1 : 0;
    y += direction == KEY_DOWN ? 1 : direction == KEY_UP ? -1 : 0;
    int head = y * W + x;
    over = x < 0 || y < 0 || x >= W || y >= H;
    for (int i = 0; i + 1 < length; ++i) {
        over = over || body[i] == head;
    }
    if (over) {
        best = score > best ? score : best;
        return;
    }
    bool ate = head == food;
    length += ate ? 1 : 0;
    memmove(body + 1, body, (size_t)(length - 1) * sizeof(*body));
    body[0] = head;
    if (ate) {
        ++score;
        place_food();
    }
}

static void turn(uint32_t key)
{
    int now = direction;
    bool vertical = now == KEY_UP || now == KEY_DOWN;
    if (((key == KEY_LEFT || key == KEY_RIGHT) && vertical) || ((key == KEY_UP || key == KEY_DOWN) && !vertical)) {
        next_direction = (int)key;
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Yılan", W * CELL + 24, H * CELL + 60, false)) {
        return 1;
    }
    restart();
    uint64_t due = 0;
    for (;;) {
        uint64_t now = (uint64_t)SYS0(SYS_UPTIME);
        bool moving = started && !over;
        if (!ui_wait(&ui, moving ? (due > now ? due - now : 1) : 0)) {
            return 0;
        }
        if (ui.key >= KEY_UP && ui.key <= KEY_RIGHT) {
            if (over) {
                restart();
            }
            started = true;
            turn(ui.key);
        }
        now = (uint64_t)SYS0(SYS_UPTIME);
        if (started && !over && now >= due) {
            step();
            due = now + (score > 25 ? 60 : 120 - (uint64_t)score * 2);
        }
        char text[64];
        ui_repaint(&ui);
        snprintf(text, sizeof(text), "Puan: %d    En iyi: %d", score, best);
        ui_label(&ui, FONT_BOLD, 14, 14, ui.t.text, text);
        gfx_round(&ui.s, (struct rect){ 12, 48, W * CELL, H * CELL }, 8, OPAQUE(ui.t.base));
        gfx_round(&ui.s, (struct rect){ 14 + food % W * CELL, 50 + food / W * CELL, CELL - 4, CELL - 4 }, 8, OPAQUE(ui.t.danger));
        for (int i = length - 1; i >= 0; --i) {
            gfx_round(&ui.s, (struct rect){ 13 + body[i] % W * CELL, 49 + body[i] / W * CELL, CELL - 2, CELL - 2 }, 6,
                      OPAQUE(i == 0 ? ui.t.accent : ui.t.success));
        }
        if (over || !started) {
            gfx_text_center(&ui.s, FONT_TITLE, (struct rect){ 12, 48, W * CELL, H * CELL / 2 }, OPAQUE(ui.t.text),
                            over ? "Oyun bitti! Yeniden başlamak için ok tuşuna bas" : "Başlamak için bir ok tuşuna bas");
        }
        ui_end(&ui);
    }
}
