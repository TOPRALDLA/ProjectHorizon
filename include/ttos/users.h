#ifndef TTOS_USERS_H
#define TTOS_USERS_H

#include <stdbool.h>
#include <stddef.h>
#include <ttos/abi.h>

/* Hesaplar /etc/users içindedir; parolalar tuzlu ve yinelemeli SHA-256'dır. */

size_t users_list(struct tt_user *users, size_t capacity);
bool users_find(uint32_t uid, struct tt_user *user);
bool users_authenticate(const char *name, const char *password, struct tt_user *user);
int users_add(const char *name, const char *full_name, const char *password, bool admin);
int users_remove(const char *name);
int users_set_password(const char *name, const char *password);
void random_bytes(void *buffer, size_t size);

#endif
