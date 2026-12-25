#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/mutex.h>
#include <ttos/platform.h>
#include <ttos/process.h>
#include <ttos/storage.h>
#include <ttos/tty.h>
#include <ttos/version.h>
#include <ttos/vfs.h>

#include "gui_internal.h"

/*
 * Bileştirici. Girdi, kesmeden bir halkaya yazılır; ekranın tek sahibi gui
 * thread'idir. Yalnız değişen dikdörtgen yeniden çizilir. Yavaş işler
 * (parola özeti, program açma) gui-worker thread'ine bırakılır.
 */

enum { INPUT_QUEUE = 256, RESIZE_GRIP = 10, CURSOR_W = 13, CURSOR_H = 20 };
#define WINDOW_BASE (USER_BASE + 0x80000000UL)
#define WINDOW_STRIDE 0x8000000UL

struct input {
    bool key, scancode, pressed;
    uint32_t code, buttons;
    int dx, dy, wheel;
};

struct request {
    enum gui_action action;
    char text[128], secret[64], extra[64];
    bool flag;
};

extern const uint8_t ui_font_start[];

struct gui_state gui;
static struct mutex gui_mutex;
static spinlock_t input_lock = SPINLOCK_INIT;
static struct input inputs[INPUT_QUEUE];
static uint32_t input_head, input_tail;
static bool enabled, shown;
static struct rect dirty;
static spinlock_t request_lock = SPINLOCK_INIT;
static struct request pending;
static int next_window = 1;
static struct window *grabbed;
static enum { GRAB_NONE, GRAB_MOVE, GRAB_RESIZE, GRAB_CONTENT } grab;
static int grab_x, grab_y;
static struct rect resize_preview;
static uint64_t last_title_click;
static char pending_toast[128];

static const char *const cursor_art[CURSOR_H] = {
    "#", "##", "#.#", "#..#", "#...#", "#....#", "#.....#", "#......#", "#.......#", "#........#",
    "#.........#", "#......#####", "#...#..#", "#..##..#", "#.#  #..#", "##   #..#", "#     #..#",
    "      #..#", "       ##", "",
};

static void wake(void)
{
    sched_wake(&inputs);
}

void gui_invalidate(struct rect r)
{
    uint64_t flags = spin_lock_irqsave(&input_lock);
    dirty = rect_union(dirty, rect_intersect(r, (struct rect){ 0, 0, gui.width, gui.height }));
    wake();
    spin_unlock_irqrestore(&input_lock, flags);
}

void gui_invalidate_all(void)
{
    gui_invalidate((struct rect){ 0, 0, gui.width, gui.height });
}

static void push_input(const struct input *input)
{
    uint64_t flags = spin_lock_irqsave(&input_lock);
    struct input *last = &inputs[(input_head - 1) % INPUT_QUEUE];
    if (!input->key && input_head != input_tail && !last->key && last->buttons == input->buttons
        && input->wheel == 0 && last->wheel == 0) {
        last->dx += input->dx;
        last->dy += input->dy;
    } else if (input_head - input_tail < INPUT_QUEUE) {
        inputs[input_head++ % INPUT_QUEUE] = *input;
    }
    wake();
    spin_unlock_irqrestore(&input_lock, flags);
}

void gui_key(uint32_t key)
{
    push_input(&(struct input){ .key = true, .code = key });
}

void gui_scancode(uint32_t code, bool pressed)
{
    if (gui_visible()) {
        push_input(&(struct input){ .key = true, .scancode = true, .pressed = pressed, .code = code });
    }
}

void gui_mouse(int dx, int dy, uint32_t buttons, int wheel)
{
    if (gui_visible()) {
        push_input(&(struct input){ .buttons = buttons, .dx = dx, .dy = dy, .wheel = wheel });
    }
}

bool gui_visible(void)
{
    return __atomic_load_n(&shown, __ATOMIC_RELAXED);
}

void gui_show(bool visible)
{
    if (!enabled) {
        return;
    }
    __atomic_store_n(&shown, visible, __ATOMIC_SEQ_CST);
    tty_set_visible(!visible);
    if (visible) {
        gui_invalidate_all();
    }
}

void gui_lock(void)
{
    gui_key(KEY_SUPER | 0x10000);
}

/* Geçen sürenin yumuşatılmış (ease-out) payı: 0-256. */
int gui_animation(int duration)
{
    int64_t elapsed = (int64_t)((time_ns() - gui.transition) / 1000000);
    if (elapsed >= duration) {
        return 256;
    }
    int64_t left = 256 - elapsed * 256 / duration;
    return (int)(256 - left * left * left / 65536);
}

void gui_request(enum gui_action action, const char *text, const char *secret, const char *extra, bool flag)
{
    uint64_t flags = spin_lock_irqsave(&request_lock);
    if (pending.action == ACTION_NONE) {
        pending.action = action;
        strlcpy(pending.text, text != NULL ? text : "", sizeof(pending.text));
        strlcpy(pending.secret, secret != NULL ? secret : "", sizeof(pending.secret));
        strlcpy(pending.extra, extra != NULL ? extra : "", sizeof(pending.extra));
        pending.flag = flag;
        gui.busy = action != ACTION_LAUNCH;
        sched_wake(&pending);
    }
    spin_unlock_irqrestore(&request_lock, flags);
}

/* ---- Tema ve duvar kâğıdı ---- */

static void apply_theme(bool dark, uint32_t accent)
{
    struct tt_theme *t = &gui.theme;
    if (dark) {
        *t = (struct tt_theme){ 1, accent, 0x04121c, 0x0e0f12, 0x16171b, 0x1f2025, 0x282a30,
                                0xf2f4f7, 0xa3a9b3, 0x2a2e35, 0xff6b6b, 0x6ee7a8 };
    } else {
        *t = (struct tt_theme){ 0, gfx_mix(accent, 0x103050, 90), 0xffffff, 0xf3f5f8, 0xfafbfc,
                                0xffffff, 0xe6eaf0, 0x1a1d22, 0x5d646d, 0xd4d9e0, 0xd64545, 0x2f9e62 };
    }
    t->accent = dark ? gfx_mix(accent, 0xffffff, 40) : t->accent;
}

