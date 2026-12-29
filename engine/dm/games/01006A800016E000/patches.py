# Super Smash Bros. Ultimate (01006A800016E000): the rewriter's patches of this game's own builds.
#
# The nu:: engine allocator reserves 62 GB of address space with nn::os::AllocateAddressRegion(0xf80000000) and hands it out in 64 KB units:
# first [0, 0xf7f20) units from the region's start, and the top 14 MB (region + 0xf7f200000) as the pool of its range nodes, committed 64 KB at a time up to the region's end.
# The Switch's 64 GB alias region holds it; an iPhone's single 6 GB reservation cannot and aborts on startup. Booted on Mac with a 64 GB alias region, the game commits from the
# region's start upward (1.73 GB contiguous at the title) and the node pool's first 64 KB at the top, so cutting the region to 4 GB (matching the 3.2 GB app pool bound) and every
# constant derived from its size (node pool at 4 GB - 14 MB = 0xff200000, first free range 0xff20 units, bound checks at 0x100000000) preserves behavior on both hosts.
# Only an iPhone needs it: the cuts are marked for a small alias region (ALIAS_CUTS below, alias_only here), and a Mac, whose alias region is the Switch's 64 GB, puts the game's own 62 GB back
# (loader.c undo_alias_cuts as it loads; for a signed program with the code inside, before it is linked).
import struct

from nso_match import MatchError


def _locate_nu_allocator_region(module):
    """Locate the nu:: allocator initializer and three bound-check functions structurally."""
    img = module.image
    aar_callers = module.callers('_ZN2nn2os21AllocateAddressRegionEPmm')
    amp_callers = module.callers('_ZN2nn2os19AllocateMemoryPagesEmm')

    init_cands = []
    for s in sorted(aar_callers):
        if s not in amp_callers:
            continue
        e = module.functions[s]
        for off in aar_callers[s]:
            if off >= 4 and struct.unpack_from('<I', img, s + off - 4)[0] == 0xb26113e1:
                init_cands.append(s)
                break
    if len(init_cands) != 1:
        raise MatchError(f'expected 1 nu:: AllocateAddressRegion initializer, found {len(init_cands)}')
    init = init_cands[0]
    init_end = module.functions[init]

    # Collect and verify the 8 constants inside the initializer.
    init_cuts = []
    size62_hits, top_lo_hits, top_hi_hits, start_lo_hits, start_hi_hits, free_lo_hits, free_hi_hits = ([] for _ in range(7))
    for p in range(init, init_end, 4):
        w = struct.unpack_from('<I', img, p)[0]
        r = w & 31
        hx = w.to_bytes(4, 'little').hex()
        if (w & 0xffffffe0) == 0xb26113e0:
            size62_hits.append((p - init, hx, (0xd2c00020 | r).to_bytes(4, 'little').hex(),
                                'AllocateAddressRegion/bound size 62 GB → 4 GB'))
        elif (w & 0xffffffe0) == 0xb27c7fe0:
            top_lo_hits.append((p - init, hx, (0xd29ffe00 | r).to_bytes(4, 'little').hex(),
                                'node pool top check low part → 0xfff0', r))
        elif (w & 0xffffffe0) == 0xf2afe400:
            top_hi_hits.append((p - init, hx, (0xf2bfe400 | r).to_bytes(4, 'little').hex(),
                                'node pool top check high part → 0xff20fff0', r))
        elif (w & 0xffffffe0) == 0xd2afe400:
            start_lo_hits.append((p - init, hx, (0xd2bfe400 | r).to_bytes(4, 'little').hex(),
                                  'node pool start low part → 0xff200000', r))
        elif (w & 0xffffffe0) == 0xf2c001e0:
            start_hi_hits.append((p - init, hx, (0xf2c00000 | r).to_bytes(4, 'little').hex(),
                                  'node pool start high part → 4 GB - 14 MB', r))
        elif (w & 0xffffffe0) == 0x528fe400:
            free_lo_hits.append((p - init, hx, (0x529fe400 | r).to_bytes(4, 'little').hex(),
                                 'first free range in 64 KB units → 0xff20', r))
        elif (w & 0xffffffe0) == 0x72a001e0:
            free_hi_hits.append((p - init, hx, (0x72a00000 | r).to_bytes(4, 'little').hex(),
                                 'first free range high part → 0xff20 units', r))
    if (len(size62_hits) != 2 or len(top_lo_hits) != 1 or len(top_hi_hits) != 1
            or len(start_lo_hits) != 1 or len(start_hi_hits) != 1
            or len(free_lo_hits) != 1 or len(free_hi_hits) != 1):
        raise MatchError('nu:: allocator initializer constant signature mismatch')
    if top_lo_hits[0][4] != top_hi_hits[0][4] or start_lo_hits[0][4] != start_hi_hits[0][4] or free_lo_hits[0][4] != free_hi_hits[0][4]:
        raise MatchError('nu:: allocator initializer paired mov/movk registers disagree')
    init_cuts = sorted(size62_hits + [x[:4] for x in top_lo_hits + top_hi_hits + start_lo_hits + start_hi_hits + free_lo_hits + free_hi_hits])

    # Three companion functions calling AllocateMemoryPages enforce the 62 GB region upper bound.
    companions = []
    for s in sorted(amp_callers):
        if s == init:
            continue
        e = module.functions[s]
        hits = []
        for p in range(s, e, 4):
            w = struct.unpack_from('<I', img, p)[0]
            if (w & 0xffffffe0) == 0xb26113e0:
                r = w & 31
                hits.append((p - s, w.to_bytes(4, 'little').hex(), (0xd2c00020 | r).to_bytes(4, 'little').hex(),
                             'node pool bound: region end 62 GB → 4 GB'))
        if hits:
            if len(hits) != 1:
                raise MatchError(f'nu:: bound function {s:#x} has {len(hits)} 62 GB bounds (expected 1)')
            companions.append((s, hits))
    if len(companions) != 3:
        raise MatchError(f'expected 3 nu:: region-end bound functions, found {len(companions)}')
    return sorted([(init, init_cuts)] + companions)


