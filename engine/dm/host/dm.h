// Common header of the native Switch host (multi-module).
#pragma once
#include <pthread.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>
#include <unistd.h>
#include "game_profile.h"   // constants of the current game profile (generated from dm/games/<id>/game.tsv, chosen by the Makefile's GAME)

// Explicit host work does not occupy a guest core (Metal submission, or a blocked native codec lock). A contended host mutex must count as blocked: a signal's same-core handoff
// can otherwise wait forever for a peer that needs the signaller's native lock. Uncontended locks retain guest ordering; the counter nests inside existing host work.
extern __thread _Atomic int dm_host_work;
static inline int dm_host_mutex_lock(pthread_mutex_t *mutex) {
    int r = pthread_mutex_trylock(mutex);
    if (r != EBUSY) return r;
    dm_host_work++;
    r = pthread_mutex_lock(mutex);
    dm_host_work--;
    return r;
}
// Joining a native helper releases the guest core while that helper finishes; preserve any enclosing host-work scope.
static inline int dm_host_thread_join(pthread_t thread, void **result) {
    dm_host_work++;
    int r = pthread_join(thread, result);
    dm_host_work--;
    return r;
}

// One log line: the message and its newline under one stream lock (written apart, another thread's line could land between them and two messages share a log line).
// The host's dm_log (hle_bigstack.c) writes it on the thread's big host stack when the caller is on a guest stack: formatting one line takes about 2.7 KB of stack, and a take-over
// runs on the stack of the game thread that calls it, which can have less left (memory.md, Log lines on small guest stacks). The definition here is a weak one that writes on the
// caller's stack, for the programs that do not link hle_bigstack.c (unit tests, whose stacks are host stacks); the host's replaces it at link time
__attribute__((format(printf, 1, 2))) void dm_log(const char *fmt, ...);
#ifndef DM_LOG_IMPL
#include <stdarg.h>
__attribute__((weak)) void dm_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    flockfile(stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr); funlockfile(stderr);
    va_end(ap);
}
#endif
#define LOG(...) dm_log("[dm] " __VA_ARGS__)
#define die(...) do { LOG("FATAL " __VA_ARGS__); abort(); } while (0)

#define DM_SWITCH_ALIAS  UINT64_C(0x1000000000)   // a Switch's alias region: 64 GB
#define DM_SWITCH2_ALIAS UINT64_C(0x2000000000)   // a Switch 2's alias region on Mac: 128 GB (holds two 60 GB reservations, e.g. Xenoblade Chronicles 2 Switch 2 Edition)
#define DM_SWITCH_STACK  UINT64_C(0x80000000)     // a Switch's stack region: 2 GB
// The baseline alias region this run gets: on the Mac, at least the console's alias region (64 GB for Switch 1, 128 GB for Switch 2 when ounce is set);
// on an iPhone, the profile's mem_alias (which mem_init_once may probe-expand for virtual-address-memory profiles when DM_ALIAS_SIZE is unset and large VA is available); or DM_ALIAS_SIZE when set.
// Shared by mem_init_once (hle_svc.c, with ounce = dm_sdk_ounce() after sdk loads) and the Mac loader's undo_alias_cuts (loader.c, which runs before sdk loads and compares against DM_SWITCH_ALIAS).
static inline size_t dm_alias_size_for(int ounce) {
    size_t pg = (size_t)getpagesize();
#if TARGET_OS_IPHONE
    (void)ounce;
    size_t alias = DM_GAME_MEM_ALIAS;
#else
    size_t floor = ounce ? DM_SWITCH2_ALIAS : DM_SWITCH_ALIAS;
    size_t alias = DM_GAME_MEM_ALIAS > floor ? DM_GAME_MEM_ALIAS : floor;
#endif
    const char *as = getenv("DM_ALIAS_SIZE");
    if (as && *as) {
        alias = (size_t)strtoull(as, NULL, 0);
        if (alias < 0x10000000 || (alias & (pg - 1))) die("DM_ALIAS_SIZE %s: at least 256 MB, in whole host pages", as);
    }
    return alias;
}
static inline size_t dm_alias_size(void) { return dm_alias_size_for(0); }
// The baseline stack region this run gets: on the Mac, at least Horizon's 2 GB stack region;
// on an iPhone, the profile's mem_stack (which mem_init_once may probe-expand to 2 GB when DM_STACK_SIZE is unset and large VA is available); or DM_STACK_SIZE when set.
static inline size_t dm_stack_size(void) {
    size_t pg = (size_t)getpagesize();
#if TARGET_OS_IPHONE
    size_t stack = DM_GAME_MEM_STACK;
#else
    size_t stack = DM_GAME_MEM_STACK > DM_SWITCH_STACK ? DM_GAME_MEM_STACK : DM_SWITCH_STACK;
#endif
    const char *ss = getenv("DM_STACK_SIZE");
    if (ss && *ss) {
        stack = (size_t)strtoull(ss, NULL, 0);
        if (stack < 0x1000000 || (stack & (pg - 1))) die("DM_STACK_SIZE %s: at least 16 MB, in whole host pages", ss);
    }
    return stack;
}

