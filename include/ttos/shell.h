#ifndef TTOS_SHELL_H
#define TTOS_SHELL_H

#include <stdbool.h>

struct tty;

bool shell_run_command(struct tty *tty, char *line, bool administrator);
void shell_thread(void *tty);
void ttfetch(struct tty *tty);
void bench_run(struct tty *tty);
void selftest_run(struct tty *tty);
void credits(struct tty *tty);

#endif
