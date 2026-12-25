#include <ttos/lib.h>
#include <ttos/log.h>
#include <ttos/memory.h>
#include <ttos/mutex.h>
#include <ttos/sha256.h>
#include <ttos/storage.h>
#include <ttos/vfs.h>

/*
 * Kalıcı dizinler diske tek parça anlık görüntü olarak yazılır. Diskte iki yuva
 * vardır; her kayıt eski olana gider ve başlık en son yazılır. Yazma sırasında
 * elektrik kesilse bile önceki kayıt sağlam kalır.
 */

#define SIGNATURE "TTOSDISK"
#define SLOT_MAGIC 0x31544f4c53545454UL

enum { BUFFER_SECTORS = 128, FIRST_SLOT = 8 };

struct superblock {
    char signature[8];
    uint32_t version, reserved;
    uint64_t sectors, slot_sectors;
    uint8_t padding[480];
};
_Static_assert(sizeof(struct superblock) == SECTOR_SIZE, "superblock size");

struct slot_header {
    uint64_t magic, generation, length;
    uint8_t digest[32];
    uint8_t padding[456];
};
_Static_assert(sizeof(struct slot_header) == SECTOR_SIZE, "slot header size");

struct writer {
    uint8_t *buffer;
    size_t used;
    uint64_t sector, limit, length;
    struct sha256 hash;
};

static struct disk disks[DISK_MAX];
static size_t disk_count;
static const struct disk *mounted, *blank;
static uint64_t slot_sectors, disk_generation, saved_generation;
static int active_slot;
static struct mutex storage_mutex;

static uint64_t slot_start(int slot)
{
    return FIRST_SLOT + (uint64_t)slot * slot_sectors;
}

static bool all_zero(const struct disk *disk, uint64_t sector, uint32_t count)
{
    uint8_t *buffer = kmalloc(count * SECTOR_SIZE);
    bool zero = buffer != NULL && ahci_read(disk, sector, buffer, count);
    for (size_t i = 0; zero && i < count * SECTOR_SIZE; ++i) {
        zero = buffer[i] == 0;
    }
    kfree(buffer);
    return zero;
}

/* Bölüm tabloları ve dosya sistemi imzaları baştaki 8 MiB'da ya da sondadır. */
static bool is_blank(const struct disk *disk)
{
    if (disk->sectors < 32768) {
        return false;
    }
    for (uint64_t sector = 0; sector < 16384; sector += BUFFER_SECTORS) {
        if (!all_zero(disk, sector, BUFFER_SECTORS)) {
            return false;
        }
    }
    return all_zero(disk, disk->sectors - BUFFER_SECTORS, BUFFER_SECTORS)
        && all_zero(disk, disk->sectors / 2, BUFFER_SECTORS);
}

static bool load_slot(const struct disk *disk, const struct slot_header *header, int slot)
{
    uint64_t sectors = ALIGN_UP(header->length, SECTOR_SIZE) / SECTOR_SIZE;
    uint64_t pages = ALIGN_UP(header->length, PAGE_SIZE) / PAGE_SIZE;
    if (header->length == 0 || sectors >= slot_sectors) {
        return false;
    }
    uint8_t *data = pmm_alloc(pages);
    if (data == NULL) {
        return false;
    }
    uint8_t digest[32];
    struct sha256 hash;
    bool valid = ahci_read(disk, slot_start(slot) + 1, data, (uint32_t)sectors);
    if (valid) {
        sha256_init(&hash);
        sha256_update(&hash, data, header->length);
        sha256_final(&hash, digest);
        valid = memcmp(digest, header->digest, 32) == 0 && vfs_import(data, header->length);
    }
    pmm_free(data, pages);
    return valid;
}

static bool mount(const struct disk *disk, const struct superblock *super)
{
    slot_sectors = super->slot_sectors;
    if (super->version != 1 || slot_sectors < 16
        || FIRST_SLOT + slot_sectors * 2 > disk->sectors) {
        return false;
    }
    struct slot_header *headers = kmalloc(2 * sizeof(*headers));
    if (headers == NULL || !ahci_read(disk, slot_start(0), &headers[0], 1)
        || !ahci_read(disk, slot_start(1), &headers[1], 1)) {
        kfree(headers);
        return false;
    }
    bool valid[2] = { headers[0].magic == SLOT_MAGIC, headers[1].magic == SLOT_MAGIC };
    int first = valid[1] && (!valid[0] || headers[1].generation > headers[0].generation) ? 1 : 0;
    bool loaded = false;
    for (int attempt = 0; attempt < 2 && !loaded; ++attempt) {
        int slot = attempt == 0 ? first : 1 - first;
        if (valid[slot] && load_slot(disk, &headers[slot], slot)) {
            active_slot = slot;
            disk_generation = headers[slot].generation;
            loaded = true;
        } else if (valid[slot]) {
            kprintf("Storage: snapshot %d is damaged, trying the other one\n", slot);
        }
    }
    bool empty = !valid[0] && !valid[1];
    if (empty) {
        active_slot = 1;
    }
    kfree(headers);
    if (loaded || empty) {
        mounted = disk;
        kprintf("Storage: mounted %s, generation %lu\n", disk->model, disk_generation);
    } else {
        kprintf("Storage: no usable snapshot on %s, leaving it untouched\n", disk->model);
    }
    return mounted != NULL;
}