typedef struct { uint32_t st_name; uint8_t st_info, st_other; uint16_t st_shndx; uint64_t st_value, st_size; } Elf64_Sym;
typedef struct { int64_t d_tag; union { uint64_t d_val, d_ptr; } d_un; } Elf64_Dyn;
typedef struct { uint64_t r_offset, r_info; int64_t r_addend; } Elf64_Rela;
#define ELF64_R_SYM(i) ((i) >> 32)
#define ELF64_R_TYPE(i) ((i) & 0xffffffff)
#define ELF32_R_SYM(i) ((i) >> 8)
#define ELF32_R_TYPE(i) ((i) & 0xff)
enum { DT_HASH = 4, DT_INIT = 12, DT_FINI = 13, DT_RELA = 7, DT_RELASZ = 8, DT_REL = 17, DT_RELSZ = 18, DT_JMPREL = 23, DT_PLTRELSZ = 2, DT_SYMTAB = 6, DT_STRTAB = 5,
       DT_INIT_ARRAY = 25, DT_INIT_ARRAYSZ = 27, DT_RELRSZ = 35, DT_RELR = 36 };
enum { R_AARCH64_ABS64 = 257, R_AARCH64_GLOB_DAT = 1025, R_AARCH64_JUMP_SLOT = 1026, R_AARCH64_RELATIVE = 1027 };
enum { R_ARM_ABS32 = 2, R_ARM_GLOB_DAT = 21, R_ARM_JUMP_SLOT = 22, R_ARM_RELATIVE = 23 };
#define ELF64_ST_BIND(i) ((i) >> 4)            // symbol binding: 0 = STB_LOCAL, 2 = STB_WEAK
#define ELF64_ST_VISIBILITY(o) ((o) & 3)       // visibility: 0 = STV_DEFAULT
enum { STB_LOCAL = 0, STB_GLOBAL = 1, STB_WEAK = 2, STV_DEFAULT = 0 };

