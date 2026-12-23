#include <ttos/serial.h>

#include <stdint.h>

_Noreturn void kernel_main(uint32_t magic, uintptr_t boot_information)
{
    serial_init();
    if (magic != 0x36d76289 || boot_information == 0) {
        serial_write("TTOS: invalid Multiboot2 handoff\n");
    } else {
        serial_write("TopraksThingsOS\n");
        serial_write("TTOS Kernel\n");
        serial_write("Architecture: x86_64\n");
        serial_write("Boot protocol: Multiboot2\n");
        serial_write("Kernel initialized successfully.\n");
    }

    for (;;) {
        __asm__ volatile("cli; hlt" : : : "memory");
    }
}
