#include "../lib/ui.h"

enum { HISTORY = 60, ROW = 28 };

static struct ui ui;
static struct tt_process list[128], before[128];
static int64_t count, before_count;
static uint64_t sampled;
static uint32_t usage[128];
static uint32_t cpu_history[HISTORY], memory_history[HISTORY];
static struct tt_sysinfo info;
static uint32_t selected;
static int scroll;
static char message[96];

static void sample(void)
{
    uint64_t now = (uint64_t)SYS0(SYS_UPTIME), elapsed = now - sampled, total = 0;
    if (elapsed < 900) {
        return;
    }
    memcpy(before, list, sizeof(list));
    before_count = count;
    count = SYS2(SYS_PROCESSES, list, ARRAY_SIZE(list));
    SYS1(SYS_SYSINFO, &info);
    for (int64_t i = 0; i < count; ++i) {
        usage[i] = 0;
        for (int64_t j = 0; j < before_count; ++j) {
            if (before[j].pid == list[i].pid) {
                usage[i] = (uint32_t)((list[i].cpu_ms - before[j].cpu_ms) * 100 / elapsed);
            }
        }
        total += usage[i];
    }
    memmove(cpu_history, cpu_history + 1, sizeof(cpu_history) - sizeof(*cpu_history));
    memmove(memory_history, memory_history + 1, sizeof(memory_history) - sizeof(*memory_history));
    total /= info.cpu_count != 0 ? info.cpu_count : 1;
    cpu_history[HISTORY - 1] = total > 100 ? 100 : (uint32_t)total;
    memory_history[HISTORY - 1] = (uint32_t)(info.memory_used * 100 / info.memory_total);
    sampled = now;
}

static void graph(struct rect r, const char *title, const char *value, const uint32_t *history)
{
    ui_card(&ui, r);
    ui_label(&ui, FONT_CAPTION, r.x + 14, r.y + 10, ui.t.muted, title);
    ui_label(&ui, FONT_BOLD, r.x + 14, r.y + 27, ui.t.text, value);
    int width = r.w - 28, bottom = r.y + r.h - 12;
    for (int i = 0; i < HISTORY; ++i) {
        int height = (int)history[i] * 44 / 100 + 1;
        int left = r.x + 14 + i * width / HISTORY, right = r.x + 14 + (i + 1) * width / HISTORY;
        gfx_fill(&ui.s, (struct rect){ left, bottom - height, right - left - 1, height }, OPAQUE(ui.t.accent));
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (!ui_open(&ui, "Sistem İzleyici", 620, 480, true)) {
        return 1;
    }
    while (ui_wait(&ui, 1000)) {
        sample();
        do {
            char text[96];
            ui_repaint(&ui);
            int half = (ui.s.width - 48) / 2;
            snprintf(text, sizeof(text), "%%%u, %u çekirdek", cpu_history[HISTORY - 1], info.cpu_count);
            graph((struct rect){ 16, 16, half, 112 }, "Programların işlemci kullanımı", text, cpu_history);
            snprintf(text, sizeof(text), "%lu / %lu MB", info.memory_used >> 20, info.memory_total >> 20);
            graph((struct rect){ 32 + half, 16, half, 112 }, "Bellek", text, memory_history);
            struct rect view = { 16, 168, ui.s.width - 32, ui.s.height - 168 - 52 };
            int columns[] = { view.x + 10, view.x + view.w - 250, view.x + view.w - 160, view.x + view.w - 80 };
            static const char *const heads[] = { "Program", "PID", "İşlemci", "Bellek" };
            for (int i = 0; i < 4; ++i) {
                ui_label(&ui, FONT_CAPTION, columns[i], 144, ui.t.muted, heads[i]);
            }
            scroll = ui_scroll(&ui, scroll, (int)count * ROW, view.h);
            ui.s.clip = view;
            for (int64_t i = 0; i < count; ++i) {
                struct rect r = { view.x, view.y + (int)i * ROW - scroll, view.w, ROW - 2 };
                if (ui_row(&ui, r, list[i].pid == selected)) {
                    selected = list[i].pid;
                    message[0] = '\0';
                }
                ui_label(&ui, FONT_BODY, columns[0], r.y + 4, ui.t.text, list[i].name);
                snprintf(text, sizeof(text), "%u", list[i].pid);
                ui_label(&ui, FONT_BODY, columns[1], r.y + 4, ui.t.muted, text);
                snprintf(text, sizeof(text), "%%%u", usage[i]);
                ui_label(&ui, FONT_BODY, columns[2], r.y + 4, ui.t.muted, text);
                snprintf(text, sizeof(text), "%lu KB", list[i].memory / 1024);
                ui_label(&ui, FONT_BODY, columns[3], r.y + 4, ui.t.muted, text);
            }
            ui.s.clip = (struct rect){ 0, 0, ui.s.width, ui.s.height };
            ui_label(&ui, FONT_BODY, 20, ui.s.height - 36, ui.t.danger, message);
            if (selected != 0 && ui_button(&ui, (struct rect){ ui.s.width - 136, ui.s.height - 44, 120, 34 }, NULL,
                                           "Sonlandır", false)) {
                int64_t result = SYS1(SYS_KILL, selected);
                if (result < 0) {
                    snprintf(message, sizeof(message), "Sonlandırılamadı: %s", error_text(result));
                }
                selected = 0;
            }
        } while (ui_end(&ui));
    }
    return 0;
}