// Run-time state of one NSO module
typedef struct {
    char name[16];
    const char *dir;           // the folder its rewritten files are in: the module folder
    uint8_t *base;             // Start address of the image (including the patch area) in the host address space
    size_t size;
    size_t guest_size;         // Horizon module span through MOD0's page-aligned bss end, excluding rewriter pages
    uint8_t *span_slot;        // Mac contiguous startup reservation slot (start of pre-base patch area + image); NULL for NRO modules
    size_t span_len;
    uint64_t text_end, ro_off, data_off, key_page_off, key_page_size;   // From the rewriter fixups header
    struct { char name[32]; uint64_t off; } ue_cvar[8];   // Unreal console variables found by their registered names (patch_nso.py, ue_cvar.py; UE_CVAR:<name>): each one's TAutoConsoleVariable
    int n_ue_cvar;
    uint64_t fps_target_ptr;   // target rate at [main + fps_target_ptr] + fps_target_field (fps_target.py); 0 = none
    uint64_t lanoire_render_skip;   // native render-skip flag; the target field then holds L.A. Noire's clock in ticks/s
    uint64_t fps_interval_u8;   // live frame interval byte in main's writable data (fps_target.py); 0 = none
    uint64_t fps_mode_u8;       // live 0/1/2 (30/60/120 fps) mode enum byte in main's writable data (Katana, fps_target.py); 0 = none
    uint64_t fromsoft_flipper_table;   // FromSoftware CSFlipper target frame-time table in main's rodata (fps_target.py); 0 = none
    uint32_t fromsoft_flipper_count;
    uint64_t nlg_limit_ms;     // Next Level Games' 33.333 ms frame-limiter target float in main's rodata (fps_target.py); 0 = none
    uint64_t criterion_mode_off, criterion_step_ptr;   // Criterion's 60 fps mode flag and game step/timer root pointer (fps_target.py); 0 = none
    uint32_t criterion_ticks_off;   // ticks/10 (+0) and ticks (+8) offsets within [criterion_step_ptr]
    uint64_t fps_startup_interval;   // timing-page byte the engine's startup interval read selects; 0 = no stub
    uint64_t fps_cut_mode;     // timing-page byte selecting runtime 60 fps MATCH_CUTS (1 = 60 fps, 0 = original); 0 = none
    uint64_t fps_low_rate_flag; // 1-byte <40 fps mode flag in main's writable data paired with fps_target_ptr (Anvil, fps_target.py); 0 = none
    uint32_t fps_target_field;
    uint8_t fps_target_copies; // consecutive float/int32 copies at fps_target_field (0 or 1 = single copy; 2 = active + backup)
    int fps_target_f32;       // RE Engine MaxFps / Anvil FrameRateTarget is float; earlier fixups name an int32 frame rate
    uint64_t liquid_render_period;   // Liquid Engine's rewritten pre-present wait, a float in milliseconds
    uint64_t cry_maxfps;             // CryEngine sys_MaxFPS int32 CVar in main's writable data (fps_target.py); 0 = none
    uint64_t cry_render_period;      // Saber CryEngine render-thread minimum frame period float in seconds (fps_target.py); 0 = none
    uint64_t monolith_interval; // Monolith's native frame interval, an int32 at main + this (monolith_fps.py); 0 = not found
    struct { uint64_t off; uint8_t len, orig[16], cut[16]; } alias_cut[32];   // iOS-only alias cuts (patch_nso.py ALIAS_CUT rows), undone at load on Mac when alias >= DM_SWITCH_ALIAS
    int n_alias_cut;
    int native_fps_blocked;    // a required timing correction did not match: retain this main's own engine frame limits
    uint64_t ue_fixed_ptr;     // Unreal's GEngine (main's offset of the global) and UEngine::FixedFrameRate in it, a float (patch_nso.py, ue_fixed_rate.py; hle_fpslock.c); 0 = none
    uint32_t ue_fixed_field;
    uint32_t ue_fixed_flag;    // bUseFixedFrameRate in UEngine: byte offset << 8 | bit mask; the rate is written only while it is set
    uint64_t unity_target_fps; // Unity's Application.targetFrameRate, an int32 at main + this (patch_nso.py, unity_fps.py; hle_fpslock.c); 0 = none
    uint32_t unity_nvn_count, unity_nvn_period;   // NVN device vSyncCount and vblank wait in seconds (uint32 and float at main + these offsets)
    int unity_nvn_single_vblank;   // the rewriter verified a separate wait for a fresh vblank even when the duration is zero
    uint64_t unity_qs_ptr;     // Unity's QualitySettings (main's offset of the global pointer); the current level's vSyncCount, an int32, is at
    uint32_t unity_qs_idx, unity_qs_arr, unity_qs_size, unity_qs_vsync;   // [obj + arr] + (int32)[obj + idx] * size + vsync; 0 = none
    uint64_t fps_state_off;    // frame step state page (patch_nso.py FRAME_STEP: Tears of the Kingdom 1.4.3 and Breath of the Wild 1.9.0 main); 0 = none
    uint32_t step_max;         // the largest step the frame step stubs give the game (the fixups table's STEP_MAX, patch_nso.py ctx.step_max); 0 = FSTEP_MAX
    uint32_t render_scale_max; // a render-scale stub's largest scale (the fixups table's RENDER_SCALE, patch_nso.py): DM_RENDER_SCALE is held to it; 0 = no such stub
    int fstep_t120;            // the frame step stub takes its step in ticks of 1/120 s (the FRAME_STEP_120 capability: state +0x38 120, and 40 fps)
    int movie_native_color_keys; // the movie SDK's MediaData uses the native buffer's colour index directly (MOVIE_NATIVE_COLOR_KEYS)
    int64_t patch_off;         // patch area relative to the base; negative = before the base (image too large, see patch_nso.py FAR), and size does not include it
    uint64_t image_size, file_image_len, patch_len;   // only with the patch area before the base: whole image (with bss and key page), length of the image part of the file, patch area length
    uint64_t back_off, back_len;   // a second patch area after the image (patch_nso.py TWO: a text longer than a B reaches), inside size; 0 = none
    char build_id[33];         // First 16 bytes of the NSO build ID (hex); empty for older build outputs
    unsigned key_idx[4];       // key page index of each thread slot (K18, KTLS, KTLR, KGATE)
    const Elf64_Dyn *dyn;
    const Elf64_Sym *symtab;
    const char *strtab;
    unsigned nsym;
    uint32_t *symh; unsigned symh_mask;   // Name hash table of defined symbols (open addressing, stores symbol indices; for a duplicated name only the smallest index is kept = the first hit of a linear scan)
    uint64_t init, init_array, init_arraysz;   // init = DT_INIT (the module's _init: registers the DSO and runs this module's init_array)
    uint64_t fini;             // DT_FINI (nn::ro::UnloadModule calls it)
    // NRO modules (nn::ro, loader.c "NRO modules"): mapped at start like the others, but they take part in symbol lookups only between LoadModule and UnloadModule
    int nro;
    _Atomic int loaded;        // the profile's modules always; NRO activation also synchronizes with borrowed stack backing
    uint8_t sha256[32];        // an NRO's SHA-256 (what the game's NRR registers; LoadModule finds the module by the image it passes)
    uint32_t nro_size;         // an NRO's file size (header +0x18), the bytes the hash covers
    uint8_t *pristine; size_t pristine_len;   // an NRO's initialized data as rewritten; reload restores this and zeroes its bss
    unsigned loads;            // how many times the game loaded it
} module_t;

