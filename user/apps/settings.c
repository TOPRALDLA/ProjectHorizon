#include "../lib/ui.h"
#include <ttos/version.h>

enum { SIDE = 180, FIELD_OLD = 0, FIELD_NEW, FIELD_AGAIN, NEW_FULL = 0, NEW_NAME, NEW_PASSWORD, NEW_ADMIN };

static const uint32_t accents[] = { 0x5ab4f0, 0x6ed3a3, 0xf0a35a, 0xf07a8c, 0xb08cf0, 0xe6c84a, 0x58c8c8, 0x9aa7b8 };

static struct ui ui;
static struct tt_identity me;
static struct ui_text secret[3], account[4];
static int page, focus;
static bool new_admin;
static char message[160];
static bool failed;

static void report(int64_t result, const char *success)
{
    failed = result < 0;
    if (failed) {
        snprintf(message, sizeof(message), "Olmadı: %s", error_text(result));
    } else {
        strlcpy(message, success, sizeof(message));
    }
    ui.again = true;
}

static void appearance(int x, int width)
{
    static uint32_t accent = 0;
    bool dark = ui.t.dark != 0;
    ui_label(&ui, FONT_TITLE, x, 20, ui.t.text, "Görünüm");
    ui_card(&ui, (struct rect){ x, 60, width, 56 });
    if (ui_toggle(&ui, (struct rect){ x + 16, 66, width - 32, 44 }, "Koyu tema", dark)) {
        report(SYS2(SYS_THEME_SET, !dark, accent != 0 ? accent : accents[0]), "");
        SYS1(SYS_THEME_GET, &ui.t);
    }
    ui_card(&ui, (struct rect){ x, 130, width, 100 });
    ui_label(&ui, FONT_BODY, x + 16, 142, ui.t.text, "Vurgu rengi");
    for (int i = 0; i < (int)ARRAY_SIZE(accents); ++i) {
        struct rect r = { x + 16 + i * 46, 176, 36, 36 };
        gfx_round(&ui.s, r, 18, OPAQUE(accents[i]));
        if (accents[i] == accent || ui_hover(&ui, r)) {
            gfx_border(&ui.s, r, 18, 2, OPAQUE(ui.t.text));
        }
        if (ui_clicked(&ui, r)) {
            accent = accents[i];
            report(SYS2(SYS_THEME_SET, dark, accent), "");
            SYS1(SYS_THEME_GET, &ui.t);
        }
    }
}

static void account_page(int x, int width)
{
    static const char *const hints[] = { "Şimdiki parola", "Yeni parola", "Yeni parola (tekrar)" };
    char text[96];
    ui_label(&ui, FONT_TITLE, x, 20, ui.t.text, "Hesabım");
    ui_card(&ui, (struct rect){ x, 60, width, 64 });
    gfx_round(&ui.s, (struct rect){ x + 14, 72, 40, 40 }, 20, OPAQUE(ui.t.accent));
    gfx_glyph16(&ui.s, x + 26, 84, 100, OPAQUE(ui.t.accent_text), glyph_find("user"));
    ui_label(&ui, FONT_BOLD, x + 68, 72, ui.t.text, me.full_name);
    snprintf(text, sizeof(text), "%s, %s hesap", me.name, me.admin != 0 ? "yönetici" : "standart");
    ui_label(&ui, FONT_CAPTION, x + 68, 94, ui.t.muted, text);
    ui_label(&ui, FONT_BOLD, x, 144, ui.t.text, "Parolayı değiştir");
    for (int i = 0; i < 3; ++i) {
        secret[i].secret = true;
        if (ui_field(&ui, (struct rect){ x, 172 + i * 44, width, 36 }, &secret[i], hints[i], focus == i)) {
            focus = i;
        }
    }
    if (ui_button(&ui, (struct rect){ x, 308, 150, 36 }, NULL, "Parolayı değiştir", true)) {
        if (strcmp(secret[FIELD_NEW].text, secret[FIELD_AGAIN].text) != 0) {
            failed = true;
            strlcpy(message, "Yeni parolalar aynı değil", sizeof(message));
        } else {
            report(SYS3(SYS_USER_PASSWORD, me.name, secret[FIELD_OLD].text, secret[FIELD_NEW].text), "Parola değişti");
        }
        memset(secret, 0, sizeof(secret));
    }
}

/* Hesap değişikliği yönetici parolası ister; izin işlem biter bitmez bırakılır. */
static bool as_root(void)
{
    int64_t result = SYS1(SYS_ELEVATE, account[NEW_ADMIN].text);
    memset(account[NEW_ADMIN].text, 0, sizeof(account[NEW_ADMIN].text));
    if (result < 0) {
        failed = true;
        strlcpy(message, "Yönetici parolası yanlış", sizeof(message));
    }
    return result == 0;
}

