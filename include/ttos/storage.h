#ifndef TTOS_STORAGE_H
#define TTOS_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SECTOR_SIZE = 512, DISK_MAX = 8 };

struct disk {
    char model[41];
    uint64_t sectors;
    int port;
};

size_t ahci_init(struct disk *disks, size_t capacity);
bool ahci_read(const struct disk *disk, uint64_t sector, void *buffer, uint32_t count);
bool ahci_write(const struct disk *disk, uint64_t sector, const void *buffer, uint32_t count);
bool ahci_flush(const struct disk *disk);

/*
 * Çekirdek yalnız kendi imzasını taşıyan diski kullanır. Boş bir disk ancak
 * kullanıcı açıkça seçerse hazırlanır; içinde veri olan diske dokunulmaz.
 */
void storage_init(void);
bool storage_mounted(void);
const struct disk *storage_blank_disk(void);
bool storage_format_blank(void);
bool storage_sync(void);
void storage_describe(char *buffer, size_t size);

#endif
