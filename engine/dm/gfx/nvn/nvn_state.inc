// DM_STATE=<file>: what the game computed, frame by frame, for comparing two runs of the same presses (tools/same_fight.py). One line a frame:
// frame, draws, dispatches, skeletons, a sum over the skeletons' bones, a sum over every uniform buffer read by a draw, and for each of the largest skeletons
// {bytes:hash:x:y:z of its first bone away from the origin}. The sums do not depend on the order of draws. It reads the submit-time snapshots as the game wrote them, never the in-between ones, so it says
// the same whether a frame is drawn once or twice.
// Included by nvn_mtl.m after nvn_inbetween.inc, whose helpers it uses.
enum { NS_SKEL = 8 };
static struct { FILE *f; int on; p_bind_buf ubo[IB_STAGES][IB_SLOTS]; uint16_t dirty[IB_STAGES]; uint32_t draws, disp, nskel; uint64_t skel, all;
                struct { uint32_t len; uint64_t h; float t[3]; } s[NS_SKEL]; } NS = {.on = -1};
int nvn_state_on(void) {
    if (NS.on < 0) { const char *e = getenv("DM_STATE"); NS.f = e && *e ? fopen(e, "w") : NULL; NS.on = NS.f != NULL; if (NS.on) MLOG("DM_STATE: what the game computed goes to %s, frame by frame", e); }
    return NS.on;
}
static void ns_note(mtl_ubq *t, int only) {
    for (int st = 0; st < IB_STAGES; st++) {
        if (only >= 0 ? st != only : st == 5) continue;
        for (uint32_t m = NS.dirty[st]; m; m &= m - 1) {
            int sl = __builtin_ctz(m); const p_bind_buf *u = &NS.ubo[st][sl]; ubq_slot *q = u->addr && t ? ibq_slot(t, u->addr) : NULL; if (!q) continue;
            uint32_t len = q->len & ~15u; uint64_t h = ib_mix(ib_hash(q->cpu, len), (uint64_t)(st << 8 | sl)); NS.all += h;
            if (st != 5 || sl != 1) continue;
            NS.skel += h; NS.nskel++; int at = 0; while (at < NS_SKEL && (NS.s[at].len > len || (NS.s[at].len == len && NS.s[at].h > h))) at++;
            if (at == NS_SKEL) continue;
            memmove(&NS.s[at + 1], &NS.s[at], (size_t)(NS_SKEL - 1 - at) * sizeof NS.s[0]); NS.s[at].len = len; NS.s[at].h = h;
            const float *f = (const float *)(void *)q->cpu; uint32_t b = 0; while (b + 96 <= len && f[b / 4 + 3] == 0 && f[b / 4 + 7] == 0 && f[b / 4 + 11] == 0) b += 48;   // the first bone that is not at the origin
            for (int i = 0; i < 3; i++) NS.s[at].t[i] = len >= 48 ? f[b / 4 + (uint32_t)i * 4 + 3] : 0;
        }
        NS.dirty[st] = 0;
    }
}
void nvn_state_note(const uint8_t *p, mtl_ubq *t) {
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h); const void *a = p + 8;
        if (h.op == OP_END) break;
        if (h.op == OP_BIND_UBO || h.op == OP_BIND_UBO_SMALL) { p_bind_buf tmp; const p_bind_buf *b = bind_buf_rec(h.op, a, &tmp);
            if ((unsigned)b->stage < IB_STAGES && (unsigned)b->index < IB_SLOTS) { NS.ubo[b->stage][b->index] = *b; NS.dirty[b->stage] |= (uint16_t)(1u << b->index); } }
        else if (h.op == OP_DRAW || h.op == OP_DRAW_IDX) { NS.draws++; ns_note(t, -1); }
        else if (h.op == OP_DISPATCH) { NS.disp++; ns_note(t, 5); }
        p += h.size;
    }
}
void nvn_state_frame(uint64_t frame) {
    fprintf(NS.f, "%llu\t0\t%u\t%u\t%u\t%016llx\t%016llx", (unsigned long long)frame, NS.draws, NS.disp, NS.nskel, (unsigned long long)NS.skel, (unsigned long long)NS.all);
    for (int i = 0; i < NS_SKEL && NS.s[i].len; i++) fprintf(NS.f, "\t%u:%08x:%.4f:%.4f:%.4f", NS.s[i].len, (uint32_t)NS.s[i].h, (double)NS.s[i].t[0], (double)NS.s[i].t[1], (double)NS.s[i].t[2]);
    fputc('\n', NS.f); if (!(frame % 15)) fflush(NS.f);
    NS.draws = NS.disp = NS.nskel = 0; NS.skel = NS.all = 0; memset(NS.s, 0, sizeof NS.s);
}