region = 'engine region 62 GB → 4 GB (11 instructions in four functions)'
MATCH_CUTS = {'main': [{'name': region, 'locate': _locate_nu_allocator_region, 'alias_only': True}]}

# How general each patch is and could be (dm/tools/docs_patches.py "Binding", listed in docs/agents/game-patches.md): what, its binding now, the loosest it could have (goal),
# purpose, why; blocked or kept: why the gap stays open (cannot close yet, or left open on purpose); checked: what was checked on game files (else a judgement)
BINDING = [
    {'what': region, 'now': 'game', 'goal': 'game', 'purpose': 'address space',
     'checked': '1.0.0 (main fd471eb4…) and 13.0.5 (main 21450c64…) verified offline with full rewrite parity on 13.0.5',
     'why': "structurally located across updates from nn::os::AllocateAddressRegion / AllocateMemoryPages callers; the region and its node pool are the nu:: engine's own"},
]


# ---- 4K: the game draws its 3D scene, its passes and its picture at 3840x2160 instead of 1920x1080 (13.0.5 only) ----
# Where 13.0.5 takes its sizes from, found by MacNativeGames (games/ssbu/runtime/game_patches.c, MIT; their sites are 13.0.2's, 0x9b0 bytes earlier from main+0x35b407c on). Groups:
#   A  the size the scene targets and the three window textures are made at     B  the size a frame is drawn at (docked) and the two floats behind the viewport scale
#   C  the window's crop                                                          D  the screen width's index                    E  the UI's size and object defaults
#   I  the divisors of the game's own viewport scale (screen / 1920, 1080)       J  the UI's own factor (1.0 at 1920, else handheld's 0.6667): width / 1920, and the shaders' width / screen width
#   K  (found here, not in MacNativeGames) Stage Builder: its pointer counts in 1920x1080, but the steps between pointer and stage divide by group B's two floats, so at 4K the pen drew at half the
#      pointer's distance from the top left corner. Each load of a float becomes 0, for which the game's own code there takes 1920 and 1080 (or 960 and 540): pointer -> stage (main+0x3192030), stage ->
#      pointer (main+0x3192600), the view's lower right corner given to the first (main+0x31ca9b8) and the editor's own half sizes (main+0x23be260). All four or none: the editor uses one to undo another.
#      Not touched: main+0x23bbfac, the area in which the editor takes touches (only a limit, now larger than it need be).
# The other targets' and viewports' sizes are data (the render pipeline's records): scaled in memory at the three places that copy a record's size (the gates below, dm/host/hle_smash.c).
# DM_SMASH_4K=0 when rewriting leaves the game at 1920x1080.
import os  # noqa: E402

