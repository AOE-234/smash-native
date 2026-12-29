// The player's own small pipelines (clears, copies, format conversions, the present), finished when the app is built like the game's: DM_HOST_PSO=<file> is a Metal binary archive that
// holds them for this GPU, and with DM_PSO_FINAL=1 they come from it or not at all (MTLPipelineOptionFailOnBinaryArchiveMiss). DM_HOST_PSO_OUT=<file> makes that file: every one a run asks
// for goes into it, along with what DM_HOST_PSO already holds. Included by nvn_mtl.m before dev_cps
extern int g_final; static int final_on(void);   // nvn_final.inc
static id<MTLBinaryArchive> g_hp_in, g_hp_out; static NSURL *g_hp_out_url; static int g_hp_new; static os_unfair_lock g_hp_lock = OS_UNFAIR_LOCK_INIT;
static _Atomic int g_hp_hit, g_hp_miss;
static void hp_open(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        final_on();   // reads DM_PSO_FINAL into g_final, and its line in the log says so
        const char *in = getenv("DM_HOST_PSO"), *out = getenv("DM_HOST_PSO_OUT"); NSError *e = nil;
        if (in && *in) { MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; d.url = [NSURL fileURLWithPath:@(in)]; g_hp_in = [g_dev newBinaryArchiveWithDescriptor:d error:&e];
            if (!g_hp_in) MLOG("[RED] the player's own pipelines: %s does not open (%s)", in, e.localizedDescription.UTF8String); }
        if (out && *out) { MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new]; g_hp_out_url = [NSURL fileURLWithPath:@(out)];
            if (!access(out, R_OK)) d.url = g_hp_out_url; g_hp_out = [g_dev newBinaryArchiveWithDescriptor:d error:&e]; if (!g_hp_out) MLOG("[RED] the player's own pipelines: no archive to fill (%s)", e.localizedDescription.UTF8String); }
    });
}
static int g_hp_many;
static void hp_write(const char *what) {   // Metal's archiver now and then fails while another process uses it: again, then
    NSError *we = nil; for (int i = 0; i < 5; i++) { we = nil; if ([g_hp_out serializeToURL:g_hp_out_url error:&we]) { MLOG("the player's own pipelines: %s kept (%d in this run)", what, g_hp_new); return; } usleep(200000); }
    MLOG("[RED] the player's own pipelines: not written: %s", we.localizedDescription.UTF8String);
}
static void hp_keep(BOOL ok, NSError *e, const char *what) {
    if (!ok) { MLOG("[RED] the player's own pipelines: %s was not kept (%s)", what, e.localizedDescription.UTF8String); return; }
    g_hp_new++; if (g_hp_many) return;   // hp_all writes them all at once
    hp_write(what);
}
// done: the answer stands (*ps, also nil); otherwise the caller builds it as before
static int hp_cps(id<MTLFunction> f, id<MTLComputePipelineState> __strong *ps, NSError **e) {
    hp_open(); MTLComputePipelineDescriptor *d = [MTLComputePipelineDescriptor new]; d.computeFunction = f;
    if (g_hp_in) { d.binaryArchives = @[g_hp_in]; NSError *ae = nil; *ps = [g_dev newComputePipelineStateWithDescriptor:d options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&ae];
        if (*ps) { g_hp_hit++; return 1; } }
    if (g_hp_out) { d.binaryArchives = nil; NSError *ae = nil; os_unfair_lock_lock(&g_hp_lock); BOOL ok = [g_hp_out addComputePipelineFunctionsWithDescriptor:d error:&ae]; hp_keep(ok, ae, f.name.UTF8String); os_unfair_lock_unlock(&g_hp_lock); return 0; }
    if (g_final > 0) { g_hp_miss++; MLOG("[RED] not among the player's finished pipelines: %s", f.name.UTF8String); if (e) *e = [NSError errorWithDomain:@"nxnative.NVN.Pipeline" code:4 userInfo:@{NSLocalizedDescriptionKey: @"not among the player's finished pipelines"}]; return 1; }
    return 0;
}
static int hp_rps(MTLRenderPipelineDescriptor *d0, id<MTLRenderPipelineState> __strong *ps, NSError **e) {
    hp_open(); MTLRenderPipelineDescriptor *d = [d0 copy]; NSString *what = [NSString stringWithFormat:@"%@ + %@ (%lu)", d.vertexFunction.name, d.fragmentFunction.name ?: @"-", (unsigned long)d.colorAttachments[0].pixelFormat];
    if (g_hp_in) { d.binaryArchives = @[g_hp_in]; NSError *ae = nil; *ps = [g_dev newRenderPipelineStateWithDescriptor:d options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&ae];
        if (*ps) { g_hp_hit++; return 1; } }
    if (g_hp_out) { d.binaryArchives = nil; NSError *ae = nil; os_unfair_lock_lock(&g_hp_lock); BOOL ok = [g_hp_out addRenderPipelineFunctionsWithDescriptor:d error:&ae]; hp_keep(ok, ae, what.UTF8String); os_unfair_lock_unlock(&g_hp_lock); return 0; }
    if (g_final > 0) { g_hp_miss++; MLOG("[RED] not among the player's finished pipelines: %s", what.UTF8String); if (e) *e = [NSError errorWithDomain:@"nxnative.NVN.Pipeline" code:4 userInfo:@{NSLocalizedDescriptionKey: @"not among the player's finished pipelines"}]; return 1; }
    return 0;
}
// DM_HOST_PSO_ALL=1 (with DM_HOST_PSO_OUT, when the app is built): not only what a run happens to use but every one the player can ask for here: all its kernels, a clear of every attachment of every
// kind of pass the game's pipelines draw in, the copies and the present for every colour format. hp_note collects the kinds of passes from the pipelines taken at launch
typedef struct { uint32_t c[8], d, s; } hp_pass;
static hp_pass g_hp_pass[512]; static int g_hp_npass; static os_unfair_lock g_hp_pass_lock = OS_UNFAIR_LOCK_INIT;
static int hp_all_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_HOST_PSO_ALL"); on = e && !strcmp(e, "1"); } return on; }
static void hp_note(MTLRenderPipelineDescriptor *d) {
    hp_pass p; memset(&p, 0, sizeof p); for (int i = 0; i < 8; i++) p.c[i] = (uint32_t)d.colorAttachments[i].pixelFormat; p.d = (uint32_t)d.depthAttachmentPixelFormat; p.s = (uint32_t)d.stencilAttachmentPixelFormat;
    os_unfair_lock_lock(&g_hp_pass_lock); int i = 0; while (i < g_hp_npass && memcmp(&g_hp_pass[i], &p, sizeof p)) i++; if (i == g_hp_npass && i < 512) g_hp_pass[g_hp_npass++] = p; os_unfair_lock_unlock(&g_hp_pass_lock);
}