static uint32_t wall_accent = 0x5ab4f0;

/* >w< desenli piksel duvar kâğıdı: degrade üstünde -12 derece dönük simge döşemesi. */
static void build_wallpaper(void)
{
    static const char *const motifs[] = { "face", "folder", "horizon", "terminal", "gear", "face", "owl",
                                          "bag", "note", "snake", "chart", "clock" };
    enum { STEP = 84, PIXEL = 3, COS = 64104, SIN = 13626 };
    bool dark = gui.theme.dark != 0;
    uint32_t accent = wall_accent;
    uint32_t middle = gfx_mix(dark ? 0x193944 : 0xf4faff, accent, dark ? 174 : 102);
    uint32_t top = gfx_mix(middle, 0xeef8ff, dark ? 46 : 115);
    uint32_t bottom = gfx_mix(middle, 0x14313f, dark ? 46 : 26);
    uint32_t ink = gfx_mix(dark ? 0x071c24 : 0x193f64, accent, dark ? 33 : 118);
    const uint16_t *glyphs[ARRAY_SIZE(motifs)];
    for (size_t i = 0; i < ARRAY_SIZE(motifs); ++i) {
        glyphs[i] = glyph_find(motifs[i]);
    }
    for (int y = 0; y < gui.height; ++y) {
        int split = gui.height * 52 / 100;
        uint32_t color = y < split ? gfx_mix(top, middle, (unsigned int)(y * 256 / split))
                       : gfx_mix(middle, bottom, (unsigned int)((y - split) * 256 / (gui.height - split)));
        for (int x = 0; x < gui.width; ++x) {
            int64_t u = ((int64_t)x * COS - (int64_t)y * SIN) >> 16;
            int64_t v = ((int64_t)x * SIN + (int64_t)y * COS) >> 16;
            u += 100 * STEP;
            int64_t row = v / STEP;
            u += (row & 1) * STEP / 2;
            int64_t cx = u % STEP - 18, cy = v % STEP - 18;
            uint32_t pixel = color;
            if (cx >= 0 && cy >= 0 && cx < 16 * PIXEL && cy < 16 * PIXEL && cx % PIXEL != 2
                && cy % PIXEL != 2) {
                size_t motif = (size_t)(u / STEP + row * 5) % ARRAY_SIZE(motifs);
                if ((glyphs[motif][cy / PIXEL] & (0x8000U >> (cx / PIXEL))) != 0) {
                    pixel = gfx_mix(color, ink, 215);
                }
            }
            gui.wallpaper[y * gui.width + x] = pixel;
        }
    }
}

/* Cam yüzeyler için duvar kâğıdının bulanığı: 8 kat küçült, yumuşat, geri büyüt. */
static void build_blur(void)
{
    enum { FACTOR = 8, RADIUS = 3 };
    int w = gui.width / FACTOR + 1, h = gui.height / FACTOR + 1;
    uint32_t *small = kmalloc((size_t)w * (size_t)h * 8), *other = small + w * h;
    if (small == NULL) {
        memcpy(gui.blurred, gui.wallpaper, (size_t)gui.width * (size_t)gui.height * 4);
        return;
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint32_t r = 0, g = 0, b = 0;
            for (int i = 0; i < 16; ++i) {
                int sx = x * FACTOR + i % 4 * 2, sy = y * FACTOR + i / 4 * 2;
                sx = sx < gui.width ? sx : gui.width - 1;
                sy = sy < gui.height ? sy : gui.height - 1;
                uint32_t c = gui.wallpaper[sy * gui.width + sx];
                r += (c >> 16) & 255;
                g += (c >> 8) & 255;
                b += c & 255;
            }
            small[y * w + x] = (r / 16) << 16 | (g / 16) << 8 | b / 16;
        }
    }
    for (int pass = 0; pass < 4; ++pass) {
        uint32_t *from = pass % 2 == 0 ? small : other, *to = pass % 2 == 0 ? other : small;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint32_t r = 0, g = 0, b = 0;
                for (int i = -RADIUS; i <= RADIUS; ++i) {
                    int sx = pass % 2 == 0 ? x + i : x, sy = pass % 2 == 0 ? y : y + i;
                    sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
                    sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
                    uint32_t c = from[sy * w + sx];
                    r += (c >> 16) & 255;
                    g += (c >> 8) & 255;
                    b += c & 255;
                }
                enum { COUNT = 2 * RADIUS + 1 };
                to[y * w + x] = (r / COUNT) << 16 | (g / COUNT) << 8 | b / COUNT;
            }
        }
    }
    for (int y = 0; y < gui.height; ++y) {
        for (int x = 0; x < gui.width; ++x) {
            int sx = x / FACTOR, sy = y / FACTOR;
            int nx = sx + 1 < w ? sx + 1 : sx, ny = sy + 1 < h ? sy + 1 : sy;
            unsigned int fx = (unsigned int)(x % FACTOR) * 32, fy = (unsigned int)(y % FACTOR) * 32;
            gui.blurred[y * gui.width + x] =
                gfx_mix(gfx_mix(small[sy * w + sx], small[sy * w + nx], fx),
                        gfx_mix(small[ny * w + sx], small[ny * w + nx], fx), fy);
        }
    }
    kfree(small);
}

static void refresh_theme(bool dark, uint32_t accent)
{
    wall_accent = accent;
    apply_theme(dark, accent);
    build_wallpaper();
    build_blur();
}

static void theme_path(char path[TT_PATH_MAX])
{
    snprintf(path, TT_PATH_MAX, "/home/%s/.config/miyabiland", gui.user.name);
}

static void load_user_theme(void)
{
    char path[TT_PATH_MAX];
    uint64_t accent = 0x5ab4f0;
    bool dark = true;
    theme_path(path);
    char *text = vfs_load(path, 0, NULL);
    if (text != NULL && strlen(text) > 2 && text[1] == ' ') {
        size_t length = strlen(text);
        if (text[length - 1] == '\n') {
            text[length - 1] = '\0';
        }
        dark = text[0] != '0';
        parse_u64(text + 2, &accent);
    }
    kfree(text);
    refresh_theme(dark, (uint32_t)accent & 0xffffff);
}

