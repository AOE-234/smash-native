// The bytes of a pipeline key, held in place at compile time (included by nvn_mtl.m, so by every host build, and by tests/t_pso_skey.m). A finished pipeline is looked up by these very bytes
// (nvn_pso_skey.h pso_skey_hex, the prewarm rows, the archives made from them): a field that moves, grows or goes makes every row and archive made before it miss without a word.
// If one of these fails, undo the change to the struct; new numbers here are only right together with new rows and new archives.
// Not seen here: a field put into pso_skey's two bytes of padding (86 and 87), which pso_skey_parse refuses unless 0, and the order of the bit-fields in blend_st and va_st (t_pso_skey.m).
#pragma once
#include <stddef.h>
#include "nvn_pso_skey.h"

#define PSO_TYPE(t, size, align) _Static_assert(sizeof(t) == (size) && _Alignof(t) == (align), "pipeline key layout: " #t " is no longer " #size " bytes aligned to " #align)
#define PSO_FIELD(t, f, at, size) _Static_assert(offsetof(t, f) == (at) && sizeof(((t *)0)->f) == (size), "pipeline key layout: " #t "." #f " is no longer " #size " bytes at " #at)
PSO_TYPE(void *, 8, 8);
PSO_TYPE(blend_st, 8, 8);
PSO_TYPE(va_st, 4, 4);
PSO_TYPE(vs_st, 8, 4);
PSO_TYPE(pso_fz_desc, 34, 1);
PSO_TYPE(pso_key, 424, 8);
PSO_TYPE(pso_skey, 512, 8);
PSO_FIELD(vs_st, stride, 0, 4);
PSO_FIELD(vs_st, divisor, 4, 4);
PSO_FIELD(pso_fz_desc, kind, 0, 1);
PSO_FIELD(pso_fz_desc, fbmask, 1, 1);
PSO_FIELD(pso_fz_desc, fx, 2, 32);
PSO_FIELD(pso_key, vs, 0, 8);
PSO_FIELD(pso_key, fs, 8, 8);
PSO_FIELD(pso_key, cfmt, 16, 32);
PSO_FIELD(pso_key, dfmt, 48, 4);
PSO_FIELD(pso_key, sfmt, 52, 4);
PSO_FIELD(pso_key, samples, 56, 4);
PSO_FIELD(pso_key, blend_en, 60, 4);
PSO_FIELD(pso_key, chmask, 64, 4);
PSO_FIELD(pso_key, a2c, 68, 4);
PSO_FIELD(pso_key, blend, 72, 64);
PSO_FIELD(pso_key, attr, 136, 64);
PSO_FIELD(pso_key, stream, 200, 128);
PSO_FIELD(pso_key, lmap, 328, 8);
PSO_FIELD(pso_key, fsfn, 336, 8);
PSO_FIELD(pso_key, atest, 344, 4);
PSO_FIELD(pso_key, logic, 348, 4);
PSO_FIELD(pso_key, attr_hi, 352, 64);
PSO_FIELD(pso_key, border, 416, 1);
PSO_FIELD(pso_key, sb_checked, 417, 1);
PSO_FIELD(pso_key, pso_pad, 418, 2);
PSO_FIELD(pso_key, early_read_only, 420, 1);
PSO_FIELD(pso_key, pool_mark_off, 421, 1);
PSO_FIELD(pso_key, sparse, 422, 1);
PSO_FIELD(pso_key, bias_clamp, 423, 1);
PSO_FIELD(pso_skey, vs, 0, 24);
PSO_FIELD(pso_skey, fs, 24, 24);
PSO_FIELD(pso_skey, vs_stage, 48, 1);
PSO_FIELD(pso_skey, fs_stage, 49, 1);
PSO_FIELD(pso_skey, merged, 50, 1);
PSO_FIELD(pso_skey, fz, 51, 1);
PSO_FIELD(pso_skey, fz_desc, 52, 34);
PSO_FIELD(pso_skey, k, 88, 424);
#undef PSO_TYPE
#undef PSO_FIELD
