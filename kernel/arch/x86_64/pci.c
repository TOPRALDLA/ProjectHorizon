#include <ttos/io.h>
#include <ttos/platform.h>
#include <ttos/spinlock.h>

static spinlock_t pci_lock = SPINLOCK_INIT;

static uint32_t config_read(uint32_t bus, uint32_t slot, uint32_t function, uint32_t offset)
{
    uint64_t flags = spin_lock_irqsave(&pci_lock);
    out_long(0xcf8, 0x80000000U | (bus << 16) | (slot << 11) | (function << 8) | offset);
    uint32_t value = in_long(0xcfc);
    spin_unlock_irqrestore(&pci_lock, flags);
    return value;
}

uint32_t pci_read(const struct pci_device *d, uint32_t offset)
{
    return config_read(d->bus, d->slot, d->function, offset);
}

void pci_write(const struct pci_device *d, uint32_t offset, uint32_t value)
{
    uint64_t flags = spin_lock_irqsave(&pci_lock);
    out_long(0xcf8, 0x80000000U | ((uint32_t)d->bus << 16) | ((uint32_t)d->slot << 11)
                    | ((uint32_t)d->function << 8) | offset);
    out_long(0xcfc, value);
    spin_unlock_irqrestore(&pci_lock, flags);
}

void pci_enumerate(pci_callback callback, void *context)
{
    for (uint32_t bus = 0; bus < 256; ++bus) {
        for (uint32_t slot = 0; slot < 32; ++slot) {
            uint32_t functions = 1;
            for (uint32_t function = 0; function < functions; ++function) {
                uint32_t id = config_read(bus, slot, function, 0);
                if ((id & 0xffff) == 0xffff) {
                    continue;
                }
                if (function == 0 && (config_read(bus, slot, 0, 0x0c) & 0x800000) != 0) {
                    functions = 8;
                }
                uint32_t class_info = config_read(bus, slot, function, 8);
                struct pci_device device = {
                    (uint8_t)bus, (uint8_t)slot, (uint8_t)function,
                    (uint8_t)(class_info >> 24), (uint8_t)(class_info >> 16),
                    (uint16_t)id, (uint16_t)(id >> 16),
                };
                callback(&device, context);
            }
        }
    }
}

const char *pci_vendor_name(uint16_t vendor)
{
    switch (vendor) {
    case 0x1002: case 0x1022: return "AMD";
    case 0x10de: return "NVIDIA";
    case 0x8086: return "Intel";
    case 0x1234: return "QEMU";
    case 0x1af4: case 0x1b36: return "Red Hat";
    case 0x15ad: return "VMware";
    case 0x80ee: return "VirtualBox";
    case 0x10ec: return "Realtek";
    case 0x14e4: return "Broadcom";
    case 0x144d: return "Samsung";
    case 0x1414: return "Microsoft";
    case 0x14c3: return "MediaTek";
    case 0x168c: case 0x17cb: return "Qualcomm";
    default: return "Unknown";
    }
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass)
{
    switch ((class_code << 8) | subclass) {
    case 0x0101: return "IDE controller";
    case 0x0106: return "SATA controller";
    case 0x0108: return "NVMe controller";
    case 0x0200: return "Ethernet controller";
    case 0x0403: return "Audio device";
    case 0x0600: return "Host bridge";
    case 0x0601: return "ISA bridge";
    case 0x0604: return "PCI bridge";
    case 0x0c03: return "USB controller";
    case 0x0c05: return "SMBus controller";
    default: break;
    }
    switch (class_code) {
    case 0x01: return "Storage controller";
    case 0x02: return "Network controller";
    case 0x03: return "Display controller";
    case 0x04: return "Multimedia device";
    case 0x06: return "Bridge";
    case 0x08: return "System peripheral";
    case 0x0d: return "Wireless controller";
    default: return "Device";
    }
}
