#include <ttos/lib.h>
#include <ttos/platform.h>
#include <ttos/storage.h>
#include <ttos/version.h>

#include "gui_internal.h"

/*
 * MiyabiDM: açılışta giriş, oturum açıkken kilit ekranı. Önce saat görünür;
 * tuş ya da tıklama ile parola aşamasına geçilir. İlk açılışta hesap kurar.
 */

enum { FIELD_FULL_NAME, FIELD_NAME, FIELD_PASSWORD, FIELD_REPEAT, FIELD_COUNT, MAX_LOGIN_USERS = 16 };

static struct text_field fields[FIELD_COUNT];
static struct text_field password;
static int focus;     /* FIELD_COUNT, disk anahtarıdır. */
static bool use_disk;
static struct tt_user users[MAX_LOGIN_USERS];
static int user_count, user_index;
static uint64_t shake_start;

void login_enter(enum gui_mode mode)
{
    if (mode != MODE_SETUP && mode != MODE_SIGN_IN) {
        size_t count = users_list(users, MAX_LOGIN_USERS);
        user_count = (int)(count < MAX_LOGIN_USERS ? count : MAX_LOGIN_USERS);
        user_index = 0;
        for (int i = 0; i < user_count; ++i) {
            if (gui.session && users[i].uid == gui.user.uid) {
                user_index = i;
            }
        }
    }
    password.secret = true;
    fields[FIELD_PASSWORD].secret = fields[FIELD_REPEAT].secret = true;
    memset(password.text, 0, sizeof(password.text));
    gui.error[0] = '\0';
    gui.mode = mode;
    gui.transition = time_ns();
    gui_invalidate_all();
}

void login_failed(const char *message)
{
    strlcpy(gui.error, message, sizeof(gui.error));
    memset(password.text, 0, sizeof(password.text));
    gui.busy = false;
    shake_start = time_ns();
    gui.transition = shake_start - 230000000;
    gui_invalidate_all();
}

static int shake_offset(void)
{
    static const int offsets[] = { 8, -8, 6, -6, 3, -3 };
    uint64_t elapsed = (time_ns() - shake_start) / 1000000;
    return shake_start != 0 && elapsed < 240 ? offsets[elapsed / 40] : 0;
}

static struct rect power_button(int index)
{
    return (struct rect){ gui.width - 24 - (index + 1) * 52, gui.height - 24 - 44, 44, 44 };
}

static struct rect back_button(void)
{
    return (struct rect){ 24, gui.height - 24 - 44, 44, 44 };
}

static struct rect layout_button(void)
{
    return (struct rect){ 76, gui.height - 24 - 44, 84, 44 };
}

static struct rect password_rect(void)
{
    int slide = (256 - gui_animation(230)) * 26 / 256;
    return (struct rect){ gui.width / 2 - 160 + shake_offset(), gui.height / 2 + 64 + slide, 320, 48 };
}

static struct rect submit_rect(void)
{
    struct rect r = password_rect();
    return (struct rect){ r.x + r.w - 42, r.y + 6, 36, 36 };
}

static struct rect arrow_rect(int direction)
{
    return (struct rect){ gui.width / 2 + (direction < 0 ? -140 : 100), gui.height / 2 - 100, 40, 40 };
}

static struct rect card_rect(void)
{
    int height = storage_blank_disk() != NULL ? 560 : 500;
    height = height > gui.height - 16 ? gui.height - 16 : height;
    return (struct rect){ (gui.width - 460) / 2 + shake_offset(), (gui.height - height) / 2, 460, height };
}

static struct rect field_rect(int index)
{
    struct rect card = card_rect();
    int step = card.h >= 500 ? 72 : 62;
    return (struct rect){ card.x + 32, card.y + 116 + index * step, card.w - 64, 40 };
}

static struct rect disk_rect(void)
{
    struct rect last = field_rect(FIELD_COUNT - 1);
    return (struct rect){ last.x, last.y + 50, last.w, 44 };
}

static struct rect create_rect(void)
{
    struct rect card = card_rect();
    return (struct rect){ card.x + 32, card.y + card.h - 62, card.w - 64, 42 };
}

