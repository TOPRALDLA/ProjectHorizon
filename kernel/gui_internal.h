#ifndef TTOS_GUI_INTERNAL_H
#define TTOS_GUI_INTERNAL_H

#include <ttos/gfx.h>
#include <ttos/gui.h>
#include <ttos/users.h>

/* gui.c, gui_shell.c ve gui_login.c arasında paylaşılan durum; gui_mutex korur. */

enum gui_mode { MODE_SETUP, MODE_WELCOME, MODE_SIGN_IN, MODE_DESKTOP };

enum {
    MAX_WINDOWS = 32, MAX_APPS = 48, EVENT_QUEUE = 64,
    TITLE_HEIGHT = 36, WINDOW_RADIUS = 12, SHADOW = 18,
    PANEL_HEIGHT = 44, PANEL_GAP = 8, PANEL_RADIUS = 16, WORK_BOTTOM = PANEL_HEIGHT + 2 * PANEL_GAP,
};

struct window {
    bool used, minimized, maximized, resizable, raw_keys;
    int id;
    uint32_t pid;
    char title[TT_NAME_MAX], app[24];
    struct rect frame, restore;     /* Başlık çubuğu dahil dış çerçeve. */
    int content_width, content_height, min_width, min_height;
    uint32_t *pixels;
    uint64_t pages, address;
    struct tt_event events[EVENT_QUEUE];
    uint32_t head, tail;
};

struct text_field {
    char text[64];
    bool secret;
};

enum gui_action {
    ACTION_NONE, ACTION_LAUNCH, ACTION_SIGN_IN, ACTION_SETUP, ACTION_LOGOUT, ACTION_RESTART,
    ACTION_POWER_OFF,
};

struct gui_state {
    int width, height, factor;
    enum gui_mode mode;
    bool session, busy, menu_open;
    struct tt_user user;
    struct tt_theme theme;
    uint32_t *back, *wallpaper, *blurred;
    int mouse_x, mouse_y;
    uint32_t buttons;
    struct window windows[MAX_WINDOWS];
    int order[MAX_WINDOWS], order_count;    /* Son öğe en üstteki pencere. */
    struct app_entry apps[MAX_APPS];
    int app_count;
    struct text_field search;
    char toast[128], error[96];
    uint64_t toast_until;
    uint64_t transition;    /* Menü ve giriş ekranı animasyonunun başlangıcı. */
};

extern struct gui_state gui;

void gui_invalidate(struct rect r);
void gui_invalidate_all(void);
void gui_request(enum gui_action action, const char *text, const char *secret, const char *extra, bool flag);
int gui_animation(int duration_ms);
void gui_draw_logo(struct surface *s, int x, int y, int size, uint32_t color);
void gui_clock_text(char *time, size_t time_size, char *date, size_t date_size);
struct window *gui_top_window(void);
void gui_focus_window(struct window *window);
void gui_close_window(struct window *window);
void gui_field_key(struct text_field *field, uint32_t key);
void gui_draw_button(struct surface *s, struct rect r, const char *glyph, const char *label, bool accent);

void shell_draw_desktop(struct surface *s);
void shell_draw_overlay(struct surface *s);
bool shell_mouse_down(int x, int y);
void shell_mouse_move(int x, int y);
bool shell_key(uint32_t key);
void shell_toggle_menu(bool open);

void login_draw(struct surface *s);
void login_mouse_down(int x, int y);
void login_key(uint32_t key);
void login_enter(enum gui_mode mode);
void login_failed(const char *message);

#endif
