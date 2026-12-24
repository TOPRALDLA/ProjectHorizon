#include "../../user/lib/ui.h"

int main(int argc, char **argv)
{
    static struct ui ui;
    uint64_t started = 0, kept = 0;
    bool running = false;
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Saat", 380, 300, false)) {
        return 1;
    }
    while (ui_wait(&ui, running ? 50 : 500)) {
        do {
            struct tt_date date;
            char text[32];
            uint64_t now = (uint64_t)SYS0(SYS_UPTIME), shown = kept + (running ? now - started : 0);
            SYS1(SYS_DATE, &date);
            ui_repaint(&ui);
            snprintf(text, sizeof(text), "%02u:%02u", date.hour, date.minute);
            gfx_text_center(&ui.s, FONT_CLOCK, (struct rect){ 0, 6, 380, 120 }, OPAQUE(ui.t.accent), text);
            snprintf(text, sizeof(text), "%02u.%02u.%u", date.day, date.month, date.year);
            gfx_text_center(&ui.s, FONT_BODY, (struct rect){ 0, 122, 380, 24 }, OPAQUE(ui.t.muted), text);
            ui_card(&ui, (struct rect){ 16, 160, 348, 124 });
            snprintf(text, sizeof(text), "%02lu:%02lu,%lu", shown / 60000, shown / 1000 % 60, shown / 100 % 10);
            gfx_text_center(&ui.s, FONT_HEADING, (struct rect){ 16, 172, 348, 40 }, OPAQUE(ui.t.text), text);
            if (ui_button(&ui, (struct rect){ 76, 230, 110, 36 }, NULL, running ? "Durdur" : "Başlat", true)) {
                kept = shown;
                started = now;
                running = !running;
            }
            if (ui_button(&ui, (struct rect){ 194, 230, 110, 36 }, NULL, "Sıfırla", false)) {
                kept = 0;
                started = now;
            }
        } while (ui_end(&ui));
    }
    return 0;
}
