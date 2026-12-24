#ifndef TTOS_TTY_H
#define TTOS_TTY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TTY_COUNT 4

#include <ttos/abi.h>

struct tty;

void display_init(void);
bool display_present(void);
void display_geometry(unsigned int *columns, unsigned int *rows);
void display_clear(void);
bool display_pixels(unsigned int *width, unsigned int *height);
void display_blit(const uint32_t *pixels, unsigned int stride, unsigned int x, unsigned int y,
                  unsigned int width, unsigned int height, unsigned int factor);
void display_describe(char *buffer, size_t size);
void display_draw(unsigned int column, unsigned int row, uint32_t codepoint,
                  uint8_t foreground, uint8_t background);

void tty_init(void);
struct tty *tty_get(unsigned int index);
struct tty *tty_serial(void);
const char *tty_name(const struct tty *tty);
unsigned int tty_columns(const struct tty *tty);
unsigned int tty_rows(const struct tty *tty);
void tty_set_visible(bool visible);
void tty_set_foreground(struct tty *tty, uint32_t pid);
int tty_pty_open(uint32_t owner, uint32_t columns, uint32_t rows, uint32_t mode);
struct tty *tty_pty(uint32_t index, uint32_t owner);
void tty_pty_release(uint32_t owner);
void tty_pty_cells(struct tty *tty, uint32_t *cells, struct tt_pty_state *state, int scroll);
uint32_t tty_read_key_user(struct tty *tty, uint64_t milliseconds);
void tty_switch(unsigned int index);
void tty_scroll_view(int pages);
void tty_write(struct tty *tty, const char *text, size_t length);
void tty_printf(struct tty *tty, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
void tty_input(struct tty *tty, uint32_t key);
void tty_input_active(uint32_t key);
void tty_serial_receive(uint8_t byte);
uint32_t tty_read_key(struct tty *tty);
void tty_break_locks(void);

#endif
