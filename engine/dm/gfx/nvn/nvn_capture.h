// The field walk over a recorded command: which of its bytes are addresses or object pointers. Every submission goes through it as its commands are copied (nvn_queue.inc nq_record_one).
// The walk and its asserts are what is left of the frame recorder (DM_NVN_CAPTURE); its file format went on 27 Dec 2026. Plain C: the test (dm/gfx/tests/t_capture.c) runs without a GPU.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "nvn_obj.h"

enum { CAP_K_TEX = 1, CAP_K_TEXIN, CAP_K_PROG, CAP_K_DPOOL, CAP_K_SYNC, CAP_K_SEG, CAP_K_POOL, CAP_K_N };   // CAP_K_TEXIN: a tex_t snapshot inside the record (hle_nvn.c tex_snap); index = byte offset from the payload
// The field walk: every pointer or address a record's payload holds.
// addr: an address field; len is how many bytes the record uses there when known (0 = a buffer of unknown extent), writable: the GPU writes there (events)
// obj: an object pointer of the given kind (CAP_K_*), payload / size: the record's payload, for snapshots inside it
typedef struct {
    int (*addr)(void *ctx, uint64_t *field, uint64_t len, int writable);
    int (*obj)(void *ctx, int kind, uint64_t *field, uint8_t *payload, uint32_t size);
} cap_ops;
// Walks one record (op, payload of size - 8 bytes); 0 = an op the walk does not know (nvn_queue.inc ends the app there and names it)
int cap_rec_fields(uint32_t op, uint8_t *payload, uint32_t size, const cap_ops *ops, void *ctx);