void gui_theme(struct tt_theme *theme)
{
    *theme = gui.theme;
}

static void post_event(struct window *w, const struct tt_event *event)
{
    struct tt_event *last = &w->events[(w->head - 1) % EVENT_QUEUE];
    if (w->head != w->tail && last->type == event->type
        && (event->type == TT_EVENT_MOVE || event->type == TT_EVENT_PTY || event->type == TT_EVENT_RESIZE)) {
        *last = *event;
    } else if (w->head - w->tail < EVENT_QUEUE) {
        w->events[w->head++ % EVENT_QUEUE] = *event;
    }
    sched_wake(w);
}

static spinlock_t event_lock = SPINLOCK_INIT;

static void send_event(struct window *w, struct tt_event event)
{
    uint64_t flags = spin_lock_irqsave(&event_lock);
    post_event(w, &event);
    spin_unlock_irqrestore(&event_lock, flags);
}

int gui_theme_set(struct process *process, bool dark, uint32_t accent)
{
    char path[TT_PATH_MAX], text[32];
    mutex_lock(&gui_mutex);
    if (!gui.session || process->login_uid != gui.user.uid) {
        mutex_unlock(&gui_mutex);
        return TT_EPERM;
    }
    theme_path(path);
    int length = snprintf(text, sizeof(text), "%u %u\n", dark ? 1 : 0, accent);
    vfs_store(path, text, (size_t)length, 0600, gui.user.uid);
    refresh_theme(dark, accent);
    for (int i = 0; i < gui.order_count; ++i) {
        send_event(&gui.windows[gui.order[i]], (struct tt_event){ .type = TT_EVENT_THEME });
    }
    mutex_unlock(&gui_mutex);
    gui_invalidate_all();
    return 0;
}

/* ---- Pencereler ---- */

struct window *gui_top_window(void)
{
    for (int i = gui.order_count - 1; i >= 0; --i) {
        struct window *w = &gui.windows[gui.order[i]];
        if (!w->minimized) {
            return w;
        }
    }
    return NULL;
}

static struct rect window_area(const struct window *w)
{
    return (struct rect){ w->frame.x - SHADOW, w->frame.y - SHADOW, w->frame.w + 2 * SHADOW,
                          w->frame.h + 2 * SHADOW + 6 };
}

static struct rect content_rect(const struct window *w)
{
    return (struct rect){ w->frame.x + 1, w->frame.y + TITLE_HEIGHT, w->frame.w - 2,
                          w->frame.h - TITLE_HEIGHT - 1 };
}

void gui_focus_window(struct window *window)
{
    int index = (int)(window - gui.windows), position = 0;
    window->minimized = false;
    for (int i = 0; i < gui.order_count; ++i) {
        if (gui.order[i] != index) {
            gui.order[position++] = gui.order[i];
        }
    }
    gui.order[position] = index;
    gui_invalidate_all();
}

void gui_close_window(struct window *window)
{
    send_event(window, (struct tt_event){ .type = TT_EVENT_CLOSE });
}

static void request_size(struct window *w, struct rect frame)
{
    w->frame = frame;
    send_event(w, (struct tt_event){ .type = TT_EVENT_RESIZE, .x = frame.w - 2,
                                     .y = frame.h - TITLE_HEIGHT - 1 });
    gui_invalidate_all();
}

static void toggle_maximize(struct window *w)
{
    if (!w->resizable) {
        return;
    }
    if (w->maximized) {
        w->maximized = false;
        request_size(w, w->restore);
    } else {
        w->restore = w->frame;
        w->maximized = true;
        request_size(w, (struct rect){ 0, 0, gui.width, gui.height - WORK_BOTTOM });
    }
}

static struct window *find_window(const struct process *process, int id)
{
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (gui.windows[i].used && gui.windows[i].id == id && gui.windows[i].pid == process->pid) {
            return &gui.windows[i];
        }
    }
    return NULL;
}

static bool allocate_pixels(struct process *process, struct window *w, int width, int height)
{
    uint64_t pages = ALIGN_UP((uint64_t)width * (uint64_t)height * 4, PAGE_SIZE) / PAGE_SIZE;
    uint32_t *pixels = pmm_alloc(pages);
    if (pixels == NULL) {
        return false;
    }
    for (int i = 0; i < width * height; ++i) {
        pixels[i] = gui.theme.surface;
    }
    if (w->pixels != NULL) {
        user_unmap(process, w->address, w->pages);
    }
    if (!user_map(process, w->address, (uint64_t)pixels, pages, true)) {
        pmm_free(pixels, pages);
        if (w->pixels != NULL) {
            user_map(process, w->address, (uint64_t)w->pixels, w->pages, true);
        }
        return false;
    }
    if (w->pixels != NULL) {
        pmm_free(w->pixels, w->pages);
    }
    w->pixels = pixels;
    w->pages = pages;
    w->content_width = width;
    w->content_height = height;
    return true;
}

static bool valid_size(int width, int height)
{
    return width >= 64 && height >= 32 && width <= gui.width && height <= gui.height;
}

