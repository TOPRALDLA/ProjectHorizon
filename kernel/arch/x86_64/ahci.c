#include <ttos/io.h>
#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/platform.h>
#include <ttos/sched.h>
#include <ttos/storage.h>

/* AHCI SATA sürücüsü: tek komut yuvası, kesmesiz (polling) çalışır. */

enum {
    HOST_CAP = 0x00, HOST_GHC = 0x04, HOST_PI = 0x0c, HOST_CAP2 = 0x24, HOST_BOHC = 0x28,
    PORT_CLB = 0x00, PORT_FB = 0x08, PORT_IS = 0x10, PORT_IE = 0x14, PORT_CMD = 0x18, PORT_TFD = 0x20,
    PORT_SIG = 0x24, PORT_SSTS = 0x28, PORT_SERR = 0x30, PORT_CI = 0x38,
    CMD_ST = 1 << 0, CMD_FRE = 1 << 4, CMD_FR = 1 << 14, CMD_CR = 1 << 15,
    ATA_READ = 0x25, ATA_WRITE = 0x35, ATA_FLUSH = 0xea, ATA_IDENTIFY = 0xec,
    BOUNCE_PAGES = 16, BOUNCE_SECTORS = BOUNCE_PAGES * 8,
};

static uint64_t base;
static struct { uint32_t *list, *table; uint8_t *bounce; } ports[32];

static uint32_t read_reg(uint32_t reg)
{
    return *(volatile uint32_t *)(base + reg);
}

static void write_reg(uint32_t reg, uint32_t value)
{
    *(volatile uint32_t *)(base + reg) = value;
}

static uint32_t port_reg(int port, uint32_t reg)
{
    return 0x100 + (uint32_t)port * 0x80 + reg;
}

static bool wait_clear(uint32_t reg, uint32_t mask, uint64_t milliseconds)
{
    uint64_t end = time_ns() + milliseconds * 1000000;
    while ((read_reg(reg) & mask) != 0) {
        if (time_ns() > end) {
            return false;
        }
        thread_yield();
    }
    return true;
}

static bool issue(int port, uint8_t command, uint64_t sector, uint32_t count, uint32_t bytes, bool write)
{
    uint32_t *list = ports[port].list, *table = ports[port].table;
    uint8_t *fis = (uint8_t *)table;
    memset(table, 0, 0x90);
    fis[0] = 0x27;
    fis[1] = 0x80;
    fis[2] = command;
    fis[4] = (uint8_t)sector;
    fis[5] = (uint8_t)(sector >> 8);
    fis[6] = (uint8_t)(sector >> 16);
    fis[7] = 0x40;
    fis[8] = (uint8_t)(sector >> 24);
    fis[9] = (uint8_t)(sector >> 32);
    fis[10] = (uint8_t)(sector >> 40);
    fis[12] = (uint8_t)count;
    fis[13] = (uint8_t)(count >> 8);
    table[0x20] = (uint32_t)(uint64_t)ports[port].bounce;
    table[0x21] = (uint32_t)((uint64_t)ports[port].bounce >> 32);
    table[0x23] = bytes - 1;
    list[0] = 5 | (write ? 1U << 6 : 0) | (bytes != 0 ? 1U << 16 : 0);
    list[1] = 0;
    if (!wait_clear(port_reg(port, PORT_TFD), 0x88, 5000)) {
        return false;
    }
    write_reg(port_reg(port, PORT_IS), 0xffffffff);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    write_reg(port_reg(port, PORT_CI), 1);
    bool finished = wait_clear(port_reg(port, PORT_CI), 1, 30000);
    return finished && (read_reg(port_reg(port, PORT_TFD)) & 0x89) == 0
        && (read_reg(port_reg(port, PORT_IS)) & (1U << 30)) == 0;
}

