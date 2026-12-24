#include <ttos/io.h>
#include <ttos/platform.h>

/* 8259 çifti: slave, master'ın 2 numaralı girişine bağlıdır. */
enum {
    MASTER_COMMAND = 0x20, MASTER_DATA = 0x21,
    SLAVE_COMMAND = 0xa0, SLAVE_DATA = 0xa1,
    COMMAND_INIT = 0x11, COMMAND_EOI = 0x20, COMMAND_READ_ISR = 0x0b,
    CASCADE_IRQ = 2,
};

static void io_wait(void)
{
    out_byte(0x80, 0);
}

static void command(uint16_t port, uint8_t value)
{
    out_byte(port, value);
    io_wait();
}

void pic_init(uint8_t vector_base)
{
    command(MASTER_COMMAND, COMMAND_INIT);
    command(SLAVE_COMMAND, COMMAND_INIT);
    command(MASTER_DATA, vector_base);
    command(SLAVE_DATA, (uint8_t)(vector_base + 8));
    command(MASTER_DATA, 1 << CASCADE_IRQ);
    command(SLAVE_DATA, CASCADE_IRQ);
    command(MASTER_DATA, 1);
    command(SLAVE_DATA, 1);
    pic_mask_all();
}

void pic_mask_all(void)
{
    out_byte(MASTER_DATA, 0xff);
    out_byte(SLAVE_DATA, 0xff);
}

void pic_mask(unsigned int irq)
{
    uint16_t port = irq < 8 ? MASTER_DATA : SLAVE_DATA;
    out_byte(port, (uint8_t)(in_byte(port) | (1U << (irq & 7))));
}

void pic_unmask(unsigned int irq)
{
    uint16_t port = irq < 8 ? MASTER_DATA : SLAVE_DATA;
    out_byte(port, (uint8_t)(in_byte(port) & ~(1U << (irq & 7))));
    if (irq >= 8) {
        pic_unmask(CASCADE_IRQ);
    }
}

void pic_eoi(unsigned int irq)
{
    if (irq >= 8) {
        out_byte(SLAVE_COMMAND, COMMAND_EOI);
    }
    out_byte(MASTER_COMMAND, COMMAND_EOI);
}

/* Sahte IRQ 7/15'te ISR biti boştur. IRQ 15'te master yine de EOI bekler. */
bool pic_is_spurious(unsigned int irq)
{
    if (irq != 7 && irq != 15) {
        return false;
    }
    uint16_t port = irq == 7 ? MASTER_COMMAND : SLAVE_COMMAND;
    out_byte(port, COMMAND_READ_ISR);
    if ((in_byte(port) & 0x80) != 0) {
        return false;
    }
    if (irq == 15) {
        out_byte(MASTER_COMMAND, COMMAND_EOI);
    }
    return true;
}