int gui_window_create(struct process *process, struct tt_window *request)
{
    int result = TT_ENOMEM;
    mutex_lock(&gui_mutex);
    if (!enabled || !gui.session || process->login_uid != gui.user.uid) {
        mutex_unlock(&gui_mutex);
        return TT_EPERM;
    }
    int max_height = gui.height - WORK_BOTTOM - TITLE_HEIGHT - 1;
    int width = request->width > gui.width - 2 ? gui.width - 2 : request->width;
    int height = request->height > max_height ? max_height : request->height;
    for (int i = 0; valid_size(width, height) && i < MAX_WINDOWS; ++i) {
        struct window *w = &gui.windows[i];
        if (w->used) {
            continue;
        }
        memset(w, 0, sizeof(*w));
        w->address = WINDOW_BASE + (uint64_t)i * WINDOW_STRIDE;
        w->pid = process->pid;
        if (!allocate_pixels(process, w, width, height)) {
            break;
        }
        w->id = next_window++;
        w->resizable = request->resizable != 0;
        w->min_width = request->min_width > 160 ? request->min_width : 160;
        w->min_height = request->min_height > 80 ? request->min_height : 80;
        strlcpy(w->title, request->title, sizeof(w->title));
        strlcpy(w->app, process->name, sizeof(w->app));
        int shift = gui.order_count % 6 * 28;
        w->frame = (struct rect){ (gui.width - width) / 2 - 56 + shift,
                                  (max_height - height) / 2 - 40 + shift, width + 2,
                                  height + TITLE_HEIGHT + 1 };
        int limit_x = gui.width - w->frame.w, limit_y = gui.height - WORK_BOTTOM - w->frame.h;
        w->frame.x = w->frame.x > limit_x ? limit_x : w->frame.x;
        w->frame.y = w->frame.y > limit_y ? limit_y : w->frame.y;
        w->frame.x = w->frame.x < 0 ? 0 : w->frame.x;
        w->frame.y = w->frame.y < 0 ? 0 : w->frame.y;
        w->used = true;
        gui.order[gui.order_count++] = i;
        request->pixels = (uint32_t *)w->address;
        request->width = width;
        request->height = height;
        result = w->id;
        break;
    }
    mutex_unlock(&gui_mutex);
    gui_invalidate_all();
    return result;
}

int gui_window_event(struct process *process, int id, struct tt_event *event, uint64_t milliseconds)
{
    mutex_lock(&gui_mutex);
    struct window *w = find_window(process, id);
    mutex_unlock(&gui_mutex);
    if (w == NULL) {
        return TT_EBADF;
    }
    uint64_t end = milliseconds == TT_NO_WAIT ? 0 : time_ns() + milliseconds * 1000000;
    uint64_t flags = spin_lock_irqsave(&event_lock);
    while (w->head == w->tail && !process->killed) {
        uint64_t now = time_ns();
        if (milliseconds != 0 && now >= end) {
            break;
        }
        sched_block_user(w, &event_lock, milliseconds != 0 ? (end - now) / 1000000 + 1 : 0);
    }
    bool available = w->head != w->tail;
    *event = available ? w->events[w->tail++ % EVENT_QUEUE] : (struct tt_event){ 0 };
    spin_unlock_irqrestore(&event_lock, flags);
    return available ? 1 : 0;
}

int gui_window_present(struct process *process, int id)
{
    mutex_lock(&gui_mutex);
    const struct window *w = find_window(process, id);
    struct rect area = w != NULL && !w->minimized ? content_rect(w) : (struct rect){ 0 };
    mutex_unlock(&gui_mutex);
    if (area.w != 0) {
        gui_invalidate(area);
    }
    return w != NULL ? 0 : TT_EBADF;
}

int gui_window_resize(struct process *process, int id, struct tt_window *request)
{
    int result = TT_EINVAL;
    mutex_lock(&gui_mutex);
    struct window *w = find_window(process, id);
    if (w != NULL && valid_size(request->width, request->height)) {
        result = allocate_pixels(process, w, request->width, request->height) ? 0 : TT_ENOMEM;
        request->pixels = (uint32_t *)w->address;
        request->width = w->content_width;
        request->height = w->content_height;
    }
    mutex_unlock(&gui_mutex);
    return result;
}

int gui_window_keys(struct process *process, int id, bool enabled_keys)
{
    mutex_lock(&gui_mutex);
    struct window *w = find_window(process, id);
    if (w != NULL) {
        w->raw_keys = enabled_keys;
    }
    mutex_unlock(&gui_mutex);
    return w != NULL ? 0 : TT_EBADF;
}

int gui_window_title(struct process *process, int id, const char *title)
{
    mutex_lock(&gui_mutex);
    struct window *w = find_window(process, id);
    if (w != NULL) {
        strlcpy(w->title, title, sizeof(w->title));
    }
    mutex_unlock(&gui_mutex);
    gui_invalidate_all();
    return w != NULL ? 0 : TT_EBADF;
}

/* tty_write kilitleri altında çağrılabildiğinden gui_mutex alınmaz. */
void gui_pty_changed(uint32_t owner)
{
    uint64_t flags = spin_lock_irqsave(&event_lock);
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (gui.windows[i].used && gui.windows[i].pid == owner) {
            post_event(&gui.windows[i], &(struct tt_event){ .type = TT_EVENT_PTY });
        }
    }
    spin_unlock_irqrestore(&event_lock, flags);
}

void gui_process_exit(struct process *process)
{
    bool changed = false;
    tty_pty_release(process->pid);
    mutex_lock(&gui_mutex);
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        struct window *w = &gui.windows[i];
        if (!w->used || w->pid != process->pid) {
            continue;
        }
        int position = 0;
        for (int o = 0; o < gui.order_count; ++o) {
            if (gui.order[o] != i) {
                gui.order[position++] = gui.order[o];
            }
        }
        gui.order_count = position;
        if (grabbed == w) {
            grabbed = NULL;
            grab = GRAB_NONE;
        }
        uint64_t flags = spin_lock_irqsave(&event_lock);
        w->used = false;
        spin_unlock_irqrestore(&event_lock, flags);
        pmm_free(w->pixels, w->pages);
        w->pixels = NULL;
        changed = true;
    }
    mutex_unlock(&gui_mutex);
    if (changed) {
        gui_invalidate_all();
    }
}

/* Masaüstünden açılan süreçlerin tty'si ya yoktur ya da pencere terminalidir. */
bool gui_owns_process(const struct process *process)
{
    return process->tty == NULL || strncmp(tty_name(process->tty), "pty", 3) == 0;
}

/* ---- Programlar ---- */

