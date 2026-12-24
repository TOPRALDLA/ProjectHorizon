#ifndef TTOS_LOG_H
#define TTOS_LOG_H

#include <stddef.h>

struct tty;

void kprintf(const char *format, ...) __attribute__((format(printf, 1, 2)));
void log_attach_tty(struct tty *tty);
void log_dump(struct tty *tty);
void log_break_lock(void);

#endif
