#include "../lib/ui.h"

enum { TOP = 52, PAD = 16, LIMIT = 262144 };

static struct ui ui;
static char *text;
static size_t length, cursor;
static char path[TT_PATH_MAX], status[128];
static struct ui_text name;
static bool naming, dirty;
static int scroll;

static void set_title(void)
{
    char title[TT_NAME_MAX];
    snprintf(title, sizeof(title), "%s%s", dirty ? "• " : "", path[0] != '\0' ? base_name(path) : "Yeni not");
    SYS2(SYS_WINDOW_TITLE, ui.window, title);
}

static size_t previous(size_t at)
{
    while (at != 0 && ((uint8_t)text[--at] & 0xc0) == 0x80) {
    }
    return at;
}

static size_t next(size_t at)
{
    if (at < length) {
        do {
            ++at;
        } while (at < length && ((uint8_t)text[at] & 0xc0) == 0x80);
    }
    return at;
}

static size_t line_start(size_t at)
{
    while (at != 0 && text[at - 1] != '\n') {
        --at;
    }
    return at;
}

static size_t line_end(size_t at)
{
    while (at < length && text[at] != '\n') {
        ++at;
    }
    return at;
}

static int width_between(size_t from, size_t to)
{
    char kept = text[to];
    text[to] = '\0';
    int width = gfx_text_width(FONT_BODY, text + from);
    text[to] = kept;
    return width;
}

static size_t position_at(size_t start, int x)
{
    size_t end = line_end(start), at = start;
    while (at < end && width_between(start, next(at)) - 4 < x) {
        at = next(at);
    }
    return at;
}

static void save(void)
{
    if (path[0] == '\0') {
        naming = true;
        strlcpy(name.text, "not.txt", sizeof(name.text));
        return;
    }
    int64_t result = store_file(path, text, length, TT_TRUNCATE);
    if (result < 0) {
        snprintf(status, sizeof(status), "Kaydedilemedi: %s", error_text(result));
    } else {
        dirty = false;
        snprintf(status, sizeof(status), "Kaydedildi");
    }
    set_title();
}

static void type_key(uint32_t key)
{
    size_t start = line_start(cursor);
    if (key == 19) {
        save();
    } else if (key == '\b' && cursor != 0) {
        size_t from = previous(cursor);
        memmove(text + from, text + cursor, length - cursor + 1);
        length -= cursor - from;
        cursor = from;
        dirty = true;
    } else if (key == KEY_DELETE && cursor < length) {
        size_t to = next(cursor);
        memmove(text + cursor, text + to, length - to + 1);
        length -= to - cursor;
        dirty = true;
    } else if (key == KEY_LEFT) {
        cursor = previous(cursor);
    } else if (key == KEY_RIGHT) {
        cursor = next(cursor);
    } else if (key == KEY_HOME) {
        cursor = start;
    } else if (key == KEY_END) {
        cursor = line_end(cursor);
    } else if (key == KEY_UP && start != 0) {
        cursor = position_at(line_start(start - 1), width_between(start, cursor));
    } else if (key == KEY_DOWN && line_end(cursor) < length) {
        cursor = position_at(line_end(cursor) + 1, width_between(start, cursor));
    } else if ((key == '\n' || key == '\t' || (key >= 32 && key < 0xe000)) && length + 8 < LIMIT) {
        char bytes[5] = "    ";
        size_t size = key == '\t' ? 4 : utf8_encode(key, bytes);
        memmove(text + cursor + size, text + cursor, length - cursor + 1);
        memcpy(text + cursor, bytes, size);
        cursor += size;
        length += size;
        dirty = true;
    }
}

