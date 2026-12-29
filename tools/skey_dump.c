// tools/skey_dump.c: pipeline rows (R<TAB>hex, on stdin) as readable columns. cc -I engine/dm/gfx/nvn/include -I engine/dm/gfx/nvn -o skey_dump tools/skey_dump.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { char key[24]; int stage; } NvShader;
#include "nvn_pso_skey.h"
int main(void) {   // ends with 1 when a row could not be read: then the output is not whole
    int bad = 0; static char line[1 << 16]; printf("vs\tfs\tmerged\tfz\tcfmt\tdfmt\tsfmt\tsamples\tblend_en\tchmask\ta2c\tblend\tattr\tstream\tatest\tlogic\tborder\tsb\tero\tpmo\tsparse\tbias\n");
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0; if (strncmp(line, "R\t", 2)) continue; pso_skey s; if (pso_skey_parse(line + 2, &s)) { fprintf(stderr, "bad row\n"); bad = 1; continue; }
        printf("%.24s\t%.24s\t%d\t%d:%d:%x\t", s.vs, s.fs, s.merged, s.fz, s.fz_desc.kind, s.fz_desc.fbmask);
        for (int i = 0; i < 8; i++) if (s.k.cfmt[i]) printf("%d:%u ", i, s.k.cfmt[i]);
        printf("\t%u\t%u\t%u\t%x\t%x\t%u\t", s.k.dfmt, s.k.sfmt, s.k.samples, s.k.blend_en, s.k.chmask, s.k.a2c);
        for (int i = 0; i < 8; i++) if (s.k.blend_en >> i & 1) { const uint8_t *b = (const uint8_t *)&s.k.blend[i]; for (size_t j = 0; j < sizeof(blend_st); j++) printf("%02x", b[j]); printf(" "); }
        printf("\t"); for (int a = 0; a < 32; a++) { va_st v = pso_key_attr(&s.k, a); uint32_t u; memcpy(&u, &v, 4); if (u) printf("%d:%08x ", a, u); }
        printf("\t"); for (int a = 0; a < 16; a++) { uint64_t u = 0; memcpy(&u, &s.k.stream[a], sizeof s.k.stream[a]); if (u) printf("%d:%llx ", a, (unsigned long long)u); }
        printf("\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", s.k.atest, s.k.logic, s.k.border, s.k.sb_checked, s.k.early_read_only, s.k.pool_mark_off, s.k.sparse, s.k.bias_clamp);
    }
    return bad;
}
