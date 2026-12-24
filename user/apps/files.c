#include "../lib/ui.h"

enum { MAX_ENTRIES = 256, ROW = 34, SIDE = 170, TOP = 56 };

static struct ui ui;
static struct tt_stat entries[MAX_ENTRIES];
static int count, selected = -1, scroll;
static char folder[TT_PATH_MAX], home[TT_PATH_MAX], status[128];
static struct ui_text name;
static enum { ASK_NOTHING, ASK_FOLDER, ASK_RENAME, ASK_DELETE } ask;

static void load(void)
{
    int64_t result = 0;
    count = 0;
    for (int i = 0; count < MAX_ENTRIES && (result = SYS3(SYS_READDIR, folder, i, &entries[count])) == 1; ++i) {
        count += entries[count].name[0] != '.' ? 1 : 0;
    }
    /* Klasörler önce, sonra ada göre. */
    for (int i = 1; i < count; ++i) {
        struct tt_stat entry = entries[i];
        int j = i;
        while (j > 0 && (entries[j - 1].type < entry.type
                         || (entries[j - 1].type == entry.type && strcmp(entries[j - 1].name, entry.name) > 0))) {
            entries[j] = entries[j - 1];
            --j;
        }
        entries[j] = entry;
    }
    selected = -1;
    if (result < 0) {
        snprintf(status, sizeof(status), "Açılamadı: %s", error_text(result));
    }
}

static void open_folder(const char *path)
{
    strlcpy(folder, path, sizeof(folder));
    scroll = 0;
    status[0] = '\0';
    ask = ASK_NOTHING;
    load();
}

static void go_up(void)
{
    char parent[TT_PATH_MAX];
    strlcpy(parent, folder, sizeof(parent));
    size_t length = strlen(parent);
    while (length > 1 && parent[length - 1] != '/') {
        --length;
    }
    parent[length > 1 ? length - 1 : 1] = '\0';
    open_folder(parent);
}

static void open_entry(const struct tt_stat *entry)
{
    char path[TT_PATH_MAX];
    join_path(path, sizeof(path), folder, entry->name);
    if (entry->type == TT_DIRECTORY) {
        open_folder(path);
        return;
    }
    if ((entry->mode & 0111) != 0) {
        const char *const program[] = { path, NULL };
        run(path, program, -1, false);
        return;
    }
    const char *const editor[] = { "notes", path, NULL };
    run("/usr/bin/notes", editor, -1, false);
}

static int64_t remove_tree(const char *path)
{
    struct tt_stat stat;
    char child[TT_PATH_MAX];
    int64_t result = SYS2(SYS_STAT, path, &stat);
    bool directory = stat.type == TT_DIRECTORY;
    while (result == 0 && directory && SYS3(SYS_READDIR, path, 0, &stat) == 1) {
        join_path(child, sizeof(child), path, stat.name);
        result = remove_tree(child);
    }
    return result == 0 ? SYS1(SYS_UNLINK, path) : result;
}

static void finish(bool accept)
{
    char path[TT_PATH_MAX], target[TT_PATH_MAX];
    int64_t result = 0;
    if (accept) {
        join_path(target, sizeof(target), folder, name.text);
        if (selected >= 0) {
            join_path(path, sizeof(path), folder, entries[selected].name);
        }
        if (ask == ASK_FOLDER) {
            result = SYS2(SYS_MKDIR, target, 0755);
        } else if (ask == ASK_RENAME) {
            result = SYS2(SYS_RENAME, path, target);
        } else {
            result = remove_tree(path);
        }
    }
    status[0] = '\0';
    ask = ASK_NOTHING;
    load();
    if (result < 0) {
        snprintf(status, sizeof(status), "Olmadı: %s", error_text(result));
    }
}

static void draw_side(void)
{
    char documents[TT_PATH_MAX], pictures[TT_PATH_MAX];
    join_path(documents, sizeof(documents), home, "Belgeler");
    join_path(pictures, sizeof(pictures), home, "Resimler");
    const struct {
        const char *glyph, *label, *path;
    } places[] = { { "home", "Ev", home }, { "note", "Belgeler", documents }, { "brush", "Resimler", pictures },
                   { "bag", "Programlar", "/opt" }, { "disk", "Sistem", "/" } };
    gfx_fill(&ui.s, (struct rect){ 0, 0, SIDE, ui.s.height }, OPAQUE(ui.t.base));
    for (int i = 0; i < (int)ARRAY_SIZE(places); ++i) {
        struct rect r = { 8, 12 + i * 40, SIDE - 16, 36 };
        bool open = ui_row(&ui, r, strcmp(folder, places[i].path) == 0);
        gfx_glyph16(&ui.s, r.x + 12, r.y + 10, 100, OPAQUE(ui.t.accent), glyph_find(places[i].glyph));
        ui_label(&ui, FONT_BODY, r.x + 38, r.y + 9, ui.t.text, places[i].label);
        if (open) {
            open_folder(places[i].path);
        }
    }
}