static void draw_field(struct surface *s, struct rect r, const struct text_field *field, const char *hint,
                       bool focused, int radius)
{
    const struct tt_theme *t = &gui.theme;
    int y = r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, x = r.x + 18;
    gfx_round(s, r, radius, ALPHA(t->raised, 225));
    gfx_border(s, r, radius, 1, focused ? OPAQUE(t->accent) : ALPHA(0xffffff, 40));
    if (field->text[0] == '\0') {
        gfx_text(s, FONT_BODY, x + 4, y, OPAQUE(t->muted), hint);
    } else if (field->secret) {
        for (const char *p = field->text; *p != '\0' && x < r.x + r.w - 64; ++p) {
            if (((uint8_t)*p & 0xc0) != 0x80) {
                gfx_round(s, (struct rect){ x, r.y + r.h / 2 - 4, 8, 8 }, 4, OPAQUE(t->text));
                x += 13;
            }
        }
    } else {
        x = gfx_text(s, FONT_BODY, x, y, OPAQUE(t->text), field->text);
    }
    if (focused) {
        gfx_fill(s, (struct rect){ x, y, 2, gfx_font_height(FONT_BODY) }, OPAQUE(t->accent));
    }
}

static void draw_backdrop(struct surface *s, bool blurred, unsigned int dim)
{
    gfx_blit(s, (struct rect){ 0, 0, gui.width, gui.height }, blurred ? gui.blurred : gui.wallpaper,
             gui.width, 0, CORNER_ALL);
    gfx_fill(s, (struct rect){ 0, 0, gui.width, gui.height }, ALPHA(0x000000, dim));
}

static void draw_power(struct surface *s)
{
    gui_draw_button(s, power_button(0), "power", NULL, false);
    gui_draw_button(s, power_button(1), "restart", NULL, false);
}

static void draw_welcome(struct surface *s)
{
    char time[16], date[48];
    draw_backdrop(s, false, gui.theme.dark ? 70 : 50);
    gui_draw_logo(s, 24, 24, 32, 0xffffff);
    gfx_text(s, FONT_TITLE, 66, 28, OPAQUE(0xffffff), TTOS_SHORT_NAME);
    gui_clock_text(time, sizeof(time), date, sizeof(date));
    int slide = (256 - gui_animation(230)) * 27 / 256, y = gui.height / 2 - 110 - slide;
    gfx_text_center(s, FONT_CLOCK, (struct rect){ 0, y + 3, gui.width, 120 }, ALPHA(0, 90), time);
    gfx_text_center(s, FONT_CLOCK, (struct rect){ 0, y, gui.width, 120 }, OPAQUE(0xffffff), time);
    gfx_text_center(s, FONT_TITLE, (struct rect){ 0, y + 122, gui.width, 30 }, OPAQUE(0xffffff), date);
    const char *hint = gui.session ? "Kilidi açmak için herhangi bir tuşa basın"
                                   : "Oturum açmak için herhangi bir tuşa basın";
    int width = gfx_text_width(FONT_BODY, hint) + 44;
    gui_draw_button(s, (struct rect){ (gui.width - width) / 2, gui.height - 98, width, 40 }, NULL, hint, false);
    gfx_round(s, (struct rect){ gui.width / 2 - 43, gui.height - 44, 86, 4 }, 2, ALPHA(0xffffff, 204));
    draw_power(s);
}

