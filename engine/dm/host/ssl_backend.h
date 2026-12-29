// nn::ssl certificate contexts (hle_ssl_apple.m), a local service operation: no connection is made.
// The guest's Context objects are keys of a host registry: the SDK's private fields are never read or written.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// nn::ssl results the backend returns (module 123): Horizon's numbers, as the SDK's callers compare them
enum { DM_SSL_FAIL = 0x2a2, DM_SSL_BAD_POINTER = 0xe27b };
uint32_t dm_ssl_finalize(void);
uint32_t dm_ssl_context_create(void *object, unsigned version);
uint32_t dm_ssl_context_destroy(void *object);
uint32_t dm_ssl_context_id(void *object, uint64_t *out);
uint32_t dm_ssl_import_server(void *object, uint64_t *id, const void *bytes, unsigned size, int format);
uint32_t dm_ssl_import_client(void *object, uint64_t *id, const void *bytes, unsigned size, const char *password, unsigned password_size);
uint32_t dm_ssl_remove_pki(void *object, uint64_t id);