static void draw_list(void)
{
    static uint64_t last_click;
    struct rect view = { SIDE + 8, TOP, ui.s.width - SIDE - 16, ui.s.height - TOP - 44 };
    scroll = ui_scroll(&ui, scroll, count * ROW, view.h);
    ui.s.clip = view;
    int opened = -1;
    for (int i = 0; i < count; ++i) {
        struct rect r = { view.x, view.y + i * ROW - scroll, view.w, ROW - 2 };
        if (r.y + r.h < view.y || r.y > view.y + view.h) {
            continue;
        }
        if (ui_row(&ui, r, i == selected) && ask == ASK_NOTHING) {
            uint64_t now = (uint64_t)SYS0(SYS_UPTIME);
            opened = selected == i && now - last_click < 500 ? i : opened;
            selected = i;
            last_click = now;
        }
        bool directory = entries[i].type == TT_DIRECTORY;
        gfx_glyph16(&ui.s, r.x + 10, r.y + 8, 100, OPAQUE(directory ? ui.t.accent : ui.t.muted),
                    glyph_find(directory ? "folder" : (entries[i].mode & 0111) != 0 ? "gear" : "file"));
        gfx_text_fit(&ui.s, FONT_BODY, r.x + 38, r.y + 7, r.w - 150, OPAQUE(ui.t.text), entries[i].name);
        if (!directory) {
            char size[32];
            if (entries[i].size < 1024) {
                snprintf(size, sizeof(size), "%lu bayt", entries[i].size);
            } else {
                snprintf(size, sizeof(size), "%lu KB", (entries[i].size + 1023) / 1024);
            }
            ui_label(&ui, FONT_CAPTION, r.x + r.w - gfx_text_width(FONT_CAPTION, size) - 12, r.y + 8, ui.t.muted, size);
        }
    }
    if (count == 0) {
        gfx_text_center(&ui.s, FONT_BODY, (struct rect){ view.x, view.y + 30, view.w, 30 }, OPAQUE(ui.t.muted),
                        "Bu klasör boş");
    }
    ui.s.clip = (struct rect){ 0, 0, ui.s.width, ui.s.height };
    if (opened >= 0) {
        struct tt_stat entry = entries[opened];
        open_entry(&entry);
    }
}

static void draw_bar(void)
{
    if (ui_button(&ui, (struct rect){ SIDE + 12, 12, 36, 32 }, "back", NULL, false)) {
        go_up();
    }
    gfx_text_fit(&ui.s, FONT_BOLD, SIDE + 60, 18, ui.s.width - SIDE - 210, OPAQUE(ui.t.text), folder);
    if (ui_button(&ui, (struct rect){ ui.s.width - 140, 12, 128, 32 }, "plus", "Yeni klasör", false)) {
        ask = ASK_FOLDER;
        name.text[0] = '\0';
    }
    int y = ui.s.height - 40, x = SIDE + 12;
    if (ask == ASK_FOLDER || ask == ASK_RENAME) {
        bool enter = ui.key == '\n', cancel = ui.key == KEY_ESCAPE;
        ui_field(&ui, (struct rect){ x, y, ui.s.width - x - 200, 32 }, &name, "Ad", true);
        bool accept = ui_button(&ui, (struct rect){ ui.s.width - 188, y, 84, 32 }, NULL, "Tamam", true);
        cancel = ui_button(&ui, (struct rect){ ui.s.width - 96, y, 84, 32 }, NULL, "Vazgeç", false) || cancel;
        if ((accept || enter) && name.text[0] != '\0') {
            finish(true);
            ui.again = true;
        } else if (cancel) {
            finish(false);
            ui.again = true;
        }
    } else if (ask == ASK_DELETE) {
        ui_label(&ui, FONT_BODY, x, y + 6, ui.t.text, "Kalıcı olarak silinsin mi?");
        if (ui_button(&ui, (struct rect){ ui.s.width - 188, y, 84, 32 }, NULL, "Sil", true)) {
            finish(true);
        } else if (ui_button(&ui, (struct rect){ ui.s.width - 96, y, 84, 32 }, NULL, "Vazgeç", false)) {
            finish(false);
        }
    } else if (selected >= 0) {
        if (ui_button(&ui, (struct rect){ x, y, 70, 32 }, NULL, "Aç", true)) {
            struct tt_stat entry = entries[selected];
            open_entry(&entry);
        } else if (ui_button(&ui, (struct rect){ x + 78, y, 120, 32 }, NULL, "Yeniden adlandır", false)) {
            ask = ASK_RENAME;
            strlcpy(name.text, entries[selected].name, sizeof(name.text));
        } else if (ui_button(&ui, (struct rect){ x + 206, y, 70, 32 }, "trash", "Sil", false)) {
            ask = ASK_DELETE;
        }
    } else {
        char text[160];
        snprintf(text, sizeof(text), "%d öğe", count);
        ui_label(&ui, FONT_CAPTION, x, y + 8, status[0] != '\0' ? ui.t.danger : ui.t.muted,
                 status[0] != '\0' ? status : text);
    }
}

int main(int argc, char **argv)
{
    home_path(home, sizeof(home));
    if (!ui_open(&ui, "Dosyalar", 760, 480, true)) {
        return 1;
    }
    open_folder(argc > 1 ? argv[1] : home);
    while (ui_wait(&ui, 0)) {
        do {
            ui_repaint(&ui);
            if (ask == ASK_NOTHING && ui.key == '\b') {
                go_up();
            }
            draw_side();
            draw_list();
            draw_bar();
        } while (ui_end(&ui));
    }
    return 0;
}
