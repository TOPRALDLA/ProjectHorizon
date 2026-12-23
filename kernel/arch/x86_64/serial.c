#include <ttos/serial.h>

#include <stdint.h>

enum { COM1 = 0x3f8, TX_POLL_LIMIT = 100000 };

static inline void out_byte(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t in_byte(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void serial_init(void)
{
    out_byte(COM1 + 1, 0x00);
    out_byte(COM1 + 3, 0x80);
    out_byte(COM1 + 0, 0x01);
    out_byte(COM1 + 1, 0x00);
    out_byte(COM1 + 3, 0x03);
    out_byte(COM1 + 2, 0xc7);
    out_byte(COM1 + 4, 0x03);
}

static void serial_putc(char character)
{
    for (unsigned int i = 0; i < TX_POLL_LIMIT; ++i) {
        if ((in_byte(COM1 + 5) & 0x20) != 0) {
            out_byte(COM1, (uint8_t)character);
            return;
        }
    }
}

void serial_write(const char *text)
{
    while (*text != '\0') {
        if (*text == '\n') {
            serial_putc('\r');
        }
        serial_putc(*text++);
    }
}
