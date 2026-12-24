#ifndef TTOS_SERIAL_H
#define TTOS_SERIAL_H

#include <stdbool.h>
#include <stddef.h>

void serial_init(void);
bool serial_present(void);
void serial_enable_interrupts(void);
void serial_write(const char *text);
void serial_write_length(const char *text, size_t length);
void serial_break_lock(void);

#endif
