#include "ui.h"

static bool create_surface(struct ui *ui, const struct tt_window *w)
{
    ui->s = gfx_surface(w->pixels, w->width, w->height);
    return true;
}

bool ui_open(struct ui *ui, const char *title, int width, int height, bool resizable)
{
    struct tt_window w = { .width = width, .height = height, .min_width = width * 2 / 3,
                           .min_height = height * 2 / 3, .resizable = resizable };
    char *font = load_file("/usr/share/fonts/miyabi.fnt", NULL);
    memset(ui, 0, sizeof(*ui));
    if (font == NULL || !gfx_set_font(font)) {
        print("Yazı tipi yüklenemedi\n");
        return false;
    }
    strlcpy(w.title, title, sizeof(w.title));
    ui->window = (int)SYS1(SYS_WINDOW_CREATE, &w);
    if (ui->window < 0) {
        print("Pencere açılamadı; bu program masaüstü oturumu ister.\n");
        return false;
    }
    SYS1(SYS_THEME_GET, &ui->t);
    ui->again = true;
    return create_surface(ui, &w);
}

bool ui_wait(struct ui *ui, uint64_t milliseconds)
{
    struct tt_event e;
    ui->pressed = ui->released = ui->pty = ui->right = false;
    ui->key = 0;
    ui->wheel = 0;
    if (ui->again) {
        ui->again = false;
        return true;
    }
    int64_t result = SYS3(SYS_WINDOW_EVENT, ui->window, &e, milliseconds);
    if (result <= 0) {
        return result == 0;
    }
    if (e.type >= TT_EVENT_MOVE && e.type <= TT_EVENT_WHEEL) {
        ui->x = e.x;
        ui->y = e.y;
    }
    switch (e.type) {
    case TT_EVENT_DOWN:
        ui->right = (e.button & 2) != 0;
        ui->down = ui->pressed = true;
        ui->press_x = e.x;
        ui->press_y = e.y;
        break;
    case TT_EVENT_UP:
        ui->released = ui->down;
        ui->down = false;
        break;
    case TT_EVENT_WHEEL: ui->wheel = (int)e.key; break;
    case TT_EVENT_KEY: ui->key = e.key; break;
    case TT_EVENT_CLOSE: return false;
    case TT_EVENT_PTY: ui->pty = true; break;
    case TT_EVENT_THEME: SYS1(SYS_THEME_GET, &ui->t); break;
    case TT_EVENT_RESIZE: {
        struct tt_window w = { .width = e.x, .height = e.y };
        if (SYS2(SYS_WINDOW_RESIZE, ui->window, &w) == 0) {
            create_surface(ui, &w);
        }
        break;
    }
    default: break;
    }
    return true;
}

void ui_repaint(struct ui *ui)
{
    gfx_fill(&ui->s, (struct rect){ 0, 0, ui->s.width, ui->s.height }, OPAQUE(ui->t.surface));
}

/* Bir düğme durumu değiştirdiyse aynı kare yeni durumla bir kez daha çizilir. */
bool ui_end(struct ui *ui)
{
    if (ui->again) {
        ui->again = ui->pressed = ui->released = false;
        ui->key = 0;
        ui->wheel = 0;
        return true;
    }
    SYS1(SYS_WINDOW_PRESENT, ui->window);
    return false;
}

bool ui_hover(const struct ui *ui, struct rect r)
{
    return rect_contains(r, ui->x, ui->y) && rect_contains(ui->s.clip, ui->x, ui->y);
}

bool ui_clicked(const struct ui *ui, struct rect r)
{
    return ui->released && ui_hover(ui, r) && rect_contains(r, ui->press_x, ui->press_y);
}

void ui_label(struct ui *ui, enum font_face face, int x, int y, uint32_t color, const char *text)
{
    gfx_text(&ui->s, face, x, y, OPAQUE(color), text);
}

void ui_card(struct ui *ui, struct rect r)
{
    gfx_round(&ui->s, r, 12, OPAQUE(ui->t.raised));
    gfx_border(&ui->s, r, 12, 1, OPAQUE(ui->t.border));
}