static bool flush_buffer(struct writer *writer)
{
    uint32_t sectors = (uint32_t)(ALIGN_UP(writer->used, SECTOR_SIZE) / SECTOR_SIZE);
    if (writer->sector + sectors > writer->limit) {
        return false;
    }
    memset(writer->buffer + writer->used, 0, sectors * SECTOR_SIZE - writer->used);
    bool success = sectors == 0 || ahci_write(mounted, writer->sector, writer->buffer, sectors);
    writer->sector += sectors;
    writer->used = 0;
    return success;
}

static bool write_stream(void *context, const void *data, size_t size)
{
    struct writer *writer = context;
    const uint8_t *p = data;
    sha256_update(&writer->hash, data, size);
    writer->length += size;
    while (size != 0) {
        size_t room = BUFFER_SECTORS * SECTOR_SIZE - writer->used;
        size_t part = size < room ? size : room;
        memcpy(writer->buffer + writer->used, p, part);
        writer->used += part;
        p += part;
        size -= part;
        if (writer->used == BUFFER_SECTORS * SECTOR_SIZE && !flush_buffer(writer)) {
            return false;
        }
    }
    return true;
}

bool storage_sync(void)
{
    if (mounted == NULL) {
        return false;
    }
    mutex_lock(&storage_mutex);
    uint64_t generation = vfs_generation();
    bool success = generation == saved_generation;
    if (!success) {
        int slot = 1 - active_slot;
        struct writer writer = { .sector = slot_start(slot) + 1,
                                 .limit = slot_start(slot) + slot_sectors };
        struct slot_header header = { .magic = SLOT_MAGIC, .generation = disk_generation + 1 };
        writer.buffer = kmalloc(BUFFER_SECTORS * SECTOR_SIZE);
        sha256_init(&writer.hash);
        success = writer.buffer != NULL && vfs_export(write_stream, &writer) && flush_buffer(&writer)
               && ahci_flush(mounted);
        if (success) {
            header.length = writer.length;
            sha256_final(&writer.hash, header.digest);
            success = ahci_write(mounted, slot_start(slot), &header, 1) && ahci_flush(mounted);
        }
        if (success) {
            active_slot = slot;
            ++disk_generation;
            saved_generation = generation;
        } else {
            kprintf("Storage: saving failed, the previous snapshot is kept\n");
        }
        kfree(writer.buffer);
    }
    mutex_unlock(&storage_mutex);
    return success;
}

static void sync_thread(void *argument)
{
    (void)argument;
    for (;;) {
        thread_sleep_ms(3000);
        if (mounted != NULL && vfs_generation() != saved_generation) {
            storage_sync();
        }
    }
}

void storage_init(void)
{
    disk_count = ahci_init(disks, DISK_MAX);
    for (size_t i = 0; i < disk_count && mounted == NULL; ++i) {
        struct superblock super;
        if (ahci_read(&disks[i], 0, &super, 1) && memcmp(super.signature, SIGNATURE, 8) == 0) {
            mount(&disks[i], &super);
        }
    }
    for (size_t i = 0; mounted == NULL && blank == NULL && i < disk_count; ++i) {
        if (is_blank(&disks[i])) {
            blank = &disks[i];
            kprintf("Storage: %s is blank and can store user data\n", blank->model);
        }
    }
    if (mounted == NULL) {
        kprintf("Storage: no Horizon disk, changes are lost at power off\n");
    }
    saved_generation = vfs_generation();
    thread_create("storage-sync", sync_thread, NULL);
}

bool storage_mounted(void)
{
    return mounted != NULL;
}

const struct disk *storage_blank_disk(void)
{
    return mounted == NULL ? blank : NULL;
}

bool storage_format_blank(void)
{
    const struct disk *disk = storage_blank_disk();
    if (disk == NULL || !is_blank(disk)) {
        return false;
    }
    struct superblock super = { .version = 1, .sectors = disk->sectors };
    memcpy(super.signature, SIGNATURE, 8);
    super.slot_sectors = (disk->sectors - FIRST_SLOT) / 2;
    if (!ahci_write(disk, 0, &super, 1) || !ahci_flush(disk)) {
        return false;
    }
    slot_sectors = super.slot_sectors;
    active_slot = 1;
    disk_generation = 0;
    saved_generation = UINT64_MAX;
    mounted = disk;
    return storage_sync();
}

void storage_describe(char *buffer, size_t size)
{
    if (mounted != NULL) {
        snprintf(buffer, size, "%s (%lu MiB)", mounted->model, mounted->sectors / 2048);
    } else {
        strlcpy(buffer, "yok (geçici oturum)", size);
    }
}