static void draw_text(void)
{
    int line_height = gfx_font_height(FONT_BODY) + 4, cursor_line = 0, lines = 1;
    struct rect view = { 0, TOP, ui.s.width, ui.s.height - TOP };
    static size_t shown_cursor = (size_t)-1;
    for (size_t i = 0; i < length; ++i) {
        lines += text[i] == '\n' ? 1 : 0;
        cursor_line += i < cursor && text[i] == '\n' ? 1 : 0;
    }
    if (shown_cursor != cursor) {
        int top = cursor_line * line_height;
        scroll = top < scroll ? top : top + line_height + 24 > scroll + view.h ? top + line_height + 24 - view.h : scroll;
        shown_cursor = cursor;
    }
    scroll = ui_scroll(&ui, scroll, lines * line_height + 24, view.h);
    ui.s.clip = view;
    size_t start = 0;
    for (int line = 0; line < lines; ++line) {
        size_t end = line_end(start);
        int y = view.y + 10 + line * line_height - scroll;
        if (y + line_height > view.y && y < view.y + view.h) {
            char kept = text[end];
            text[end] = '\0';
            ui_label(&ui, FONT_BODY, PAD, y, ui.t.text, text + start);
            text[end] = kept;
            if (line == cursor_line && !naming) {
                int x = PAD + width_between(start, cursor);
                gfx_fill(&ui.s, (struct rect){ x, y, 2, line_height - 4 }, OPAQUE(ui.t.accent));
            }
            bool last = line + 1 == lines;
            if (ui.pressed && ui.y >= view.y && ui.y >= y && (ui.y < y + line_height || last)) {
                cursor = shown_cursor = position_at(start, ui.x - PAD);
                ui.again = true;
            }
        }
        start = end + 1;
    }
    ui.s.clip = (struct rect){ 0, 0, ui.s.width, ui.s.height };
}

static void draw_bar(void)
{
    gfx_fill(&ui.s, (struct rect){ 0, 0, ui.s.width, TOP }, OPAQUE(ui.t.base));
    if (naming) {
        bool enter = ui.key == '\n', cancel = ui.key == KEY_ESCAPE;
        ui_field(&ui, (struct rect){ 12, 10, ui.s.width - 220, 32 }, &name, "Dosya adı", true);
        bool accept = ui_button(&ui, (struct rect){ ui.s.width - 196, 10, 88, 32 }, NULL, "Kaydet", true);
        cancel = ui_button(&ui, (struct rect){ ui.s.width - 100, 10, 88, 32 }, NULL, "Vazgeç", false) || cancel;
        if ((accept || enter) && name.text[0] != '\0') {
            char home[TT_PATH_MAX], folder[TT_PATH_MAX];
            home_path(home, sizeof(home));
            join_path(folder, sizeof(folder), home, "Belgeler");
            join_path(path, sizeof(path), folder, name.text);
            naming = false;
            save();
            ui.again = true;
        } else if (cancel) {
            naming = false;
            ui.again = true;
        }
        return;
    }
    if (ui_button(&ui, (struct rect){ 12, 10, 100, 32 }, "disk", "Kaydet", true)) {
        save();
    }
    if (ui_button(&ui, (struct rect){ 120, 10, 84, 32 }, "plus", "Yeni", false)) {
        const char *const self[] = { "notes", NULL };
        run("/usr/bin/notes", self, -1, false);
    }
    gfx_text_fit(&ui.s, FONT_BODY, 220, 17, ui.s.width - 232, OPAQUE(ui.t.muted), status);
}

int main(int argc, char **argv)
{
    text = malloc(LIMIT);
    if (text == NULL || !ui_open(&ui, "Yeni not", 640, 460, true)) {
        return 1;
    }
    text[0] = '\0';
    if (argc > 1) {
        char *data = load_file(argv[1], &length);
        if (data == NULL || length >= LIMIT) {
            length = 0;
            snprintf(status, sizeof(status), "Dosya açılamadı");
        } else {
            memcpy(text, data, length + 1);
            strlcpy(path, argv[1], sizeof(path));
        }
        free(data);
    }
    set_title();
    while (ui_wait(&ui, 0)) {
        if (!naming && ui.key != 0) {
            bool before = dirty;
            status[0] = '\0';
            type_key(ui.key);
            if (before != dirty) {
                set_title();
            }
            if (naming) {
                ui.key = 0;
            }
        }
        do {
            ui_repaint(&ui);
            draw_text();
            draw_bar();
        } while (ui_end(&ui));
    }
    return 0;
}