static bool start_port(int port)
{
    uint32_t command = port_reg(port, PORT_CMD);
    write_reg(command, read_reg(command) & ~(uint32_t)CMD_ST);
    if (!wait_clear(command, CMD_CR, 1000)) {
        return false;
    }
    write_reg(command, read_reg(command) & ~(uint32_t)CMD_FRE);
    if (!wait_clear(command, CMD_FR, 1000)) {
        return false;
    }
    uint8_t *memory = pmm_alloc(1);
    ports[port].bounce = pmm_alloc(BOUNCE_PAGES);
    if (memory == NULL || ports[port].bounce == NULL
        || ((read_reg(HOST_CAP) >> 31) == 0 && (uint64_t)ports[port].bounce >> 32 != 0)) {
        return false;
    }
    memset(memory, 0, PAGE_SIZE);
    ports[port].list = (uint32_t *)memory;
    ports[port].table = (uint32_t *)(memory + 0x800);
    uint64_t table = (uint64_t)ports[port].table, fis = (uint64_t)memory + 0x400;
    ports[port].list[2] = (uint32_t)table;
    ports[port].list[3] = (uint32_t)(table >> 32);
    write_reg(port_reg(port, PORT_CLB), (uint32_t)(uint64_t)memory);
    write_reg(port_reg(port, PORT_CLB) + 4, (uint32_t)((uint64_t)memory >> 32));
    write_reg(port_reg(port, PORT_FB), (uint32_t)fis);
    write_reg(port_reg(port, PORT_FB) + 4, (uint32_t)(fis >> 32));
    write_reg(port_reg(port, PORT_SERR), 0xffffffff);
    write_reg(port_reg(port, PORT_IE), 0);
    write_reg(command, read_reg(command) | CMD_FRE);
    write_reg(command, read_reg(command) | CMD_ST);
    return true;
}

static bool identify(int port, struct disk *disk)
{
    if (!issue(port, ATA_IDENTIFY, 0, 0, 512, false)) {
        return false;
    }
    const uint16_t *id = (const uint16_t *)ports[port].bounce;
    for (int i = 0; i < 20; ++i) {
        disk->model[i * 2] = (char)(id[27 + i] >> 8);
        disk->model[i * 2 + 1] = (char)id[27 + i];
    }
    for (int i = 39; i >= 0 && disk->model[i] == ' '; --i) {
        disk->model[i] = '\0';
    }
    memcpy(&disk->sectors, &id[100], 8);
    bool large_sectors = (id[106] & 0xd000) == 0x5000;
    disk->port = port;
    return (id[83] & (1 << 10)) != 0 && disk->sectors != 0 && !large_sectors;
}

static void find_controller(const struct pci_device *device, void *context)
{
    if (device->class_code == 1 && device->subclass == 6 && base == 0) {
        uint32_t bar = pci_read(device, 0x24);
        pci_write(device, 4, (pci_read(device, 4) & 0xffff) | 6);
        base = bar & ~0xfUL;
        *(bool *)context = true;
    }
}

size_t ahci_init(struct disk *disks, size_t capacity)
{
    bool found = false;
    size_t count = 0;
    pci_enumerate(find_controller, &found);
    if (!found || base == 0) {
        return 0;
    }
    if ((read_reg(HOST_CAP2) & 1) != 0) {
        write_reg(HOST_BOHC, read_reg(HOST_BOHC) | 2);
        wait_clear(HOST_BOHC, 1, 2000);
    }
    write_reg(HOST_GHC, (read_reg(HOST_GHC) | (1U << 31)) & ~2U);
    uint32_t implemented = read_reg(HOST_PI);
    for (int port = 0; port < 32 && count < capacity; ++port) {
        if ((implemented & (1U << port)) == 0
            || (read_reg(port_reg(port, PORT_SSTS)) & 15) != 3
            || read_reg(port_reg(port, PORT_SIG)) != 0x101) {
            continue;
        }
        struct disk disk = { 0 };
        if (start_port(port) && identify(port, &disk)) {
            kprintf("Disk: %s, %lu MiB on SATA port %d\n", disk.model, disk.sectors / 2048, port);
            disks[count++] = disk;
        }
    }
    return count;
}

bool ahci_read(const struct disk *disk, uint64_t sector, void *buffer, uint32_t count)
{
    uint8_t *output = buffer;
    while (count != 0) {
        uint32_t part = count < BOUNCE_SECTORS ? count : BOUNCE_SECTORS;
        if (sector + part > disk->sectors
            || !issue(disk->port, ATA_READ, sector, part, part * SECTOR_SIZE, false)) {
            return false;
        }
        memcpy(output, ports[disk->port].bounce, part * SECTOR_SIZE);
        output += part * SECTOR_SIZE;
        sector += part;
        count -= part;
    }
    return true;
}

bool ahci_write(const struct disk *disk, uint64_t sector, const void *buffer, uint32_t count)
{
    const uint8_t *input = buffer;
    while (count != 0) {
        uint32_t part = count < BOUNCE_SECTORS ? count : BOUNCE_SECTORS;
        if (sector + part > disk->sectors) {
            return false;
        }
        memcpy(ports[disk->port].bounce, input, part * SECTOR_SIZE);
        if (!issue(disk->port, ATA_WRITE, sector, part, part * SECTOR_SIZE, true)) {
            return false;
        }
        input += part * SECTOR_SIZE;
        sector += part;
        count -= part;
    }
    return true;
}

bool ahci_flush(const struct disk *disk)
{
    return issue(disk->port, ATA_FLUSH, 0, 0, 0, false);
}