V1305 = '21450c647b8c5940ed5b68218ea128fd'
W, H = 3840, 2160
OBS_SMASH_REC = 31   # dm/host/dm.h


def _le(word):
    return struct.pack('<I', word).hex()


def _f16(v):   # the upper half of a float whose lower half is 0
    u = struct.unpack('<I', struct.pack('<f', v))[0]
    assert not u & 0xffff
    return u >> 16


def _size_cuts():
    def movz_w(r, v): return 0x52800000 | v << 5 | r
    def movz_x(r, v): return 0xd2800000 | v << 5 | r
    def movk_x32(r, v): return 0xf2c00000 | v << 5 | r
    def movz_w16(r, v): return 0x52a00000 | v << 5 | r
    fw, fh = _f16(W), _f16(H)
    sites = [
        ('A', 0x3743f48, 0xb2190fe8, movz_w(8, W)), ('A', 0x3743f4c, 0x910957e9, 0xb90003e0 | 0x354 // 4 << 10 | 8), ('A', 0x3743f5c, 0xf80ff128, 0xb90003e0 | 0x358 // 4 << 10 | 8),
        ('B', 0x3614ad4, 0xd280f008, movz_x(8, W)), ('B', 0x3614ad8, 0xf2c08708, movk_x32(8, H)), ('B', 0x3614b08, 0x52808717, movz_w(23, H)), ('B', 0x3614b0c, 0xf2c0f016, movk_x32(22, W)),
        ('B', 0x37cb7c4, 0xd280f008, movz_x(8, W)), ('B', 0x37cb7c8, 0xf2c08708, movk_x32(8, H)), ('B', 0x37cb7f8, 0x52808716, movz_w(22, H)), ('B', 0x37cb7fc, 0xf2c0f015, movk_x32(21, W)),
        ('B', 0x3741444, 0x52808715, movz_w(21, H)), ('B', 0x3741448, 0x32190ff6, movz_w(22, W)), ('B', 0x374384c, 0xd280f008, movz_x(8, W)), ('B', 0x3743860, 0xf2c08708, movk_x32(8, H)),
        ('B', 0x37438d4, 0x52a89e09, movz_w16(9, fw)), ('B', 0x37438e0, 0x52a890ea, movz_w16(10, fh)),
        ('C', 0x374795c, 0x32190fe9, movz_w(9, W)), ('C', 0x3747968, 0x52808709, movz_w(9, H)),
        ('D', 0x363c5c4, 0x711e011f, 0x7100001f | W << 10 | 8 << 5),
        ('E', 0x378e8a8, 0x32190fe8, movz_w(8, W)), ('E', 0x378e8bc, 0x52808708, movz_w(8, H)), ('E', 0x36e4cd8, 0x32190fe8, movz_w(8, W)), ('E', 0x36e4cdc, 0x52808709, movz_w(9, H)),
        ('E', 0x35b407c, 0xd280f00b, movz_x(11, W)), ('E', 0x35b4080, 0xf2c0870b, movk_x32(11, H)),
        ('I', 0x3611f60, 0x9000730a, movz_w16(10, fw)), ('I', 0x3611f68, 0xbd4d5941, 0x1e270141), ('I', 0x3611f6c, 0x9000730a, movz_w16(10, fh)), ('I', 0x3611f74, 0xbd48ad41, 0x1e270141),
    ]
    def zero_s(r): return 0x1e2703e0 | r   # fmov s<r>, wzr
    sites += [('K', off, old, zero_s(old & 31)) for off, old in [
        (0x3192054, 0xbd401d01), (0x3192070, 0xbd402103), (0x31928f0, 0xbd401d00), (0x3192910, 0xbd402121),   # ldr s1, [x8, #0x1c]; ldr s3, [x8, #0x20]; ldr s0, [x8, #0x1c]; ldr s1, [x9, #0x20]
        (0x31ca9c0, 0xbd402121), (0x31ca9c8, 0xbd401d00), (0x23be264, 0xbd401d00), (0x23be290, 0xbd402101)]]   # ldr s1, [x9, #0x20]; ldr s0, [x8, #0x1c]; ldr s0, [x8, #0x1c]; ldr s1, [x8, #0x20]
    ui = [
        (0x378ed28, [0x1e2e1001, 0x711e017f, 0x1a9f17eb, 0x2a0b014a, 0x7200015f, 0xd000670a, 0xbd4ed140],
                    [0x1e220160, 0x52a89e0b, 0x1e270161, 0x1e211800, 0x1e2e1001, 0x7200015f, 0xd503201f]),   # width / 1920.0f
        (0x1534e18, [0xb00179eb, 0xbd4ed160, 0x711e015f, 0xd00179ea, 0xbd4d5944, 0xd00179ea, 0x1e2e1001, 0xbd48ad45, 0x1a9f17ea],
                    [0x1e220140, 0x52a0000b | fw << 5, 0x1e270163, 0xd00179ea, 0xbd4d5944, 0x1e231800, 0x1e2e1001, 0xbd48ad45, 0x2a1f03ea]),   # width / the new width
        (0x153c348, [0xb00179ab, 0xbd4ed160, 0x711e015f, 0xd00179aa, 0xbd4d5944, 0xd00179aa, 0x1e2e1001, 0xbd48ad45, 0x1a9f17ea],
                    [0x1e220140, 0x52a0000b | fw << 5, 0x1e270163, 0xd00179aa, 0xbd4d5944, 0x1e231800, 0x1e2e1001, 0xbd48ad45, 0x2a1f03ea]),
    ]
    sites += [('J', off + 4 * i, a, b) for off, old, new in ui for i, (a, b) in enumerate(zip(old, new)) if a != b]
    at = lambda off: off + 0x9b0 if off >= 0x35b407c else off   # noqa: E731
    return [(at(off), _le(old), _le(new), f'4K, group {g}') for g, off, old, new in sites]


# The engine region's 11 cuts again, as MATCH_CUTS finds them on this build: a build with registered cuts gets those alone
_REGION_CUTS = [
    (0x37c9a5c, 'e11361b2', '2100c0d2'), (0x37c9a6c, 'e97f7cb2', '09fe9fd2'), (0x37c9a70, '0be4afd2', '0be4bfd2'), (0x37c9a74, '09e4aff2', '09e4bff2'), (0x37c9a78, 'eb01c0f2', '0b00c0f2'),
    (0x37c9a9c, 'e91361b2', '2900c0d2'), (0x37c9b98, '01e48f52', '01e49f52'), (0x37c9b9c, 'e101a072', '0100a072'), (0x37c9c50, 'e91361b2', '2900c0d2'), (0x37ca3cc, 'e81361b2', '2800c0d2'),
    (0x37caf68, 'e91361b2', '2900c0d2')]
CUTS, OBS = {}, {}
if os.environ.get('DM_SMASH_4K', '1') != '0':
    CUTS = {V1305: [(o, a, b, region) for o, a, b in _REGION_CUTS] + _size_cuts()}
    # ldr wS, [record, #8]: the first of the four instructions that copy a record's width and height; the callback scales the record itself, once, before it is read
    OBS = {V1305: [(0x3821ee0 + 0x9b0, OBS_SMASH_REC | 22 << 8, 'b9400ac9', 'render pipeline record (x22): 4K'), (0x3822010 + 0x9b0, OBS_SMASH_REC | 19 << 8, 'b9400a68', 'render pipeline record (x19): 4K'),
                   (0x38220d0 + 0x9b0, OBS_SMASH_REC | 19 << 8, 'b9400a69', 'render pipeline record (x19): 4K')]}
# DM_SWEEP_HOOK=1 when rewriting (a test app outside the one that is played, tools/make_sweep.sh outside this tree): one more gate, where the game makes a player's record of the match about to
# start, for DM_FIGHT_FIGHTERS and DM_FIGHT_LIST. mov x20, x0: x0 the player as the screens left it, x1 its number, x3 the record, x30 who asked. A player built without the hook refuses such code
OBS_SMASH_PLAYER = 32   # dm/host/dm.h
if os.environ.get('DM_SWEEP_HOOK') == '1':
    OBS[V1305] = OBS.get(V1305, []) + [(0x17880e8, OBS_SMASH_PLAYER, 'aa0003f4', 'a player of the match about to start (x0): the sweep')]
    CUTS.setdefault(V1305, [(o, a, b, region) for o, a, b in _REGION_CUTS])
# All 11 or none: they are one patch, and wherever a build's cuts are registered above these are among them
ALIAS_CUTS = {build: [o for o, _, _ in _REGION_CUTS] for build in CUTS}
BINDING += [
    {'what': '4K, group ' + g, 'now': 'build', 'goal': 'build', 'purpose': 'resolution', 'why': 'sizes in the code of 13.0.5', 'kept': 'one build is played here'} for g in 'ABCDEIJK']
