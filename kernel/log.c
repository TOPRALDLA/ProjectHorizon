#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/platform.h>
#include <ttos/serial.h>
#include <ttos/spinlock.h>
#include <ttos/tty.h>

enum { LOG_SIZE = 32768 };

static char ring[LOG_SIZE];
static uint64_t written;
static bool line_start = true;
static struct tty *console;
static spinlock_t log_lock = SPINLOCK_INIT;

static void output(const char *text, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        ring[written++ % LOG_SIZE] = text[i];
    }
    serial_write_length(text, length);
    if (console != NULL) {
        tty_write(console, text, length);
    }
}

void kprintf(const char *format, ...)
{
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);

    uint64_t flags = spin_lock_irqsave(&log_lock);
    const char *start = message;
    while (*start != '\0') {
        size_t length = 0;
        while (start[length] != '\0' && start[length] != '\n') {
            ++length;
        }
        bool newline = start[length] == '\n';
        if (line_start && length != 0) {
            char stamp[32];
            uint64_t now = time_ns() / 1000;
            int size = snprintf(stamp, sizeof(stamp), "[%5lu.%06lu] ", now / 1000000, now % 1000000);
            output(stamp, (size_t)size);
        }
        output(start, length + (newline ? 1 : 0));
        line_start = newline;
        start += length + (newline ? 1 : 0);
    }
    spin_unlock_irqrestore(&log_lock, flags);
}

/* Ekran hazır olana kadar biriken satırlar da terminale basılır. */
void log_attach_tty(struct tty *tty)
{
    log_dump(tty);
    console = tty;
}

void log_dump(struct tty *tty)
{
    char chunk[128];
    uint64_t end = __atomic_load_n(&written, __ATOMIC_ACQUIRE);
    uint64_t position = end > LOG_SIZE ? end - LOG_SIZE : 0;
    while (position < end) {
        size_t length = 0;
        while (length < sizeof(chunk) && position < end) {
            chunk[length++] = ring[position++ % LOG_SIZE];
        }
        tty_write(tty, chunk, length);
    }
}

void log_break_lock(void)
{
    log_lock = (spinlock_t)SPINLOCK_INIT;
}
