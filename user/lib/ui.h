#ifndef UI_H
#define UI_H

#include <ttos/gfx.h>
#include "tt.h"

/*
 * Küçük arayüz kitaplığı. Program her olayda pencereyi baştan çizer; bir düğme
 * çağrısı hem düğmeyi çizer hem tıklanıp tıklanmadığını döndürür.
 */

struct ui {
    int window;
    struct surface s;
    struct tt_theme t;
    int x, y;
    bool down, pressed, released, right;    /* pressed ve released yalnız o olayda doğrudur. */
    int press_x, press_y, wheel;
    uint32_t key;
    bool pty, again;
};

struct ui_text {
    char text[128];
    bool secret;
};

bool ui_open(struct ui *ui, const char *title, int width, int height, bool resizable);
/* Olay bekler; pencere kapanınca false döner. 0 ms süresiz bekler. */
bool ui_wait(struct ui *ui, uint64_t milliseconds);
/* ui_wait döngüsünde do { ... } while (ui_end(ui)) ile kullanılır. */
bool ui_end(struct ui *ui);
void ui_repaint(struct ui *ui);

bool ui_hover(const struct ui *ui, struct rect r);
bool ui_clicked(const struct ui *ui, struct rect r);
void ui_label(struct ui *ui, enum font_face face, int x, int y, uint32_t color, const char *text);
void ui_card(struct ui *ui, struct rect r);
bool ui_button(struct ui *ui, struct rect r, const char *glyph, const char *label, bool accent);
bool ui_row(struct ui *ui, struct rect r, bool selected);
bool ui_toggle(struct ui *ui, struct rect r, const char *label, bool value);
/* Odaktaki alana yazar; tıklanınca true döner. */
bool ui_field(struct ui *ui, struct rect r, struct ui_text *field, const char *hint, bool focused);
void ui_type(char *text, size_t size, uint32_t key);
int ui_scroll(const struct ui *ui, int offset, int content, int view);

#endif
