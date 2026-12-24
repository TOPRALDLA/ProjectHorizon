#ifndef PKG_H
#define PKG_H

#include "tt.h"

/* Paket: control dosyası ve /opt altına kurulacak dosyaları taşıyan ustar arşivi. */

struct package {
    char name[32], version[16], digest[65], depends[64], title[48], description[96];
    uint64_t size;
    char installed[16];     /* Kurulu sürüm; kurulu değilse boş. */
};

size_t pkg_list(struct package *packages, size_t capacity);
bool pkg_find(const char *name, struct package *package);
bool pkg_install(const char *name, char *message, size_t size);
bool pkg_remove(const char *name, char *message, size_t size);

#endif