static void load_apps_from(const char *directory)
{
    struct tt_stat stat;
    for (uint32_t i = 0; gui.app_count < MAX_APPS && vfs_readdir(directory, i, 0, &stat) == 1; ++i) {
        char path[TT_PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", directory, stat.name);
        char *text = vfs_load(path, 0, NULL);
        if (text != NULL && app_parse(text, &gui.apps[gui.app_count])) {
            ++gui.app_count;
        }
        kfree(text);
    }
}

void gui_reload_apps(void)
{
    mutex_lock(&gui_mutex);
    gui.app_count = 0;
    load_apps_from("/usr/apps");
    load_apps_from("/opt/apps");
    mutex_unlock(&gui_mutex);
    gui_invalidate_all();
}

void gui_notify(const char *message)
{
    uint64_t flags = spin_lock_irqsave(&input_lock);
    strlcpy(pending_toast, message, sizeof(pending_toast));
    wake();
    spin_unlock_irqrestore(&input_lock, flags);
}

/* ---- Çizim ---- */

void gui_draw_logo(struct surface *s, int x, int y, int size, uint32_t color)
{
    gfx_glyph16(s, x, y, size * 100 / 16, OPAQUE(color), glyph_find("horizon"));
}

void gui_draw_button(struct surface *s, struct rect r, const char *glyph, const char *label, bool accent)
{
    const struct tt_theme *t = &gui.theme;
    bool hover = rect_contains(r, gui.mouse_x, gui.mouse_y);
    uint32_t face = accent ? t->accent : hover ? t->hover : t->raised;
    uint32_t ink = accent ? t->accent_text : t->text;
    gfx_round(s, r, r.h / 2, ALPHA(face, accent && hover ? 220 : 235));
    int width = (glyph != NULL ? 16 : 0) + (label != NULL ? gfx_text_width(FONT_BODY, label) : 0)
              + (glyph != NULL && label != NULL ? 8 : 0);
    int x = r.x + (r.w - width) / 2;
    if (glyph != NULL) {
        gfx_glyph16(s, x, r.y + (r.h - 16) / 2, 100, OPAQUE(ink), glyph_find(glyph));
        x += 24;
    }
    if (label != NULL) {
        gfx_text(s, FONT_BODY, x, r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, OPAQUE(ink), label);
    }
}

void gui_clock_text(char *time, size_t time_size, char *date, size_t date_size)
{
    static const char *const months[] = { "Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran", "Temmuz",
                                          "Ağustos", "Eylül", "Ekim", "Kasım", "Aralık" };
    static const char *const days[] = { "Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma",
                                        "Cumartesi" };
    static const unsigned int offsets[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    static struct rtc_time t;
    static uint64_t read_at;
    if (read_at == 0 || time_ns() - read_at > 900000000) {
        rtc_read(&t);
        read_at = time_ns() + 1;
    }
    unsigned int month = t.month >= 1 && t.month <= 12 ? t.month - 1 : 0;
    unsigned int year = t.year - (t.month < 3 ? 1 : 0);
    unsigned int day = (year + year / 4 - year / 100 + year / 400 + offsets[month] + t.day) % 7;
    snprintf(time, time_size, "%02u:%02u", t.hour, t.minute);
    snprintf(date, date_size, "%u %s %s", t.day, months[month], days[day]);
}

static struct rect title_button(const struct window *w, int index)
{
    return (struct rect){ w->frame.x + w->frame.w - 10 - (index + 1) * 28, w->frame.y + 6, 24, 24 };
}

static void draw_title_button(struct surface *s, const struct window *w, int index)
{
    const struct tt_theme *t = &gui.theme;
    struct rect r = title_button(w, index);
    bool hover = grab == GRAB_NONE && rect_contains(r, gui.mouse_x, gui.mouse_y);
    uint32_t ink = OPAQUE(hover && index == 0 ? 0xffffff : t->text);
    if (hover) {
        gfx_round(s, r, 12, OPAQUE(index == 0 ? t->danger : t->hover));
    }
    int x = r.x + 7, y = r.y + 7;
    if (index == 0) {
        for (int i = 0; i < 10; ++i) {
            gfx_fill(s, (struct rect){ x + i, y + i, i < 9 ? 2 : 1, 1 }, ink);
            gfx_fill(s, (struct rect){ x + 9 - i, y + i, i > 0 ? 2 : 1, 1 }, ink);
        }
    } else if (index == 1) {
        gfx_border(s, (struct rect){ x, y, 10, 10 }, 2, 1, ink);
    } else {
        gfx_fill(s, (struct rect){ x, y + 5, 10, 1 }, ink);
    }
}

static void draw_window(struct surface *s, const struct window *w, bool focused)
{
    const struct tt_theme *t = &gui.theme;
    if (rect_intersect(window_area(w), s->clip).w == 0) {
        return;
    }
    int radius = w->maximized ? 0 : WINDOW_RADIUS;
    if (!w->maximized) {
        struct rect below = w->frame;
        below.y += 4;
        gfx_shadow(s, below, radius, SHADOW, focused ? 110 : 60);
    }
    gfx_round(s, w->frame, radius, OPAQUE(focused ? t->surface : t->base));
    struct rect content = content_rect(w), source = content;
    source.w = w->content_width < content.w ? w->content_width : content.w;
    source.h = w->content_height < content.h ? w->content_height : content.h;
    bool exact = source.w == content.w && source.h == content.h;
    gfx_blit(s, source, w->pixels, w->content_width, exact && radius != 0 ? radius - 1 : 0, CORNER_BOTTOM);
    gfx_border(s, w->frame, radius, 1, focused ? ALPHA(t->accent, 150) : OPAQUE(t->border));
    gfx_text_fit(s, FONT_BOLD, w->frame.x + 16, w->frame.y + (TITLE_HEIGHT - gfx_font_height(FONT_BOLD)) / 2,
                 w->frame.w - 120, OPAQUE(focused ? t->text : t->muted), w->title);
    draw_title_button(s, w, 0);
    if (w->resizable) {
        draw_title_button(s, w, 1);
    }
    draw_title_button(s, w, 2);
}

static void draw_cursor(struct surface *s)
{
    for (int y = 0; y < CURSOR_H; ++y) {
        for (int x = 0; cursor_art[y][x] != '\0'; ++x) {
            char c = cursor_art[y][x];
            if (c != ' ') {
                gfx_fill(s, (struct rect){ gui.mouse_x + x, gui.mouse_y + y, 1, 1 },
                         c == '#' ? OPAQUE(0x101418) : OPAQUE(0xffffff));
            }
        }
    }
}

static void draw_toast(struct surface *s)
{
    const struct tt_theme *t = &gui.theme;
    if (gui.toast[0] == '\0' || gui.mode != MODE_DESKTOP) {
        return;
    }
    int width = gfx_text_width(FONT_BODY, gui.toast) + 48;
    width = width > gui.width - 40 ? gui.width - 40 : width;
    struct rect r = { (gui.width - width) / 2, 20, width, 42 };
    gfx_shadow(s, r, 21, SHADOW, 90);
    gfx_round(s, r, 21, OPAQUE(t->raised));
    gfx_border(s, r, 21, 1, OPAQUE(t->border));
    gfx_text_center(s, FONT_BODY, (struct rect){ r.x + 16, r.y, r.w - 32, r.h }, OPAQUE(t->text), gui.toast);
}

static void draw(struct rect area)
{
    struct surface s = gfx_surface(gui.back, gui.width, gui.height);
    s.clip = area;
    if (gui.mode == MODE_DESKTOP) {
        gfx_blit(&s, (struct rect){ 0, 0, gui.width, gui.height }, gui.wallpaper, gui.width, 0, CORNER_ALL);
        shell_draw_desktop(&s);
        const struct window *top = gui_top_window();
        for (int i = 0; i < gui.order_count; ++i) {
            const struct window *w = &gui.windows[gui.order[i]];
            if (!w->minimized) {
                draw_window(&s, w, w == top);
            }
        }
        if (grab == GRAB_RESIZE) {
            gfx_border(&s, resize_preview, WINDOW_RADIUS, 2, OPAQUE(gui.theme.accent));
        }
        shell_draw_overlay(&s);
    } else {
        login_draw(&s);
    }
    draw_toast(&s);
    draw_cursor(&s);
}

/* ---- Girdi ---- */

void gui_field_key(struct text_field *field, uint32_t key)
{
    size_t length = strlen(field->text);
    if (key == '\b') {
        while (length != 0 && ((uint8_t)field->text[--length] & 0xc0) == 0x80) {
        }
        field->text[length] = '\0';
    } else if (key >= 32 && key < 0xe000 && length + 4 < sizeof(field->text)) {
        length += utf8_encode(key, field->text + length);
        field->text[length] = '\0';
    }
}

static void send_mouse(struct window *w, uint32_t type, uint32_t button)
{
    struct rect r = content_rect(w);
    send_event(w, (struct tt_event){ .type = type, .button = button, .x = gui.mouse_x - r.x,
                                     .y = gui.mouse_y - r.y });
}

static struct window *window_at(int x, int y)
{
    for (int i = gui.order_count - 1; i >= 0; --i) {
        struct window *w = &gui.windows[gui.order[i]];
        if (!w->minimized && rect_contains(w->frame, x, y)) {
            return w;
        }
    }
    return NULL;
}

static void window_mouse_down(struct window *w, uint32_t button)
{
    int x = gui.mouse_x, y = gui.mouse_y;
    if (w != gui_top_window()) {
        gui_focus_window(w);
    }
    if (rect_contains(title_button(w, 0), x, y)) {
        gui_close_window(w);
    } else if (rect_contains(title_button(w, 1), x, y) && w->resizable) {
        toggle_maximize(w);
    } else if (rect_contains(title_button(w, 2), x, y)) {
        w->minimized = true;
        gui_invalidate_all();
    } else if (y < w->frame.y + TITLE_HEIGHT) {
        uint64_t now = time_ns();
        if (now - last_title_click < 400000000) {
            toggle_maximize(w);
            last_title_click = 0;
        } else if (!w->maximized) {
            grabbed = w;
            grab = GRAB_MOVE;
            grab_x = x - w->frame.x;
            grab_y = y - w->frame.y;
            last_title_click = now;
        } else {
            last_title_click = now;
        }
    } else if (w->resizable && !w->maximized && x >= w->frame.x + w->frame.w - RESIZE_GRIP
               && y >= w->frame.y + w->frame.h - RESIZE_GRIP) {
        grabbed = w;
        grab = GRAB_RESIZE;
        resize_preview = w->frame;
    } else {
        grabbed = w;
        grab = GRAB_CONTENT;
        send_mouse(w, TT_EVENT_DOWN, button);
    }
}

static void mouse_moved(void)
{
    if (grab == GRAB_MOVE) {
        gui_invalidate(window_area(grabbed));
        grabbed->frame.x = gui.mouse_x - grab_x;
        grabbed->frame.y = gui.mouse_y - grab_y < 0 ? 0 : gui.mouse_y - grab_y;
        if (grabbed->frame.y > gui.height - WORK_BOTTOM - 20) {
            grabbed->frame.y = gui.height - WORK_BOTTOM - 20;
        }
        gui_invalidate(window_area(grabbed));
    } else if (grab == GRAB_RESIZE) {
        gui_invalidate(resize_preview);
        int width = gui.mouse_x - grabbed->frame.x + 4, height = gui.mouse_y - grabbed->frame.y + 4;
        int most = gui.height - WORK_BOTTOM - grabbed->frame.y;
        height = height > most ? most : height;
        resize_preview.w = width < grabbed->min_width + 2 ? grabbed->min_width + 2 : width;
        resize_preview.h = height < grabbed->min_height + TITLE_HEIGHT + 1
                         ? grabbed->min_height + TITLE_HEIGHT + 1 : height;
        gui_invalidate(resize_preview);
    } else if (grab == GRAB_CONTENT) {
        send_mouse(grabbed, TT_EVENT_MOVE, gui.buttons);
    } else {
        shell_mouse_move(gui.mouse_x, gui.mouse_y);
        struct window *w = window_at(gui.mouse_x, gui.mouse_y);
        if (w != NULL && !gui.menu_open) {
            send_mouse(w, TT_EVENT_MOVE, 0);
            gui_invalidate((struct rect){ w->frame.x + w->frame.w - 100, w->frame.y, 100, TITLE_HEIGHT });
        }
    }
}

static void lock_session(void)
{
    if (gui.session && gui.mode == MODE_DESKTOP) {
        gui.menu_open = false;
        grab = GRAB_NONE;
        grabbed = NULL;
        login_enter(MODE_WELCOME);
    }
}

static void handle_key(uint32_t key)
{
    if (key == (KEY_SUPER | 0x10000)) {
        lock_session();
        return;
    }
    if (gui.mode != MODE_DESKTOP) {
        login_key(key);
        return;
    }
    if (key == KEY_SUPER) {
        shell_toggle_menu(!gui.menu_open);
        return;
    }
    if (shell_key(key)) {
        return;
    }
    struct window *top = gui_top_window();
    if (key == KEY_ALT_TAB) {
        if (gui.order_count != 0) {
            gui_focus_window(&gui.windows[gui.order[0]]);
        }
    } else if (key == KEY_ALT_F4) {
        if (top != NULL) {
            gui_close_window(top);
        }
    } else if (top != NULL && !top->raw_keys) {
        send_event(top, (struct tt_event){ .type = TT_EVENT_KEY, .key = key });
    }
}

static void handle_scancode(uint32_t code, bool pressed)
{
    const struct window *top = gui_top_window();
    for (int i = 0; i < gui.order_count; ++i) {
        struct window *w = &gui.windows[gui.order[i]];
        bool focused = w == top && gui.mode == MODE_DESKTOP && !gui.menu_open;
        if (w->raw_keys && (focused || !pressed)) {
            send_event(w, (struct tt_event){ .type = TT_EVENT_SCANCODE, .key = code, .button = pressed });
        }
    }
}

static struct rect cursor_rect(void)
{
    return (struct rect){ gui.mouse_x, gui.mouse_y, CURSOR_W, CURSOR_H };
}

static void handle_mouse(const struct input *input)
{
    int old_x = gui.mouse_x, old_y = gui.mouse_y;
    uint32_t pressed = input->buttons & ~gui.buttons, released = gui.buttons & ~input->buttons;
    gui_invalidate(cursor_rect());
    gui.mouse_x += input->dx;
    gui.mouse_y += input->dy;
    gui.mouse_x = gui.mouse_x < 0 ? 0 : gui.mouse_x >= gui.width ? gui.width - 1 : gui.mouse_x;
    gui.mouse_y = gui.mouse_y < 0 ? 0 : gui.mouse_y >= gui.height ? gui.height - 1 : gui.mouse_y;
    gui.buttons = input->buttons;
    gui_invalidate(cursor_rect());
    bool moved = old_x != gui.mouse_x || old_y != gui.mouse_y;
    if (gui.mode != MODE_DESKTOP) {
        if (moved) {
            gui_invalidate((struct rect){ 0, gui.height - 100, gui.width, 100 });
        }
        if ((pressed & 1) != 0) {
            login_mouse_down(gui.mouse_x, gui.mouse_y);
        }
        return;
    }
    if (moved) {
        mouse_moved();
    }
    if (pressed != 0 && grab == GRAB_NONE && !shell_mouse_down(gui.mouse_x, gui.mouse_y)) {
        struct window *w = window_at(gui.mouse_x, gui.mouse_y);
        if (w != NULL) {
            window_mouse_down(w, pressed);
        }
    }
    if (released != 0 && grab != GRAB_NONE && input->buttons == 0) {
        struct window *w = grabbed;
        bool resized = grab == GRAB_RESIZE, content = grab == GRAB_CONTENT;
        grab = GRAB_NONE;
        grabbed = NULL;
        if (resized) {
            request_size(w, resize_preview);
        } else if (content) {
            send_mouse(w, TT_EVENT_UP, released);
        }
    }
    if (input->wheel != 0) {
        struct window *w = window_at(gui.mouse_x, gui.mouse_y);
        if (w != NULL) {
            struct rect r = content_rect(w);
            send_event(w, (struct tt_event){ .type = TT_EVENT_WHEEL, .key = (uint32_t)input->wheel,
                                             .x = gui.mouse_x - r.x, .y = gui.mouse_y - r.y });
        }
    }
}

static bool animating(void)
{
    return gui_animation(260) < 256;
}

static void update_toast(void)
{
    uint64_t flags = spin_lock_irqsave(&input_lock);
    bool changed = pending_toast[0] != '\0';
    if (changed) {
        strlcpy(gui.toast, pending_toast, sizeof(gui.toast));
        pending_toast[0] = '\0';
        gui.toast_until = time_ns() + 4000000000UL;
    }
    spin_unlock_irqrestore(&input_lock, flags);
    if (!changed && gui.toast[0] != '\0' && time_ns() > gui.toast_until) {
        gui.toast[0] = '\0';
        changed = true;
    }
    if (changed) {
        gui_invalidate((struct rect){ 0, 0, gui.width, 90 });
    }
}

static void gui_thread(void *argument)
{
    (void)argument;
    uint64_t clock = 0;
    bool was_animating = false;
    thread_set_priority();
    for (;;) {
        uint64_t flags = spin_lock_irqsave(&input_lock);
        if (input_head == input_tail && (dirty.w == 0 || !shown) && !was_animating
            && pending_toast[0] == '\0') {
            sched_block_timeout(&inputs, &input_lock, 1000);
        }
        spin_unlock_irqrestore(&input_lock, flags);

        mutex_lock(&gui_mutex);
        for (;;) {
            flags = spin_lock_irqsave(&input_lock);
            bool available = input_head != input_tail;
            struct input input = available ? inputs[input_tail++ % INPUT_QUEUE] : (struct input){ 0 };
            spin_unlock_irqrestore(&input_lock, flags);
            if (!available) {
                break;
            }
            if (input.scancode) {
                handle_scancode(input.code, input.pressed);
            } else if (input.key) {
                handle_key(input.code);
            } else {
                handle_mouse(&input);
            }
        }
        update_toast();
        if (time_ns() / 1000000000 != clock) {
            clock = time_ns() / 1000000000;
            if (gui.mode == MODE_DESKTOP) {
                gui_invalidate((struct rect){ gui.width - 260, gui.height - WORK_BOTTOM, 260, WORK_BOTTOM });
            } else if (gui.mode == MODE_WELCOME) {
                gui_invalidate((struct rect){ 0, gui.height / 4, gui.width, gui.height / 2 });
            }
        }
        bool animation = animating();
        if (animation || was_animating) {
            gui_invalidate_all();
        }
        was_animating = animation;
        flags = spin_lock_irqsave(&input_lock);
        struct rect area = dirty;
        dirty = (struct rect){ 0 };
        spin_unlock_irqrestore(&input_lock, flags);
        if (area.w > 0 && area.h > 0 && shown) {
            draw(area);
            display_blit(gui.back, (unsigned int)gui.width, (unsigned int)area.x, (unsigned int)area.y,
                         (unsigned int)area.w, (unsigned int)area.h, (unsigned int)gui.factor);
        }
        mutex_unlock(&gui_mutex);
        if (animation) {
            thread_sleep_ms(10);
        }
    }
}

/* ---- Yavaş işler ---- */

static void start_session(const struct tt_user *user)
{
    bool resume = gui.session && gui.user.uid == user->uid;
    gui.user = *user;
    gui.session = true;
    gui.busy = false;
    gui.menu_open = false;
    if (!resume) {
        load_user_theme();
    }
    gui.mode = MODE_DESKTOP;
    gui.transition = time_ns() - 1000000000;
    kprintf("MiyabiDM: %s %s\n", user->name, resume ? "unlocked the session" : "signed in");
}

static void run_sign_in(const struct request *r)
{
    struct tt_user user;
    bool valid = users_authenticate(r->text, r->secret, &user);
    mutex_lock(&gui_mutex);
    if (valid && (!gui.session || gui.user.uid == user.uid)) {
        start_session(&user);
    } else {
        login_failed(valid ? "Önce açık oturum kapatılmalı" : "Parola yanlış");
    }
    mutex_unlock(&gui_mutex);
}

static void run_setup(const struct request *r)
{
    struct tt_user user;
    int result = users_list(&user, 1) != 0 ? TT_EPERM : 0;
    if (result == 0 && r->flag && !storage_format_blank()) {
        result = TT_EIO;
    }
    if (result == 0) {
        result = users_add(r->text, r->extra, r->secret, true);
    }
    mutex_lock(&gui_mutex);
    if (result == 0 && users_authenticate(r->text, r->secret, &user)) {
        start_session(&user);
        gui_notify(TTOS_SHORT_NAME "'a hoş geldin!");
    } else {
        if (result == TT_EPERM) {
            login_enter(MODE_WELCOME);
        }
        login_failed(result == TT_EIO ? "Disk hazırlanamadı"
                     : result == TT_EINVAL ? "Kullanıcı adı ya da parola geçersiz" : "Hesap oluşturulamadı");
    }
    mutex_unlock(&gui_mutex);
}

static void run_logout(void)
{
    process_kill_session(gui.user.uid);
    for (int i = 0; i < 200 && gui.order_count != 0; ++i) {
        thread_sleep_ms(10);
    }
    storage_sync();
    mutex_lock(&gui_mutex);
    kprintf("MiyabiDM: %s signed out\n", gui.user.name);
    gui.session = false;
    gui.busy = false;
    login_enter(MODE_WELCOME);
    mutex_unlock(&gui_mutex);
}

static void run_launch(const struct request *r)
{
    char home[TT_PATH_MAX];
    snprintf(home, sizeof(home), "/home/%s", gui.user.name);
    const char *argv[] = { r->text, r->extra[0] != '\0' ? r->extra : NULL, NULL };
    struct process_options options = { .path = r->text, .argv = argv, .cwd = home, .uid = gui.user.uid,
                                       .login_uid = gui.user.uid, .detached = true };
    int result = process_spawn(&options);
    if (result < 0) {
        kprintf("Launching %s failed: %d\n", r->text, result);
        gui_notify("Program açılamadı");
    }
}

static void worker_thread(void *argument)
{
    (void)argument;
    for (;;) {
        uint64_t flags = spin_lock_irqsave(&request_lock);
        while (pending.action == ACTION_NONE) {
            sched_block(&pending, &request_lock);
        }
        struct request request = pending;
        memset(&pending, 0, sizeof(pending));
        spin_unlock_irqrestore(&request_lock, flags);
        switch (request.action) {
        case ACTION_LAUNCH: run_launch(&request); break;
        case ACTION_SIGN_IN: run_sign_in(&request); break;
        case ACTION_SETUP: run_setup(&request); break;
        case ACTION_LOGOUT: run_logout(); break;
        case ACTION_RESTART: storage_sync(); power_reboot();
        case ACTION_POWER_OFF: storage_sync(); power_off();
        case ACTION_NONE: break;
        }
        memset(&request, 0, sizeof(request));
        gui_invalidate_all();
    }
}

bool gui_start(void)
{
    unsigned int width, height;
    if (!display_pixels(&width, &height) || !gfx_set_font(ui_font_start)) {
        return false;
    }
    gui.factor = width >= 2560 ? 2 : 1;
    gui.width = (int)width / gui.factor;
    gui.height = (int)height / gui.factor;
    size_t pages = ALIGN_UP((uint64_t)gui.width * (uint64_t)gui.height * 4, PAGE_SIZE) / PAGE_SIZE;
    gui.back = pmm_alloc(pages);
    gui.wallpaper = pmm_alloc(pages);
    gui.blurred = pmm_alloc(pages);
    if (gui.width < 640 || gui.height < 480 || gui.back == NULL || gui.wallpaper == NULL
        || gui.blurred == NULL) {
        return false;
    }
    gui.mouse_x = gui.width / 2;
    gui.mouse_y = gui.height / 2;
    refresh_theme(true, 0x5ab4f0);
    struct tt_user user;
    login_enter(users_list(&user, 1) == 0 ? MODE_SETUP : MODE_WELCOME);
    enabled = true;
    gui_reload_apps();
    if (thread_create("gui", gui_thread, NULL) == NULL
        || thread_create("gui-worker", worker_thread, NULL) == NULL) {
        enabled = false;
        return false;
    }
    gui_show(true);
    kprintf("MiyabiLand: %dx%d, scale %d\n", gui.width, gui.height, gui.factor);
    return true;
}
