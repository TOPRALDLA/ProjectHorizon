#include <ttos/lib.h>
#include <ttos/platform.h>

#include "gui_internal.h"

/* Yüzen panel, uygulama menüsü ve masaüstü simgeleri. */

enum {
    MENU_WIDTH = 560, MENU_HEIGHT = 540, MENU_COLUMNS = 5, TASK_WIDTH = 150, ICON_CELL_W = 112, ICON_CELL_H = 92,
};

static int selected;
static int desktop_selected = -1;
static uint64_t last_click;

static struct rect panel_rect(void)
{
    return (struct rect){ PANEL_GAP, gui.height - PANEL_GAP - PANEL_HEIGHT, gui.width - 2 * PANEL_GAP,
                          PANEL_HEIGHT };
}

static struct rect menu_rect(void)
{
    int height = gui.height - WORK_BOTTOM - 16 < MENU_HEIGHT ? gui.height - WORK_BOTTOM - 16 : MENU_HEIGHT;
    int slide = (256 - gui_animation(190)) * 24 / 256;
    return (struct rect){ PANEL_GAP, gui.height - WORK_BOTTOM - height + slide, MENU_WIDTH, height };
}

/* Büyük/küçük harfe bakmayan arama; Türkçe harfler yaklaşık karşılıklarına iner. */
static uint32_t fold(uint32_t c)
{
    switch (c) {
    case L'ı': case L'I': case L'İ': return 'i';
    case L'ş': case L'Ş': return 's';
    case L'ğ': case L'Ğ': return 'g';
    case L'ç': case L'Ç': return 'c';
    case L'ö': case L'Ö': return 'o';
    case L'ü': case L'Ü': return 'u';
    default: return c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
}

static size_t fold_text(const char *text, char *output, size_t size)
{
    struct utf8_decoder decoder = { 0 };
    uint32_t codepoint;
    size_t length = 0;
    for (; *text != '\0' && length + 1 < size; ++text) {
        if (utf8_decode(&decoder, (uint8_t)*text, &codepoint)) {
            output[length++] = (char)fold(codepoint);
        }
    }
    output[length] = '\0';
    return length;
}

static bool matches(const struct app_entry *app)
{
    char name[64], query[64];
    fold_text(app->name, name, sizeof(name));
    size_t length = fold_text(gui.search.text, query, sizeof(query));
    for (const char *p = name; ; ++p) {
        if (strncmp(p, query, length) == 0) {
            return true;
        }
        if (*p == '\0') {
            return false;
        }
    }
}

static int filtered_app(int index)
{
    for (int i = 0; i < gui.app_count; ++i) {
        if (matches(&gui.apps[i]) && index-- == 0) {
            return i;
        }
    }
    return -1;
}

static struct rect app_cell(int index)
{
    struct rect m = menu_rect();
    int width = (m.w - 32) / MENU_COLUMNS;
    return (struct rect){ m.x + 16 + index % MENU_COLUMNS * width, m.y + 76 + index / MENU_COLUMNS * 100, width, 96 };
}

static struct rect session_button(int index)
{
    struct rect m = menu_rect();
    return (struct rect){ m.x + m.w - 16 - (index + 1) * 44, m.y + m.h - 52, 36, 36 };
}

static struct rect desktop_cell(int index)
{
    int rows = (gui.height - WORK_BOTTOM - 16) / ICON_CELL_H;
    rows = rows < 1 ? 1 : rows;
    return (struct rect){ 12 + index / rows * ICON_CELL_W, 16 + index % rows * ICON_CELL_H, ICON_CELL_W,
                          ICON_CELL_H };
}

static int desktop_app(int index)
{
    for (int i = 0; i < gui.app_count; ++i) {
        if (gui.apps[i].desktop && index-- == 0) {
            return i;
        }
    }
    return -1;
}

static const char *base_name(const char *path)
{
    const char *name = path;
    for (; *path != '\0'; ++path) {
        name = *path == '/' ? path + 1 : name;
    }
    return name;
}

static struct window *window_of(const struct app_entry *app)
{
    for (int i = gui.order_count - 1; i >= 0; --i) {
        struct window *w = &gui.windows[gui.order[i]];
        char name[sizeof(w->app)];
        strlcpy(name, base_name(app->exec), sizeof(name));
        if (strcmp(w->app, name) == 0) {
            return w;
        }
    }
    return NULL;
}

static const struct app_entry *app_of(const struct window *w)
{
    for (int i = 0; i < gui.app_count; ++i) {
        char name[sizeof(w->app)];
        strlcpy(name, base_name(gui.apps[i].exec), sizeof(name));
        if (strcmp(w->app, name) == 0) {
            return &gui.apps[i];
        }
    }
    return NULL;
}

/* Görev çubuğu önce sabitlenmiş, sonra sabitlenmemiş açık pencereleri gösterir. */
struct task {
    const struct app_entry *app;
    struct window *window;
    struct rect rect;
};

static int collect_tasks(struct task *tasks, int capacity)
{
    struct rect p = panel_rect();
    int count = 0, x = p.x + 56;
    for (int i = 0; i < gui.app_count && count < capacity; ++i) {
        if (gui.apps[i].pinned && window_of(&gui.apps[i]) == NULL) {
            tasks[count++] = (struct task){ &gui.apps[i], NULL, { x, p.y + 4, 36, 36 } };
            x += 40;
        }
    }
    for (int i = 0; i < MAX_WINDOWS && count < capacity; ++i) {
        struct window *w = &gui.windows[i];
        if (w->used && x + TASK_WIDTH < p.x + p.w - 200) {
            tasks[count++] = (struct task){ app_of(w), w, { x, p.y + 4, TASK_WIDTH, 36 } };
            x += TASK_WIDTH + 4;
        }
    }
    return count;
}

static void launch(int app)
{
    if (app >= 0) {
        gui_request(ACTION_LAUNCH, gui.apps[app].exec, NULL, NULL, false);
    }
    shell_toggle_menu(false);
}

void shell_toggle_menu(bool open)
{
    if (gui.menu_open != open) {
        gui.menu_open = open;
        gui.search.text[0] = '\0';
        selected = 0;
        if (open) {
            gui.transition = time_ns();
        }
        gui_invalidate_all();
    }
}

static void glass(struct surface *s, struct rect r, int radius)
{
    const struct tt_theme *t = &gui.theme;
    if (rect_intersect(r, s->clip).w == 0) {
        return;
    }
    gfx_shadow(s, r, radius, SHADOW, 70);
    gfx_blit(s, r, gui.blurred + r.y * gui.width + r.x, gui.width, radius, CORNER_ALL);
    gfx_round(s, r, radius, ALPHA(t->dark ? 0x1b1d22 : 0xf7f9fb, 189));
    gfx_border(s, r, radius, 1, ALPHA(0xffffff, t->dark ? 36 : 120));
}

void shell_draw_desktop(struct surface *s)
{
    bool dark = gui.theme.dark != 0;
    for (int i = 0, app; (app = desktop_app(i)) >= 0; ++i) {
        struct rect cell = desktop_cell(i);
        if (i == desktop_selected || rect_contains(cell, gui.mouse_x, gui.mouse_y)) {
            gfx_round(s, cell, 12, ALPHA(0xffffff, i == desktop_selected ? 60 : 30));
        }
        gfx_icon(s, (struct rect){ cell.x + (cell.w - 48) / 2, cell.y + 8, 48, 48 }, gui.apps[app].color,
                 gui.apps[app].glyph);
        struct rect label = { cell.x + 4, cell.y + 62, cell.w - 8, 20 }, below = label;
        ++below.y;
        gfx_text_center(s, FONT_BODY, below, dark ? ALPHA(0x000000, 150) : ALPHA(0xffffff, 200), gui.apps[app].name);
        gfx_text_center(s, FONT_BODY, label, OPAQUE(dark ? 0xffffff : gui.theme.text), gui.apps[app].name);
    }
}

static void draw_menu(struct surface *s)
{
    const struct tt_theme *t = &gui.theme;
    struct rect m = menu_rect();
    glass(s, m, 18);
    struct rect search = { m.x + 20, m.y + 18, m.w - 40, 40 };
    gfx_round(s, search, 20, ALPHA(t->raised, 230));
    gfx_border(s, search, 20, 1, OPAQUE(t->accent));
    gfx_glyph16(s, search.x + 14, search.y + 12, 100, OPAQUE(t->muted), glyph_find("search"));
    int text_y = search.y + (search.h - gfx_font_height(FONT_BODY)) / 2, x = search.x + 42;
    if (gui.search.text[0] == '\0') {
        gfx_text(s, FONT_BODY, x, text_y, OPAQUE(t->muted), "Uygulama ara");
    } else {
        x = gfx_text(s, FONT_BODY, x, text_y, OPAQUE(t->text), gui.search.text);
    }
    gfx_fill(s, (struct rect){ x, text_y, 2, gfx_font_height(FONT_BODY) }, OPAQUE(t->accent));

    int index = 0;
    for (int app; (app = filtered_app(index)) >= 0; ++index) {
        struct rect cell = app_cell(index);
        if (cell.y + cell.h > m.y + m.h - 64) {
            break;
        }
        if (index == selected || rect_contains(cell, gui.mouse_x, gui.mouse_y)) {
            gfx_round(s, cell, 12, ALPHA(t->accent, index == selected ? 50 : 30));
        }
        gfx_icon(s, (struct rect){ cell.x + (cell.w - 48) / 2, cell.y + 10, 48, 48 }, gui.apps[app].color,
                 gui.apps[app].glyph);
        gfx_text_center(s, FONT_BODY, (struct rect){ cell.x + 4, cell.y + 64, cell.w - 8, 22 }, OPAQUE(t->text),
                        gui.apps[app].name);
    }
    if (index == 0) {
        gfx_text_center(s, FONT_BODY, (struct rect){ m.x, m.y + 120, m.w, 30 }, OPAQUE(t->muted),
                        "Uygulama bulunamadı");
    }
    gfx_fill(s, (struct rect){ m.x + 16, m.y + m.h - 62, m.w - 32, 1 }, ALPHA(t->text, 30));
    gfx_round(s, (struct rect){ m.x + 20, m.y + m.h - 52, 36, 36 }, 18, OPAQUE(t->accent));
    gfx_glyph16(s, m.x + 30, m.y + m.h - 42, 100, OPAQUE(t->accent_text), glyph_find("user"));
    gfx_text_fit(s, FONT_BOLD, m.x + 66, m.y + m.h - 44, 240, OPAQUE(t->text), gui.user.full_name);
    static const char *const glyphs[] = { "power", "restart", "logout", "lock" };
    for (int i = 0; i < 4; ++i) {
        gui_draw_button(s, session_button(i), glyphs[i], NULL, false);
    }
}

void shell_draw_overlay(struct surface *s)
{
    const struct tt_theme *t = &gui.theme;
    struct rect p = panel_rect();
    if (gui.menu_open) {
        draw_menu(s);
    }
    struct rect area = { 0, p.y - SHADOW, gui.width, gui.height - p.y + SHADOW };
    if (rect_intersect(area, s->clip).h == 0) {
        return;
    }
    glass(s, p, PANEL_RADIUS);
    struct rect start = { p.x + 8, p.y + 4, 40, 36 };
    if (gui.menu_open || rect_contains(start, gui.mouse_x, gui.mouse_y)) {
        gfx_round(s, start, 12, ALPHA(t->accent, 46));
    }
    gui_draw_logo(s, start.x + 8, start.y + 6, 24, t->accent);

    struct task tasks[MAX_WINDOWS + MAX_APPS];
    int count = collect_tasks(tasks, (int)ARRAY_SIZE(tasks));
    const struct window *top = gui_top_window();
    for (int i = 0; i < count; ++i) {
        struct rect r = tasks[i].rect;
        bool focused = tasks[i].window != NULL && tasks[i].window == top;
        if (focused || rect_contains(r, gui.mouse_x, gui.mouse_y)) {
            gfx_round(s, r, 12, focused ? ALPHA(t->accent, 46) : ALPHA(t->text, 24));
        }
        if (tasks[i].app != NULL) {
            gfx_icon(s, (struct rect){ r.x + 6, r.y + 6, 24, 24 }, tasks[i].app->color, tasks[i].app->glyph);
        }
        if (tasks[i].window != NULL) {
            gfx_text_fit(s, FONT_BODY, r.x + 38, r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, r.w - 46,
                         OPAQUE(t->text), tasks[i].window->title);
            int width = focused ? 24 : 8;
            gfx_round(s, (struct rect){ r.x + (r.w - width) / 2, r.y + r.h - 3, width, 3 }, 1, OPAQUE(t->accent));
        }
    }
    char time[16], date[48], layout[8];
    gui_clock_text(time, sizeof(time), date, sizeof(date));
    int right = p.x + p.w - 16;
    int line = gfx_font_height(FONT_CAPTION);
    gfx_text(s, FONT_BOLD, right - gfx_text_width(FONT_BOLD, time), p.y + 4, OPAQUE(t->text), time);
    gfx_text(s, FONT_CAPTION, right - gfx_text_width(FONT_CAPTION, date), p.y + PANEL_HEIGHT - line - 4,
             OPAQUE(t->muted), date);
    strlcpy(layout, strcmp(keyboard_layout(), "tr") == 0 ? "TR" : "EN", sizeof(layout));
    gfx_text_center(s, FONT_BOLD, (struct rect){ right - 150 - 24, p.y, 24, p.h }, OPAQUE(t->muted), layout);
}

bool shell_mouse_down(int x, int y)
{
    struct rect p = panel_rect();
    if (gui.menu_open) {
        if (!rect_contains(menu_rect(), x, y)) {
            shell_toggle_menu(false);
            return true;
        }
        static const enum gui_action actions[] = { ACTION_POWER_OFF, ACTION_RESTART, ACTION_LOGOUT };
        for (int i = 0; i < 3; ++i) {
            if (rect_contains(session_button(i), x, y)) {
                gui_request(actions[i], NULL, NULL, NULL, false);
                shell_toggle_menu(false);
                return true;
            }
        }
        if (rect_contains(session_button(3), x, y)) {
            shell_toggle_menu(false);
            gui_lock();
            return true;
        }
        for (int i = 0, app; (app = filtered_app(i)) >= 0; ++i) {
            if (rect_contains(app_cell(i), x, y)) {
                launch(app);
                break;
            }
        }
        return true;
    }
    if (y >= p.y) {
        if (x < p.x + 52) {
            shell_toggle_menu(true);
            return true;
        }
        if (x > p.x + p.w - 200 && x < p.x + p.w - 160) {
            keyboard_set_layout(strcmp(keyboard_layout(), "tr") == 0 ? "us" : "tr");
            gui_invalidate(p);
            return true;
        }
        struct task tasks[MAX_WINDOWS + MAX_APPS];
        int count = collect_tasks(tasks, (int)ARRAY_SIZE(tasks));
        for (int i = 0; i < count; ++i) {
            if (!rect_contains(tasks[i].rect, x, y)) {
                continue;
            }
            if (tasks[i].window == NULL) {
                launch((int)(tasks[i].app - gui.apps));
            } else if (tasks[i].window == gui_top_window()) {
                tasks[i].window->minimized = true;
                gui_invalidate_all();
            } else {
                gui_focus_window(tasks[i].window);
            }
            break;
        }
        return true;
    }
    for (int i = gui.order_count - 1; i >= 0; --i) {
        const struct window *w = &gui.windows[gui.order[i]];
        if (!w->minimized && rect_contains(w->frame, x, y)) {
            return false;
        }
    }
    uint64_t now = time_ns();
    int hit = -1;
    for (int i = 0; desktop_app(i) >= 0; ++i) {
        hit = rect_contains(desktop_cell(i), x, y) ? i : hit;
    }
    if (hit >= 0 && hit == desktop_selected && now - last_click < 500000000) {
        launch(desktop_app(hit));
        hit = -1;
    }
    desktop_selected = hit;
    last_click = now;
    gui_invalidate_all();
    return true;
}

void shell_mouse_move(int x, int y)
{
    static bool on_desktop;
    struct rect p = panel_rect();
    if (gui.menu_open) {
        gui_invalidate(menu_rect());
    }
    if (y >= p.y - 24) {
        gui_invalidate(p);
    }
    bool desktop = x < 12 + 2 * ICON_CELL_W;
    if (desktop || on_desktop) {
        gui_invalidate((struct rect){ 0, 0, 12 + 2 * ICON_CELL_W, gui.height - WORK_BOTTOM });
    }
    on_desktop = desktop;
}

bool shell_key(uint32_t key)
{
    if (!gui.menu_open) {
        return false;
    }
    int step = key == KEY_LEFT ? -1 : key == KEY_RIGHT ? 1 : key == KEY_UP ? -MENU_COLUMNS
             : key == KEY_DOWN ? MENU_COLUMNS : 0;
    if (key == KEY_ESCAPE) {
        shell_toggle_menu(false);
    } else if (key == '\n') {
        int app = filtered_app(selected);
        if (app >= 0) {
            launch(app);
        }
    } else if (step != 0) {
        if (selected + step >= 0 && filtered_app(selected + step) >= 0) {
            selected += step;
        }
    } else {
        gui_field_key(&gui.search, key);
        selected = 0;
    }
    gui_invalidate(menu_rect());
    return true;
}
