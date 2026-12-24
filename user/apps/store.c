#include "../lib/pkg.h"
#include "../lib/ui.h"

enum { ROW = 72, TOP = 60 };

static struct ui ui;
static struct package packages[64];
static size_t count;
static int scroll, waiting = -1;
static struct ui_text search, password = { "", true };
static char message[192];
static bool failed;
static struct tt_identity me;

static size_t fold(const char *text, char *output, size_t size)
{
    size_t length = 0;
    for (; *text != '\0' && length + 1 < size; ++text) {
        output[length++] = *text >= 'A' && *text <= 'Z' ? (char)(*text + 32) : *text;
    }
    output[length] = '\0';
    return length;
}

static bool matches(const struct package *p)
{
    char all[256], text[192], query[128];
    snprintf(all, sizeof(all), "%s %s %s", p->name, p->title, p->description);
    fold(all, text, sizeof(text));
    size_t length = fold(search.text, query, sizeof(query));
    for (const char *c = text; *c != '\0'; ++c) {
        if (strncmp(c, query, length) == 0) {
            return true;
        }
    }
    return length == 0;
}

/* Root izni yalnız kurma ya da kaldırma sürerken açıktır. */
static void change(int index, const char *secret)
{
    struct package *p = &packages[index];
    if (SYS1(SYS_ELEVATE, secret) < 0) {
        failed = true;
        strlcpy(message, me.admin != 0 ? "Parola yanlış" : "Uygulama kurmak için yönetici hesabı gerekir", sizeof(message));
        return;
    }
    failed = p->installed[0] != '\0' ? !pkg_remove(p->name, message, sizeof(message))
                                     : !pkg_install(p->name, message, sizeof(message));
    SYS1(SYS_SETUID, me.session);
    count = pkg_list(packages, ARRAY_SIZE(packages));
}

static void draw_list(void)
{
    int shown = 0, y = TOP;
    struct rect view = { 0, TOP, ui.s.width, ui.s.height - TOP - 48 };
    for (size_t i = 0; i < count; ++i) {
        shown += matches(&packages[i]) ? 1 : 0;
    }
    scroll = ui_scroll(&ui, scroll, shown * ROW, view.h);
    ui.s.clip = view;
    y -= scroll;
    for (size_t i = 0; i < count; ++i) {
        struct package *p = &packages[i];
        if (!matches(p)) {
            continue;
        }
        struct rect r = { 16, y, ui.s.width - 32, ROW - 8 };
        y += ROW;
        ui_card(&ui, r);
        gfx_icon(&ui.s, (struct rect){ r.x + 12, r.y + 12, 40, 40 }, ui.t.dark != 0 ? 0x3d6e94 : 0x5ab4f0,
                 glyph_find("bag"));
        char title[80];
        snprintf(title, sizeof(title), "%s  %s", p->title, p->version);
        ui_label(&ui, FONT_BOLD, r.x + 66, r.y + 12, ui.t.text, title);
        gfx_text_fit(&ui.s, FONT_CAPTION, r.x + 66, r.y + 35, r.w - 190, OPAQUE(ui.t.muted), p->description);
        bool installed = p->installed[0] != '\0';
        if (ui_button(&ui, (struct rect){ r.x + r.w - 104, r.y + 15, 90, 34 }, NULL, installed ? "Kaldır" : "Kur",
                      !installed) && waiting < 0) {
            waiting = (int)i;
            message[0] = '\0';
        }
    }
    ui.s.clip = (struct rect){ 0, 0, ui.s.width, ui.s.height };
}

static void draw_bottom(void)
{
    int y = ui.s.height - 42;
    if (waiting < 0) {
        ui_label(&ui, FONT_BODY, 20, y + 8, failed ? ui.t.danger : ui.t.success, message);
        return;
    }
    bool enter = ui.key == '\n', cancel = ui.key == KEY_ESCAPE;
    char hint[96];
    snprintf(hint, sizeof(hint), "%s için parolan", packages[waiting].title);
    ui_field(&ui, (struct rect){ 16, y, ui.s.width - 224, 34 }, &password, hint, true);
    bool accept = ui_button(&ui, (struct rect){ ui.s.width - 200, y, 88, 34 }, NULL, "Onayla", true);
    cancel = ui_button(&ui, (struct rect){ ui.s.width - 104, y, 88, 34 }, NULL, "Vazgeç", false) || cancel;
    if (accept || enter) {
        change(waiting, password.text);
    }
    if (accept || enter || cancel) {
        memset(password.text, 0, sizeof(password.text));
        waiting = -1;
        ui.again = true;
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    SYS1(SYS_IDENTITY, &me);
    if (!ui_open(&ui, "Paketler", 680, 500, true)) {
        return 1;
    }
    count = pkg_list(packages, ARRAY_SIZE(packages));
    while (ui_wait(&ui, 0)) {
        do {
            ui_repaint(&ui);
            draw_list();
            gfx_fill(&ui.s, (struct rect){ 0, 0, ui.s.width, TOP - 4 }, OPAQUE(ui.t.surface));
            ui_field(&ui, (struct rect){ 16, 12, ui.s.width - 32, 36 }, &search, "Uygulama ara", waiting < 0);
            draw_bottom();
        } while (ui_end(&ui));
    }
    return 0;
}