extern module_t *g_mod;         // allocated once from the NSO list and NRO manifest; module addresses stay stable
extern int g_nmod;
// main's build ID (empty if none): code with fixed addresses in a game's module runs only on the build they were found in
static inline const char *dm_main_build(void) { for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) return g_mod[i].build_id; return ""; }
// Four thread-local slots: K18 = the Switch's x18, KTLS = tpidr_el0, KTLR = tpidrro_el0 (ThreadLocalRegion), KGATE = host gate entry; the actual key numbers are written into the key page by the loader
extern pthread_key_t g_key18, g_keytls, g_keytlr, g_keygate;

void load_modules(const char *dir, const char **names, int n);
const char *dm_module_dir(void);   // the folder load_modules read the modules and the rewriter's tables from
void run_module_inits(void);
module_t *nro_find(const uint8_t sha256[32]);   // the mapped NRO with this hash (loader.c)
int nro_refused(const uint8_t sha256[32]);      // an NRO the pack refused (an online SDK, nro.tsv "refused")
void nro_load(module_t *m);     // relocate an NRO against the loaded modules and bind the earlier modules' imports it defines (the caller runs its init)
#if TARGET_OS_IPHONE
struct mach_header_64;
const struct mach_header_64 *dm_game_image_header(void);   // Mach-O image carrying the game's embedded modules, NROs and JIT section (loader.c; defaults to DM_HOST_IMAGE)
#endif
void nro_unload(module_t *m);   // take an NRO out of the lookups and bind the imports that pointed into it again
int svc_nro_deactivate(module_t *m);   // mark inactive under the memory map lock, refusing while a stack borrows its data
void dm_device_share(const void *p, uint64_t size, int share);   // guest memory a device maps (share 1) or no longer maps (0): Horizon's DeviceShared attribute, which refuses unmapping it (hle_svc.c)
int dm_guest_file_active(void);   // 1 when the guest's memory reservation or giant module bss is file-backed (DM_GUEST_FILE, hle_svc.c)
int dm_guest_file_map_bss(const char *name, void *base, size_t len);   // map sparse guest files over a front-patch module's bss when DM_GUEST_FILE is active (hle_svc.c); 1 if file-backed, 0 if left anonymous
void *module_sym(module_t *m, const char *name);
int dm_sdk_modules(module_t **out, int max);   // modules holding Nintendo's SDK: sdk first, then subsdk0, subsdk1, ... (loader.c)
int dm_sdk_major(void);   // SDK major version from the SDK modules' version string (loader.c); 0 = unknown
int dm_sdk_ounce(void);   // 1 when an SDK module was built for the Switch 2 (its spec string "spec: Ounce", loader.c)
int dm_sdk_nvn1_minor(void);   // the minor version from older NVN's own nvnDeviceGetInteger switch, or -1 if its layout is unrecognized
int dm_sdk_nvn2_item(unsigned item, int *out);   // a constant NVN2's own nvnDeviceGetInteger answers for item, read from the SDK modules (loader.c); 0 when it has none
size_t dm_sdk_swkbd_workbuf_offset(void);   // ShowKeyboardArg.workBuf offset decoded from the SDK's SetInitialText(Utf8), or 0 if unrecognized (loader.c)
#define DM_SDK_OLD(major) ((major) > 0 && (major) <= 10)   // SDK 10 and older: NVN API 53, the shared-font address points at the TTF itself
int dm_game_imports(const char *prefix);   // main or an NRO imports a symbol whose name starts with prefix (loader.c)
void *guest_sym(const char *name);
void *guest_lookup_symbol(const char *name);   // nn::ro global lookup, including forced replacements
void *guest_next_sym(const void *caller, const char *name);
void *guest_module_sym(uintptr_t base, const char *name);
module_t *module_of(const void *p);
// Gate dispatch: rewritten svc / timer reads come in through the common entry, ret_addr = the return point of that gate block, regs points to the saved x0..x30
uint64_t gate_dispatch(uint64_t ret_addr, uint64_t *regs);
// Observation gates (rewriter OBS tables in the profiles' patches.py, applied by patch_nso.py; numbering matches): read-only callbacks, called on a gate hit once attached
// IDs 19 / 20 belonged to the removed movie request-ring workaround. Old rewritten modules may still contain them; without callbacks those gates are harmless passes through.
enum { OBS_UE_MALLOC = 21,                                       // Unreal's FMallocBinned3 constructor call, cut: the object in the register its upper bits name (patch_nso.py); no callback here
       OBS_REGION_ASK = 22, OBS_REGION_GOT = 23, OBS_REGION_FREE = 24,   // the SDK's address regions, gates the rewriter places by symbol in every sdk (patch_nso.py "Address regions", hle_svc.c)
       OBS_STDALLOC_INIT = 25,                                         // StandardAllocator::Initialize's entry, the same way: its callback writes the size (hle_svc.c)
       OBS_UE_REGION = 26,                                             // the store of Unreal's engine region size before nninitStartup reserves it: the register its upper bits name (dm/tools/ue_region.py, hle_svc.c)
       OBS_SNOWDROP_POOLS = 27,                                        // Snowdrop three-pool allocator's 12 GB reservation load (dm/tools/snowdrop_pools.py, hle_svc.c): param packs xs | xb<<5 | (field>>3)<<10
       OBS_SNOWDROP_PAGES = 28,                                        // Snowdrop large allocator's 64 KB page limit (w5) right before init (dm/tools/snowdrop_pools.py, hle_svc.c)
       OBS_MONOLITH_REGION = 29,                                       // Monolith 60 GB allocator wrapper's size load (x0) (dm/tools/monolith_region.py, hle_svc.c): param = static call-site count
       OBS_RE_ENGINE_REGION = 30,                                      // Switch 2 RE Engine virtual allocator (32 GB) and QueryMemoryInfo GPU budget cap (16 GB) loads (dm/tools/re_engine_region.py, hle_svc.c): param = reg | (is_gpu_cap << 5)
       OBS_SMASH_REC = 31,                                             // Super Smash Bros. Ultimate's render pipeline records, scaled to 4K (its profile's patches.py, hle_smash.c): param = the register that holds the record
#ifdef DM_SWEEP_HOOK
       OBS_SMASH_PLAYER = 32,                                          // Super Smash Bros. Ultimate, the sweep's test app only (make SWEEP=1, never the app that is played): a player's record of the match about to be made (hle_smash.c)
       OBS_MAX = 33 };