static void draw_sign_in(struct surface *s)
{
    const struct tt_theme *t = &gui.theme;
    const struct tt_user *user = &users[user_index];
    int slide = (256 - gui_animation(230)) * 26 / 256, center = gui.width / 2, y = gui.height / 2 - 132 + slide;
    draw_backdrop(s, true, 120);
    gfx_round(s, (struct rect){ center - 52, y, 104, 104 }, 52, OPAQUE(t->accent));
    gfx_glyph16(s, center - 28, y + 24, 350, OPAQUE(t->accent_text), glyph_find("user"));
    if (user_count > 1 && !gui.session) {
        gui_draw_button(s, arrow_rect(-1), "back", NULL, false);
        gui_draw_button(s, arrow_rect(1), "arrow", NULL, false);
    }
    gfx_text_center(s, FONT_HEADING, (struct rect){ 0, y + 116, gui.width, 38 }, OPAQUE(0xffffff),
                    user->full_name);
    gfx_text_center(s, FONT_CAPTION, (struct rect){ 0, y + 154, gui.width, 18 }, OPAQUE(0xc8ced6), user->name);
    draw_field(s, password_rect(), &password, "Parola", true, 24);
    gui_draw_button(s, submit_rect(), "arrow", NULL, true);
    const char *status = gui.busy ? "Denetleniyor…" : gui.error;
    gfx_text_center(s, FONT_BODY, (struct rect){ 0, password_rect().y + 60, gui.width, 24 },
                    OPAQUE(gui.busy ? 0xffffff : 0xff8a8a), status);
    gui_draw_button(s, back_button(), "back", NULL, false);
    gui_draw_button(s, layout_button(), NULL, strcmp(keyboard_layout(), "tr") == 0 ? "TR Q" : "EN Q", false);
    draw_power(s);
}

static void draw_setup(struct surface *s)
{
    static const char *const labels[] = { "Ad soyad", "Kullanıcı adı", "Parola", "Parola (tekrar)" };
    static const char *const hints[] = { "Örnek: Toprak Baykuş", TTOS_DEFAULT_USER " (küçük harf ve rakam)", "en az 4 karakter",
                                         "aynı parolayı yaz" };
    const struct tt_theme *t = &gui.theme;
    struct rect card = card_rect();
    draw_backdrop(s, true, 60);
    gfx_shadow(s, card, 18, SHADOW, 110);
    gfx_round(s, card, 18, ALPHA(t->surface, 240));
    gfx_border(s, card, 18, 1, ALPHA(0xffffff, 36));
    gui_draw_logo(s, card.x + 32, card.y + 24, 40, t->accent);
    gfx_text(s, FONT_HEADING, card.x + 86, card.y + 18, OPAQUE(t->text), TTOS_SHORT_NAME "'a hoş geldin");
    gfx_text(s, FONT_BODY, card.x + 88, card.y + 56, OPAQUE(t->muted), "İlk hesabını oluştur; yönetici olacak.");
    for (int i = 0; i < FIELD_COUNT; ++i) {
        struct rect r = field_rect(i);
        gfx_text(s, FONT_CAPTION, r.x + 6, r.y - 20, OPAQUE(t->muted), labels[i]);
        draw_field(s, r, &fields[i], hints[i], focus == i, 12);
    }
    const struct disk *disk = storage_blank_disk();
    if (disk != NULL) {
        struct rect r = disk_rect(), toggle = { r.x + r.w - 44, r.y + 10, 44, 24 };
        char text[96];
        snprintf(text, sizeof(text), "%s, %lu MB (boş disk)", disk->model, disk->sectors / 2048);
        gfx_text(s, FONT_BODY, r.x + 6, r.y + 2, OPAQUE(t->text), "Dosyalarımı bu diske kaydet");
        gfx_text_fit(s, FONT_CAPTION, r.x + 6, r.y + 24, r.w - 64, OPAQUE(t->muted), text);
        gfx_round(s, toggle, 12, OPAQUE(use_disk ? t->accent : t->hover));
        if (focus == FIELD_COUNT) {
            gfx_border(s, toggle, 12, 2, OPAQUE(t->text));
        }
        gfx_round(s, (struct rect){ toggle.x + (use_disk ? 23 : 3), toggle.y + 3, 18, 18 }, 9, OPAQUE(0xffffff));
    }
    gui_draw_button(s, create_rect(), NULL, gui.busy ? "Hazırlanıyor…" : "Hesabı oluştur ve başla", true);
    if (gui.error[0] != '\0') {
        struct rect r = create_rect();
        gfx_text_center(s, FONT_CAPTION, (struct rect){ r.x, r.y - 22, r.w, 18 }, OPAQUE(t->danger), gui.error);
    }
}

void login_draw(struct surface *s)
{
    if (gui.mode == MODE_SETUP) {
        draw_setup(s);
    } else if (gui.mode == MODE_WELCOME) {
        draw_welcome(s);
    } else {
        draw_sign_in(s);
    }
}

