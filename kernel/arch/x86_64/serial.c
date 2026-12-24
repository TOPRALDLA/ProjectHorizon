#include <ttos/io.h>
#include <ttos/platform.h>
#include <ttos/serial.h>
#include <ttos/spinlock.h>
#include <ttos/tty.h>

enum { COM1 = 0x3f8, COM1_IRQ = 4, TX_POLL_LIMIT = 100000 };

static spinlock_t serial_lock = SPINLOCK_INIT;
static bool present;

void serial_init(void)
{
    out_byte(COM1 + 1, 0x00);
    out_byte(COM1 + 3, 0x80);
    out_byte(COM1 + 0, 0x01);
    out_byte(COM1 + 1, 0x00);
    out_byte(COM1 + 3, 0x03);
    out_byte(COM1 + 2, 0xc7);
    /* Loopback testi: seri port yoksa gönderilen bayt geri gelmez. */
    out_byte(COM1 + 4, 0x1e);
    out_byte(COM1 + 0, 0xae);
    for (unsigned int i = 0; i < TX_POLL_LIMIT && !present; ++i) {
        present = in_byte(COM1 + 5) != 0xff && (in_byte(COM1 + 5) & 1) != 0
               && in_byte(COM1) == 0xae;
    }
    out_byte(COM1 + 4, 0x0b);
}

bool serial_present(void)
{
    return present;
}

static void serial_interrupt(unsigned int irq, struct interrupt_frame *frame)
{
    (void)irq;
    (void)frame;
    for (int i = 0; i < 64 && (in_byte(COM1 + 5) & 1) != 0; ++i) {
        tty_serial_receive(in_byte(COM1));
    }
}

void serial_enable_interrupts(void)
{
    if (present && irq_register(COM1_IRQ, serial_interrupt)) {
        out_byte(COM1 + 1, 0x01);
        irq_unmask(COM1_IRQ);
    }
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

void serial_write_length(const char *text, size_t length)
{
    if (!present) {
        return;
    }
    uint64_t flags = spin_lock_irqsave(&serial_lock);
    for (size_t i = 0; i < length; ++i) {
        if (text[i] == '\n') {
            serial_putc('\r');
        }
        serial_putc(text[i]);
    }
    spin_unlock_irqrestore(&serial_lock, flags);
}

void serial_write(const char *text)
{
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    serial_write_length(text, length);
}

void serial_break_lock(void)
{
    serial_lock = (spinlock_t)SPINLOCK_INIT;
}
