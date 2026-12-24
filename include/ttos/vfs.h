#ifndef TTOS_VFS_H
#define TTOS_VFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ttos/abi.h>

/* uid 0 bütün izinleri aşar. Yollar mutlak ve sadeleştirilmiş olmalıdır. */

struct vfs_node;

struct vfs_file {
    struct vfs_node *node;
    uint64_t offset;
    uint32_t flags, references;
};

void vfs_init(void);
void vfs_unpack_tar(const void *data, size_t size);
bool vfs_normalize(const char *cwd, const char *path, char output[TT_PATH_MAX]);

int vfs_open(const char *path, uint32_t flags, uint32_t uid, struct vfs_file **file);
void vfs_retain(struct vfs_file *file);
void vfs_close(struct vfs_file *file);
int64_t vfs_read(struct vfs_file *file, void *buffer, size_t size);
int64_t vfs_write(struct vfs_file *file, const void *buffer, size_t size);
int vfs_stat(const char *path, uint32_t uid, struct tt_stat *stat);
int vfs_readdir(const char *path, uint32_t index, uint32_t uid, struct tt_stat *stat);
int vfs_mkdir(const char *path, uint32_t mode, uint32_t uid);
int vfs_unlink(const char *path, uint32_t uid);
int vfs_rename(const char *from, const char *to, uint32_t uid);
int vfs_chmod(const char *path, uint32_t mode, uint32_t uid);
int vfs_chown(const char *path, uint32_t owner, uint32_t uid);
int vfs_access_execute(const char *path, uint32_t uid);

/* Çekirdek içi kolaylıklar; dönen tampon kfree ile bırakılır ve NUL ile biter. */
char *vfs_load(const char *path, uint32_t uid, size_t *size);
int vfs_store(const char *path, const void *data, size_t size, uint32_t mode, uint32_t owner);

/* Kalıcı dizinlerin (/home, /etc, /opt, /var) akışa yazılması ve geri yüklenmesi. */
typedef bool (*vfs_sink)(void *context, const void *data, size_t size);
bool vfs_export(vfs_sink sink, void *context);
bool vfs_import(const uint8_t *data, size_t size);
uint64_t vfs_generation(void);

#endif
