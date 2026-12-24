#include "../../user/lib/ui.h"

/* Kayan nokta kullanılmadığından sayılar milyonda bir hassasiyetli tamsayıdır. */

enum { UNIT = 1000000 };
#define LIMIT 1000000000000000L

static struct ui ui;
static int64_t value, stored;
static char operation, shown[48] = "0";
static int decimals = -1;
static bool fresh = true, error;

static void show(int64_t number)
{
    uint64_t size = (uint64_t)(number < 0 ? -number : number);
    int length = snprintf(shown, sizeof(shown), "%s%lu", number < 0 ? "-" : "", size / UNIT);
    if (size % UNIT != 0) {
        length += snprintf(shown + length, sizeof(shown) - (size_t)length, ",%06lu", size % UNIT);
        while (shown[length - 1] == '0') {
            shown[--length] = '\0';
        }
    }
}

static void calculate(void)
{
    int64_t whole, rest, result = value;
    if (operation == '+') {
        result = stored + value;
    } else if (operation == '-') {
        result = stored - value;
    } else if (operation == '*') {
        whole = value / UNIT;
        rest = value % UNIT;
        int64_t size = stored < 0 ? -stored : stored, times = whole < 0 ? -whole : whole;
        error = times != 0 && size > LIMIT / times;
        result = error ? 0 : stored * whole + stored / UNIT * rest + stored % UNIT * rest / UNIT;
    } else if (operation == '/') {
        error = value == 0;
        if (!error) {
            whole = stored / value;
            rest = stored % value;
            error = whole > LIMIT / UNIT || whole < -LIMIT / UNIT;
            result = whole * UNIT;
            for (int64_t step = UNIT / 10; step != 0 && !error; step /= 10) {
                rest *= 10;
                result += rest / value * step;
                rest %= value;
            }
        }
    }
    error = error || result > LIMIT || result < -LIMIT;
    value = error ? 0 : result;
    operation = 0;
    fresh = true;
}

static void press(char key)
{
    static const int64_t steps[] = { UNIT, 100000, 10000, 1000, 100, 10, 1 };
    if (key == 'C' || error) {
        value = stored = 0;
        operation = 0;
        fresh = true;
        error = false;
        show(0);
        if (key == 'C') {
            return;
        }
    }
    if (key >= '0' && key <= '9') {
        if (fresh) {
            value = 0;
            decimals = -1;
            fresh = false;
        }
        if (decimals < 0 && value < LIMIT / 10) {
            value = value * 10 + (key - '0') * (int64_t)UNIT;
        } else if (decimals >= 0 && decimals < 6) {
            value += (key - '0') * steps[++decimals];
        }
    } else if (key == ',') {
        if (fresh) {
            value = 0;
            fresh = false;
        }
        decimals = decimals < 0 ? 0 : decimals;
    } else if (key == 'n') {
        value = -value;
    } else if (key == '=') {
        if (operation != 0) {
            calculate();
        }
    } else {
        if (operation != 0 && !fresh) {
            calculate();
        }
        if (!error) {
            stored = value;
            operation = key;
            fresh = true;
        }
    }
    if (error) {
        strlcpy(shown, "Hesaplanamadı", sizeof(shown));
    } else {
        show(value);
    }
}

int main(int argc, char **argv)
{
    static const char keys[] = "Cn /789*456-123+0,=";
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Hesap Makinesi", 296, 404, false)) {
        return 1;
    }
    while (ui_wait(&ui, 0)) {
        uint32_t key = ui.key == '\n' ? '=' : ui.key == '.' ? ',' : ui.key == KEY_ESCAPE ? 'C' : ui.key;
        for (const char *p = keys; *p != '\0'; ++p) {
            if (key == (uint32_t)*p && key != ' ' && key != 'n') {
                press(*p);
            }
        }
        do {
            char label[4] = "", mark[2] = { operation, '\0' };
            ui_repaint(&ui);
            ui_card(&ui, (struct rect){ 12, 12, 272, 72 });
            enum font_face face = gfx_text_width(FONT_HEADING, shown) < 220 ? FONT_HEADING : FONT_TITLE;
            ui_label(&ui, face, 268 - gfx_text_width(face, shown), 36, ui.t.text, shown);
            ui_label(&ui, FONT_BOLD, 24, 18, ui.t.accent, mark);
            for (int i = 0; keys[i] != '\0'; ++i) {
                char c = keys[i];
                bool wide = c == '=';
                struct rect r = { 12 + i % 4 * 69, 96 + i / 4 * 60, wide ? 134 : 65, 56 };
                if (c == ' ') {
                    continue;
                }
                label[0] = c;
                bool accent = c == '=' || c == '+' || c == '-' || c == '*' || c == '/';
                if (ui_button(&ui, r, NULL, c == 'n' ? "+/-" : c == '*' ? "×" : c == '/' ? "÷" : label, accent)) {
                    press(c);
                }
            }
        } while (ui_end(&ui));
    }
    return 0;
}