bool ui_button(struct ui *ui, struct rect r, const char *glyph, const char *label, bool accent)
{
    bool hover = ui_hover(ui, r), clicked = ui_clicked(ui, r);
    uint32_t face = accent ? ui->t.accent : hover ? ui->t.hover : ui->t.raised;
    uint32_t ink = OPAQUE(accent ? ui->t.accent_text : ui->t.text);
    gfx_round(&ui->s, r, 8, accent && hover ? ALPHA(face, 215) : OPAQUE(face));
    if (!accent) {
        gfx_border(&ui->s, r, 8, 1, OPAQUE(ui->t.border));
    }
    int width = (glyph != NULL ? 16 : 0) + (label != NULL ? gfx_text_width(FONT_BODY, label) : 0)
              + (glyph != NULL && label != NULL ? 8 : 0);
    int x = r.x + (r.w - width) / 2;
    if (glyph != NULL) {
        gfx_glyph16(&ui->s, x, r.y + (r.h - 16) / 2, 100, ink, glyph_find(glyph));
        x += 24;
    }
    if (label != NULL) {
        gfx_text(&ui->s, FONT_BODY, x, r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, ink, label);
    }
    ui->again = ui->again || clicked;
    return clicked;
}

bool ui_row(struct ui *ui, struct rect r, bool selected)
{
    if (selected || ui_hover(ui, r)) {
        gfx_round(&ui->s, r, 8, selected ? ALPHA(ui->t.accent, 60) : OPAQUE(ui->t.hover));
    }
    bool clicked = ui_clicked(ui, r);
    ui->again = ui->again || clicked;
    return clicked;
}

bool ui_toggle(struct ui *ui, struct rect r, const char *label, bool value)
{
    struct rect track = { r.x + r.w - 44, r.y + (r.h - 24) / 2, 44, 24 };
    bool clicked = ui_clicked(ui, r);
    ui_label(ui, FONT_BODY, r.x, r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, ui->t.text, label);
    gfx_round(&ui->s, track, 12, OPAQUE(value ? ui->t.accent : ui->t.border));
    gfx_round(&ui->s, (struct rect){ track.x + (value ? 23 : 3), track.y + 3, 18, 18 }, 9, OPAQUE(0xffffff));
    ui->again = ui->again || clicked;
    return clicked;
}

void ui_type(char *text, size_t size, uint32_t key)
{
    size_t length = strlen(text);
    if (key == '\b') {
        while (length != 0 && ((uint8_t)text[--length] & 0xc0) == 0x80) {
        }
    } else if (key >= 32 && key < 0xe000 && length + 4 < size) {
        length += utf8_encode(key, text + length);
    }
    text[length] = '\0';
}

bool ui_field(struct ui *ui, struct rect r, struct ui_text *field, const char *hint, bool focused)
{
    int y = r.y + (r.h - gfx_font_height(FONT_BODY)) / 2, x = r.x + 12;
    char dots[256];
    if (focused) {
        ui_type(field->text, sizeof(field->text), ui->key);
    }
    size_t used = 0;
    for (const char *p = field->text; *p != '\0' && used + 4 < sizeof(dots); ++p) {
        if (((uint8_t)*p & 0xc0) != 0x80) {
            used += utf8_encode(0x2022, dots + used);
        }
    }
    dots[used] = '\0';
    const char *shown = field->secret ? dots : field->text;
    gfx_round(&ui->s, r, 8, OPAQUE(ui->t.base));
    gfx_border(&ui->s, r, 8, 1, OPAQUE(focused ? ui->t.accent : ui->t.border));
    struct rect clip = ui->s.clip;
    ui->s.clip = rect_intersect(clip, (struct rect){ r.x + 8, r.y, r.w - 16, r.h });
    int width = gfx_text_width(FONT_BODY, shown);
    x -= width > r.w - 28 ? width - (r.w - 28) : 0;
    if (field->text[0] == '\0') {
        gfx_text(&ui->s, FONT_BODY, x + 3, y, OPAQUE(ui->t.muted), hint);
    } else {
        x = gfx_text(&ui->s, FONT_BODY, x, y, OPAQUE(ui->t.text), shown);
    }
    if (focused) {
        gfx_fill(&ui->s, (struct rect){ x, y, 2, gfx_font_height(FONT_BODY) }, OPAQUE(ui->t.accent));
    }
    ui->s.clip = clip;
    bool clicked = ui_clicked(ui, r);
    ui->again = ui->again || clicked;
    return clicked;
}

int ui_scroll(const struct ui *ui, int offset, int content, int view)
{
    offset += ui->wheel * 48;
    int limit = content > view ? content - view : 0;
    return offset < 0 ? 0 : offset > limit ? limit : offset;
}