#else
       OBS_MAX = 32 };
#endif
// A gate number's bits from 8 up are a parameter for its callback (OBS_REGION_GOT: the register that holds the address). Callbacks read the registers; a write to x0–x29 takes
// effect when the gate returns (entry.S restores them from the frame), which OBS_STDALLOC_INIT and OBS_UE_REGION do
void gate_obs_set(int id, void (*fn)(uint64_t *regs, int param));
int gate_obs_present(int id);
uint64_t now_ns(void);
uint64_t guest_ns(void);              // Guest clock (hle_os.c; does not advance while frozen, guest_clock_freeze)
uint64_t guest_ns_at_host_time(uint64_t host_ns);  // Host Mach-absolute ns projected into the current guest clock
int guest_clock_pinned(void);  // the guest clock is frozen or DM_DETCLOCK's: guest_ns_at_host_time maps every host time to one
int guest_clock_frozen(void);  // frozen by guest_clock_freeze_for (background, keyboard, prepare, archive init, applet), not DM_DETCLOCK
int dm_web_shown(void);        // hle_web.c: 1 while a page is over the game, which waits for it
int dm_focus_seen(void);       // hle_oe.c: 1 in focus with no library applet open, 2 out of focus or applet open, 3 background
uint64_t guest_ticks(void);           // The guest's system counter on that clock: 19.2 MHz, or 31.25 MHz for the Switch 2 (hle_os.c)
int dm_detclock_enabled(void);
void guest_clock_freeze(int on);
void dm_movie_active(int active);   // iOS movie decoder recovery waits for activation; Stop / Flush / Finalize cancel the wait
enum { DM_CLOCK_APPLET = 5, DM_CLOCK_MAC_FOCUS = 6 };   // AlwaysSuspend library applet; Mac focus pause
void guest_clock_freeze_for(int reason, int on);   // Freeze by reason (hle_os.c)
void guest_clock_read_wait(void);     // A guest read of the system counter: counts it in dm_clock_reads and waits during suspension or preparation
void guest_applet_wait(void);         // Before returning from a guest SVC or spin-wait gate (AlwaysSuspend applet or Mac focus pause)
extern __thread uint64_t dm_clock_reads;   // the calling thread's guest reads of the system counter (hle_os.c; thr_yield tells clock waits by them)
extern __thread uint64_t dm_clock_ticks[4];   // last four guest_ticks() values returned on this thread (hle_os.c; thr_yield masks live tick registers)
void dm_guest_frame_tick(void);        // Called on every present (NVN, Vulkan, OpenGL): when DM_DETCLOCK is on, advances the guest clock
uint64_t dm_nvn_frame_count(void);
uint64_t dm_nvn_sub_cpu_ns(void);     // Cumulative CPU nanoseconds of submit (excluding present)
void dm_backtrace(uint64_t fp);
void crash_watch_progress(uint32_t tick, const char *stage);
void crash_watch_frame(void);
void crash_dump_now(const char *why);   // Dump state on demand (threads + graphics wait points), without exiting
// Diagnostic switches: read once from environment variables when main starts (getenv takes the libc global environment lock, and on a hot path it would make all guest threads queue up)
extern uint64_t g_t0_ns;   // Host start time (now_ns), used for relative times in the log
extern struct dm_flags { int thr, svc, fs, dbg, imports, bootprof; } g_flag;
void *objmap_get(const void *guest); void objmap_put(const void *guest, void *host); void *objmap_del(const void *guest);
void hle_signal_system_event(void *g);   // hle_thread.c: signal a service-layer SystemEvent (any thread)
void hle_bind_system_event(void *g, int autoclear);   // On a guest thread, bind a guest SystemEvent to a kernel event
void hle_destroy_system_event(void *g);   // On a guest thread, destroy a bound guest SystemEvent through nn::os::DestroySystemEvent
void hle_clear_system_event(void *g);    // hle_thread.c: clear a bound service-layer SystemEvent (any thread)
int hle_signal_bound_system_event(void *g);   // hle_thread.c: signal a service-layer SystemEvent only if it is bound (any thread); 0 when it is not
uint64_t hle_system_event_binding(void *g);   // Opaque lifetime ID of a binding, 0 if unbound; a rebind gets a new ID even if its address and handle are reused
int hle_signal_system_event_binding(uint64_t binding);   // Signal only this binding lifetime (any thread); 0 after its write handle closes
uint32_t hle_new_event(uint32_t *write_end);   // hle_thread.c: a new kernel event's read end (a service's handle copied to its client); its write end in *write_end, none when NULL (never signaled)
typedef struct { const void *bytes; size_t size; } hle_readonly_shmem;
uint32_t hle_new_readonly_shmem(const hle_readonly_shmem *memory);   // immutable, process-lifetime backing; each returned handle closes independently
const hle_readonly_shmem *hle_get_readonly_shmem(uint32_t handle);
typedef struct { uintptr_t address; size_t size; uint32_t owner_perm; } hle_transfer_memory;
uint32_t hle_new_transfer_memory(hle_transfer_memory memory);
int hle_get_transfer_memory(uint32_t handle, hle_transfer_memory *memory);   // snapshot under the kernel handle lock
typedef struct hle_transfer_mapping {
    uintptr_t address;
    size_t size;
    struct hle_transfer_mapping *next;
} hle_transfer_mapping;
// A service owns the in-place mapping independently of the guest's handle. Start with a zeroed record, kept at a stable address until unmapped.
int hle_map_transfer_memory(hle_transfer_mapping *mapping, uint32_t handle, uint64_t size, uint32_t owner_perm);
void hle_unmap_transfer_memory(hle_transfer_mapping *mapping);
uint32_t hle_dup_readable_handle(uint32_t h);   // hle_thread.c: a second read end of a kernel event (the copy a service hands its client), 0 if h is no read end
int hle_signal_event_handle(uint32_t write_end);   // hle_thread.c: signal a host-made kernel event by its write end (any thread); 0 once that end is closed
// Page fault hook / hook before the host writes guest memory (crash.c; used for write-protect dirty page tracking)
void dm_fault_hook_register(int (*fn)(void *addr, int is_write, void *uc));
void dm_guest_write_prep_register(void (*fn)(void *addr, size_t len));
void dm_res_report_register(void (*fn)(uint32_t tick, const char *why));   // Resource count callback (registered by the graphics layer); nothing calls it now
void (*dm_res_report_cb(void))(uint32_t tick, const char *why);   // Get the registered resource count callback (null if not registered)
void dm_guest_write_prepare(void *addr, size_t len);
int dm_guest_as_contains(uintptr_t a);   // hle_svc.c: the address lies in the reserved guest address block
int dm_stack_region_matches(uint64_t start, uint64_t end);   // hle_svc.c: [start, end) is the guest stack region
uint64_t dm_stack_alloc(size_t size, size_t align, size_t align_offset, size_t guard_size);   // hle_svc.c: deterministic placement in the guest stack region (0 when none fits)
void dm_mods_report(void);   // once in main after preload joins (main.c): the mods the run starts with, as "mods:" lines (hle_mods.c)
void dm_guest_heap_range(uint64_t *base, size_t *open_len);   // hle_svc.c: the guest heap's base and opened length (guest addresses), 0 / 0 when none
// Virtual amiibo (hle_sdk16.c): put a raw NTAG215 dump (.bin) on the host's virtual NFC reader, or remove it
int dm_amiibo_scan(const char *path);            // 1 when loaded onto the reader, 0 when the file is not a raw amiibo dump, -1 when another amiibo is currently active
void dm_amiibo_remove(void);                     // Take the amiibo off the reader (signals deactivate if found/mounted)
int dm_amiibo_name(char *out, size_t cap);       // Copy the scanned amiibo's display name into out; 1 when one is on the reader, 0 when none
// Graphics lifecycle (hle_nvn.c): on=1 closes submission and waits up to three seconds for the drain, on=0 requests reopening once the drain completes.
void dm_gfx_suspend(int on);
void dm_fstep_settle(void);   // hle_nvn.c: the window changed size, visibility, screen or fullscreen state, or graphics resumed (nvn_fstep.h settle)
int mtl_link_vrr_120_hz(int hz);   // nvn_mtl.m: in fullscreen the display link paces 60 and 30 fps on its 120 Hz link on a variable-refresh screen at this rate (front_mac.m screen_match_once)
void dm_gfx_quit(int wait_ms);   // hle_nvn.c: the process is ending (the graceful exit): what the pipeline archive has not written yet, written, waiting up to wait_ms
void dm_gfx_quit_begin(void);   // hle_nvn.c: the process is about to end (the graceful exit, oe::ExecuteProgram's hand-over): the pipeline prewarm stops and the archive starts writing what it holds, without waiting
enum { DM_QUIT_ARCH_MS = 10000 };   // what any end of the process the host controls gives the pipeline archive's write (atexit, the graceful exit): a file of 900 bases took 1.8-4 s on Macs
void dm_gfx_enter(void); void dm_gfx_leave(void);   // hle_nvn.c: the gate dm_gfx_suspend closes, for graphics layers other than NVN (dm/gfx/vk)
void dm_gfx_shot_at(long k, const char *path);   // graphics side: screenshot of the k-th frame after the current presented frame (nvn_mtl.m)
uint64_t dm_gfx_capture_next(void (*cb)(void *cgimage, void *ctx), void *ctx);   // graphics side: async screenshot of the next presented frame at the game's cropped presented size (nvn_mtl.m); cb runs once with a CGImageRef or NULL
void dm_gfx_capture_cancel(uint64_t id);         // cancel a pending dm_gfx_capture_next request (0 = any); invokes its callback with NULL if not yet consumed
void dm_host_shutdown_then(const char *why, void (*then)(void *), void *arg);   // The same, then(arg) in place of the last _exit(0) (oe::ExecuteProgram: execve of the next program)
void dm_host_shutdown(const char *why);   // Graceful exit (hle_lifecycle.c): stop background threads and audio, stop the pipeline prewarm, drain graphics, write the pipeline archive, then _exit(0); used by SIGTERM and oe::ExecuteProgram