static void users_page(int x, int width)
{
    static const char *const hints[] = { "Ad soyad", "Kullanıcı adı", "Parola (en az 4 karakter)", "Senin yönetici parolan" };
    struct tt_user users[16];
    int64_t count = SYS2(SYS_USER_LIST, users, ARRAY_SIZE(users));
    ui_label(&ui, FONT_TITLE, x, 20, ui.t.text, "Kullanıcılar");
    int y = 58;
    for (int64_t i = 0; i < count && i < 5; ++i, y += 40) {
        ui_card(&ui, (struct rect){ x, y, width, 36 });
        ui_label(&ui, FONT_BODY, x + 14, y + 9, ui.t.text, users[i].full_name);
        ui_label(&ui, FONT_CAPTION, x + width / 2, y + 10, ui.t.muted, users[i].admin != 0 ? "yönetici" : "standart");
        if (me.admin != 0 && users[i].uid != me.session
            && ui_button(&ui, (struct rect){ x + width - 40, y + 4, 32, 28 }, "trash", NULL, false) && as_root()) {
            report(SYS1(SYS_USER_REMOVE, users[i].name), "Hesap silindi, dosyaları duruyor");
            SYS1(SYS_SETUID, me.session);
        }
    }
    if (me.admin == 0) {
        ui_label(&ui, FONT_BODY, x, y + 8, ui.t.muted, "Hesap eklemek için yönetici olmalısın.");
        return;
    }
    y += 6;
    for (int i = 0; i < 4; ++i) {
        struct rect r = { x + i % 2 * (width / 2 + 4), y + i / 2 * 42, width / 2 - 4, 36 };
        account[i].secret = i >= NEW_PASSWORD;
        if (ui_field(&ui, r, &account[i], hints[i], focus == i)) {
            focus = i;
        }
    }
    y += 88;
    if (ui_toggle(&ui, (struct rect){ x, y, 200, 36 }, "Yönetici olsun", new_admin)) {
        new_admin = !new_admin;
    }
    if (ui_button(&ui, (struct rect){ x + width - 130, y, 130, 36 }, "plus", "Hesap ekle", true) && as_root()) {
        report(SYS4(SYS_USER_ADD, account[NEW_NAME].text, account[NEW_FULL].text, account[NEW_PASSWORD].text, new_admin),
               "Hesap eklendi");
        SYS1(SYS_SETUID, me.session);
        if (!failed) {
            memset(account, 0, sizeof(account));
        }
    }
}

static void about(int x, int width)
{
    struct tt_sysinfo info;
    char rows[6][2][96];
    SYS1(SYS_SYSINFO, &info);
    gfx_glyph16(&ui.s, x, 20, 400, OPAQUE(ui.t.accent), glyph_find("horizon"));
    ui_label(&ui, FONT_HEADING, x + 82, 24, ui.t.text, TTOS_NAME);
    snprintf(rows[0][1], 96, "Sürüm %s", info.version);
    ui_label(&ui, FONT_BODY, x + 84, 62, ui.t.muted, rows[0][1]);
    strlcpy(rows[0][0], "İşlemci", 96);
    snprintf(rows[0][1], 96, "%s", info.cpu);
    strlcpy(rows[1][0], "Çekirdek sayısı", 96);
    snprintf(rows[1][1], 96, "%u", info.cpu_count);
    strlcpy(rows[2][0], "Bellek", 96);
    snprintf(rows[2][1], 96, "%lu MB (%lu MB kullanılıyor)", info.memory_total >> 20, info.memory_used >> 20);
    strlcpy(rows[3][0], "Disk", 96);
    snprintf(rows[3][1], 96, "%s", info.disk);
    strlcpy(rows[4][0], "Masaüstü", 96);
    strlcpy(rows[4][1], TTOS_GUI_NAME, 96);
    strlcpy(rows[5][0], "Emeği geçenler", 96);
    strlcpy(rows[5][1], "Toprak Baykuşlar, Hakkı Demir", 96);
    for (int i = 0; i < 6; ++i) {
        struct rect r = { x, 104 + i * 44, width, 40 };
        ui_card(&ui, r);
        ui_label(&ui, FONT_BODY, r.x + 14, r.y + 11, ui.t.muted, rows[i][0]);
        gfx_text_fit(&ui.s, FONT_BODY, r.x + 140, r.y + 11, r.w - 154, OPAQUE(ui.t.text), rows[i][1]);
    }
}

int main(int argc, char **argv)
{
    static const char *const names[] = { "Görünüm", "Hesabım", "Kullanıcılar", "Hakkında" };
    static const char *const icons[] = { "brush", "user", "face", "horizon" };
    (void)argc;
    (void)argv;
    SYS1(SYS_IDENTITY, &me);
    if (!ui_open(&ui, "Ayarlar", 720, 460, true)) {
        return 1;
    }
    while (ui_wait(&ui, 0)) {
        if (ui.key == '\t') {
            focus = (focus + 1) % (page == 1 ? 3 : 4);
        }
        do {
            ui_repaint(&ui);
            gfx_fill(&ui.s, (struct rect){ 0, 0, SIDE, ui.s.height }, OPAQUE(ui.t.base));
            for (int i = 0; i < 4; ++i) {
                struct rect r = { 8, 12 + i * 42, SIDE - 16, 38 };
                if (ui_row(&ui, r, page == i)) {
                    page = i;
                    focus = 0;
                    message[0] = '\0';
                }
                gfx_glyph16(&ui.s, r.x + 12, r.y + 11, 100, OPAQUE(ui.t.accent), glyph_find(icons[i]));
                ui_label(&ui, FONT_BODY, r.x + 38, r.y + 10, ui.t.text, names[i]);
            }
            int x = SIDE + 20, width = ui.s.width - SIDE - 40;
            width = width > 560 ? 560 : width;
            if (page == 0) {
                appearance(x, width);
            } else if (page == 1) {
                account_page(x, width);
            } else if (page == 2) {
                users_page(x, width);
            } else {
                about(x, width);
            }
            ui_label(&ui, FONT_BODY, x, ui.s.height - 32, failed ? ui.t.danger : ui.t.success, message);
        } while (ui_end(&ui));
    }
    return 0;
}