static void submit_sign_in(void)
{
    if (!gui.busy && password.text[0] != '\0') {
        gui.error[0] = '\0';
        gui_request(ACTION_SIGN_IN, users[user_index].name, password.text, NULL, false);
        memset(password.text, 0, sizeof(password.text));
    }
}

static void submit_setup(void)
{
    const char *name = fields[FIELD_NAME].text, *secret = fields[FIELD_PASSWORD].text;
    if (gui.busy) {
        return;
    }
    gui.error[0] = '\0';
    if (name[0] == '\0') {
        name = TTOS_DEFAULT_USER;
    }
    if (strlen(secret) < 4) {
        login_failed("Parola en az 4 karakter olmalı");
    } else if (strcmp(secret, fields[FIELD_REPEAT].text) != 0) {
        login_failed("Parolalar aynı değil");
    } else {
        gui_request(ACTION_SETUP, name, secret, fields[FIELD_FULL_NAME].text,
                    use_disk && storage_blank_disk() != NULL);
    }
}

static void select_user(int direction)
{
    if (user_count > 1 && !gui.session && !gui.busy) {
        user_index = (user_index + direction + user_count) % user_count;
        memset(password.text, 0, sizeof(password.text));
        gui.error[0] = '\0';
    }
}

void login_mouse_down(int x, int y)
{
    if (gui.mode != MODE_SETUP) {
        if (rect_contains(power_button(0), x, y)) {
            gui_request(ACTION_POWER_OFF, NULL, NULL, NULL, false);
            return;
        }
        if (rect_contains(power_button(1), x, y)) {
            gui_request(ACTION_RESTART, NULL, NULL, NULL, false);
            return;
        }
    }
    if (gui.mode == MODE_WELCOME) {
        login_enter(MODE_SIGN_IN);
    } else if (gui.mode == MODE_SIGN_IN) {
        if (rect_contains(back_button(), x, y) && !gui.busy) {
            login_enter(MODE_WELCOME);
        } else if (rect_contains(layout_button(), x, y)) {
            keyboard_set_layout(strcmp(keyboard_layout(), "tr") == 0 ? "us" : "tr");
        } else if (rect_contains(submit_rect(), x, y)) {
            submit_sign_in();
        } else if (rect_contains(arrow_rect(-1), x, y) || rect_contains(arrow_rect(1), x, y)) {
            select_user(x < gui.width / 2 ? -1 : 1);
        }
    } else {
        for (int i = 0; i < FIELD_COUNT; ++i) {
            focus = rect_contains(field_rect(i), x, y) ? i : focus;
        }
        if (storage_blank_disk() != NULL && rect_contains(disk_rect(), x, y)) {
            use_disk = !use_disk;
        }
        if (rect_contains(create_rect(), x, y)) {
            submit_setup();
        }
    }
    gui_invalidate_all();
}

void login_key(uint32_t key)
{
    if (gui.mode == MODE_WELCOME) {
        login_enter(user_count == 0 ? MODE_WELCOME : MODE_SIGN_IN);
        return;
    }
    if (gui.busy) {
        return;
    }
    int count = FIELD_COUNT + (storage_blank_disk() != NULL ? 1 : 0);
    if (gui.mode == MODE_SIGN_IN) {
        if (key == KEY_ESCAPE) {
            login_enter(MODE_WELCOME);
        } else if (key == '\n') {
            submit_sign_in();
        } else if (key == KEY_LEFT || key == KEY_RIGHT) {
            select_user(key == KEY_LEFT ? -1 : 1);
        } else {
            gui.error[0] = '\0';
            gui_field_key(&password, key);
        }
    } else if (key == '\t' || key == KEY_DOWN) {
        focus = (focus + 1) % count;
    } else if (key == KEY_UP) {
        focus = (focus + count - 1) % count;
    } else if (key == '\n') {
        if (focus >= FIELD_COUNT - 1) {
            submit_setup();
        } else {
            ++focus;
        }
    } else if (focus == FIELD_COUNT) {
        use_disk = key == ' ' ? !use_disk : use_disk;
    } else {
        gui.error[0] = '\0';
        gui_field_key(&fields[focus], key);
    }
    gui_invalidate_all();
}
