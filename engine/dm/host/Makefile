# Game profile (dm/games/<id>/): the host is built for it (make GAME=base game title ID, required: there is no default game). game_profile.h is generated from game.tsv into gen/<id>/; the chain version header dmsh_chain.h (one for every game) lives in dm/gfx/nvn
PYTHON ?= $(or $(DM_PYTHON),python3)
CCACHE ?=
# without GAME only clean passes; anything else (a bare make too, whose default goal is the host) stops and lists the profiles
ifeq ($(strip $(GAME)),)
ifneq ($(filter-out clean,$(or $(MAKECMDGOALS),dmhost)),)
$(error GAME is not set: make GAME=<base game title ID>: $(shell "$(PYTHON)" ../games/game.py list | awk -F'\t' '{printf "%s (%s)  ", $$1, $$3}'))
endif
endif
# A profile outside the repository (DM_GAMES_DIR, e.g. the NSP script's provisional profile) is reached through the symlink gen/<id>/profile: make cannot take paths with spaces.
# DM_GAMES_FIRST=1 (the NSP script's --provisional) takes it even when dm/games has the game
ifneq ($(strip $(GAME)),)
GAME_DIR := $(if $(and $(wildcard ../games/$(GAME)/game.tsv),$(if $(DM_GAMES_FIRST),,1)),../games/$(GAME),$(shell "$(PYTHON)" ../games/game.py link $(GAME) gen/$(GAME)/profile >&2 && echo gen/$(GAME)/profile))
ifeq ($(GAME_DIR),)
$(error no game profile $(GAME) (neither in dm/games nor in DM_GAMES_DIR))
endif
endif
GAME_H = gen/$(GAME)/game_profile.h
include ../mac/min_os.mk
# -O2 as the other native code here (libvpx; the iOS host builds at Xcode Release's -Os). Not -O3 (no measured gain over -O2) and not -flto, which moves
# hle_bigstack.c's inline-assembly entry apart from its return path (SIGBUS in dm_bigstack_enter on Breath of the Wild, PR #556)
CFLAGS=-O2 -g -Wall -Wno-unused-function -mmacosx-version-min=$(MACOS_MIN)
# SWEEP=1: Super Smash Bros. Ultimate's test app that plays a list of matches (hle_smash.c DM_SWEEP_HOOK). Its objects and its program must go elsewhere, so nothing of it gets into the app that is played
ifeq ($(SWEEP),1)
ifneq ($(origin OBJ_DIR)$(origin NATIVE_BIN),command linecommand line)
$(error SWEEP=1 needs OBJ_DIR= and NATIVE_BIN= on the command line)
endif
# Both in a folder named sweep, outside this one (gen/ is the played app's), and nothing else made: a bare make, dmhost or gen/<id>/dmhost would put the hook into the played app's host
ifneq ($(and $(findstring /sweep/,$(abspath $(OBJ_DIR))/),$(findstring /sweep/,$(abspath $(NATIVE_BIN)))),/sweep/)
$(error SWEEP=1: OBJ_DIR and NATIVE_BIN must lie in a folder named sweep: $(OBJ_DIR) $(NATIVE_BIN))
endif
ifneq ($(findstring $(CURDIR)/,$(abspath $(OBJ_DIR))/ $(abspath $(NATIVE_BIN))),)
$(error SWEEP=1: OBJ_DIR and NATIVE_BIN must lie outside $(CURDIR): $(OBJ_DIR) $(NATIVE_BIN))
endif
ifneq ($(or $(filter-out $(NATIVE_BIN) native,$(MAKECMDGOALS)),$(if $(MAKECMDGOALS),,none)),)
$(error SWEEP=1 makes only NATIVE_BIN (goal native or $(NATIVE_BIN)), not: $(or $(MAKECMDGOALS),the default dmhost))
endif
CFLAGS += -DDM_SWEEP_HOOK=1
endif
# One job per core unless the command line sets -j: the host and the libraries below build one object per source (GNU make 3.81, the system's, takes -j from MAKEFLAGS set here)
ifeq ($(filter -j%,$(MAKEFLAGS)),)
MAKEFLAGS += -j$(shell getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
endif
# Service-layer takeover hle_*.c files are included by wildcard: adding a file does not touch this line (avoids merge conflicts)
SRC=main.c loader.c hle.c crash.c probe.c thread.c save_sync.c session_events.c memstat.m haptics_apple.m pad_switch2_apple.m hle_ssl_apple.m $(sort $(wildcard hle_*.c)) front_mac.m web_apple.m entry.S
# NVN null device + nn::vi + the Vulkan layer (dm/gfx/)
# Sources under dm/gfx, dm/gfx/nvn, dm/gfx/tex, dm/gfx/vk and dm/gfx/gl are included by wildcard (tests/ does not go into the host): adding a file does not touch this line
GFX=$(sort $(wildcard ../gfx/*.c ../gfx/nvn/*.c ../gfx/nvn/*.m ../gfx/nvn/*.S ../gfx/tex/*.c ../gfx/tex/*.m ../gfx/vk/*.m ../gfx/vk/*.cpp ../gfx/gl/*.m))
# Third party: libvpx ships the VP8 and VP9 decoder sources (movie decoding, hle_movie.c), with its configuration headers in config/ (arm64, shared by Mac and iOS). Built separately into a static library, file by file, so host changes do not recompile it
VPX=../third_party/libvpx
VPX_SRC=$(sort $(shell find $(VPX) -name '*.c'))
VPX_OBJ=$(patsubst $(VPX)/%.c,gen/vpx/%.o,$(VPX_SRC))
VPX_LIB=gen/vpx/libvpx.a
gen/vpx/%.o: $(VPX)/%.c $(wildcard $(VPX)/config/*.h) ../mac/min_os.mk
	@mkdir -p $(dir $@)
	$(CCACHE) clang -O2 -g -mmacosx-version-min=$(MACOS_MIN) -I$(VPX) -I$(VPX)/config -c $< -o $@
$(VPX_LIB): $(VPX_OBJ)
	rm -f $@; ar rcs $@ $^
# Third party: libopus ships the single-stream and multi-stream Opus decoders (hwopus service, hle_codec.c), isolated from guest modules just as Switch's hwopus sysmodule is
OPUS=../third_party/opus
OPUS_SRC=$(sort $(shell find $(OPUS) -name '*.c'))
OPUS_OBJ=$(patsubst $(OPUS)/%.c,gen/opus/%.o,$(OPUS_SRC))
OPUS_LIB=gen/opus/libopus.a
OPUS_H=$(sort $(shell find $(OPUS) -name '*.h'))
OPUS_DEFS=-DOPUS_BUILD -DUSE_ALLOCA -DHAVE_LRINTF -DHAVE_LRINT -DOPUS_ARM_MAY_HAVE_NEON_INTR -DOPUS_ARM_PRESUME_NEON_INTR -DOPUS_ARM_PRESUME_AARCH64_NEON_INTR
gen/opus/%.o: $(OPUS)/%.c $(OPUS_H) ../mac/min_os.mk
	@mkdir -p $(dir $@)
	$(CCACHE) clang -O2 -g -mmacosx-version-min=$(MACOS_MIN) -fvisibility=hidden $(OPUS_DEFS) -I$(OPUS) -I$(OPUS)/include -I$(OPUS)/celt -I$(OPUS)/silk -I$(OPUS)/src -c $< -o $@
$(OPUS_LIB): $(OPUS_OBJ)
	rm -f $@; ar rcs $@ $^
# Third party: SPIRV-Cross core + MSL subset for runtime SPIR-V -> MSL fallback in the Vulkan layer (dm/gfx/vk/vk_spirv.cpp)
SPIRV_CROSS=../third_party/spirv-cross
SPIRV_CROSS_SRC=$(sort $(wildcard $(SPIRV_CROSS)/*.cpp))
SPIRV_CROSS_OBJ=$(patsubst $(SPIRV_CROSS)/%.cpp,gen/spirv_cross/%.o,$(SPIRV_CROSS_SRC))
SPIRV_CROSS_LIB=gen/spirv_cross/libspirv_cross.a
SPIRV_CROSS_H=$(sort $(wildcard $(SPIRV_CROSS)/*.h $(SPIRV_CROSS)/*.hpp))
gen/spirv_cross/%.o: $(SPIRV_CROSS)/%.cpp $(SPIRV_CROSS_H) ../mac/min_os.mk
	@mkdir -p $(dir $@)
	$(CCACHE) clang++ -O2 -g -std=c++17 -mmacosx-version-min=$(MACOS_MIN) -fvisibility=hidden -I$(SPIRV_CROSS) -c $< -o $@
$(SPIRV_CROSS_LIB): $(SPIRV_CROSS_OBJ)
	rm -f $@; ar rcs $@ $^
# The host's own Metal shaders (dm/gfx/msl/*.metal) compiled for MSL_SDK into gen/msl-<sdk>/host_msl_gen.h (dm/gfx/tools/host_msl.py; dm/gfx/nvn/host_msl.m loads them), so the host
# compiles no MSL at run time. The iOS build (dm/ios/tools/gen_build.py) makes it with MSL_SDK=iphoneos, for the app's deployment target (MSL_MIN_iphoneos, as project.yml)
MSL_SDK ?= macosx
MSL_MIN_macosx = $(MACOS_MIN)
MSL_MIN_iphoneos = 26.0
MSL_SRC = $(sort $(wildcard ../gfx/msl/*.metal))
MSL_H = gen/msl-$(MSL_SDK)/host_msl_gen.h
# Recheck the toolchain and target on every build; the generator keeps the header unchanged when its inputs match.
$(MSL_H): $(MSL_SRC) ../gfx/tools/host_msl.py FORCE
	"$(PYTHON)" ../gfx/tools/host_msl.py --sdk $(MSL_SDK) $(if $(MSL_MIN_$(MSL_SDK)),--min $(MSL_MIN_$(MSL_SDK))) $@ $(MSL_SRC)
.PHONY: host_msl
host_msl: $(MSL_H)
.DEFAULT_GOAL := dmhost   # The header generation rules are written first below, so the default goal must be stated explicitly (otherwise make only generates the headers and does not build the host)
.PHONY: game_profile
game_profile: $(GAME_H)
# Every generated header needed to parse/compile the host: callers that inspect make -n (lint_c.py, gen_build.py, compile_check.py, build_ipa_from_nsp.py) build this target so a new generated header is never missed on a clean checkout.
HOST_GEN_H = $(GAME_H) $(MSL_H)
.PHONY: host_headers
host_headers: $(HOST_GEN_H)
# Regenerated on every make (FORCE): the same GAME can come from another profile folder (DM_GAMES_FIRST), whose game.tsv may be older than the header; game.py writes it only when it changes
$(GAME_H): $(GAME_DIR)/game.tsv ../games/game.py FORCE
	@"$(PYTHON)" ../games/game.py header $(GAME) $@
.PHONY: FORCE
FORCE:
# The host: one object per source in gen/<id>/obj (dm.h includes the profile header, so every game has its own), compiled on every core, then linked into gen/<id>/dmhost with
# the same flags (as clang's one-step compile and link gives each of its jobs the whole line) and its dSYM made from the objects, as clang does after its own link. Each object
# lists the headers its source read (-MMD; -MP: a removed header is no error), so an edit rebuilds the objects that include it and the link; the Makefile (CFLAGS, these lines)
# rebuilds them all. The generated headers come first (order-only: the dependency files name them for the sources that read them). The NSP script builds gen/<id>/dmhost and takes it
HOST_CFLAGS = $(CFLAGS) -I../gfx/nvn/include -I$(dir $(MSL_H)) -Igen -I../third_party/vulkan-headers/include -I$(dir $(GAME_H)) -I$(VPX) -I$(OPUS)/include -I../third_party/stb_vorbis -fobjc-arc
HOST_FRAMEWORKS = -framework Cocoa -framework Security -framework WebKit -framework UserNotifications -framework QuartzCore -framework IOSurface -framework Metal -framework MetalFX -framework GameController -framework CoreBluetooth -framework IOBluetooth -framework CoreHaptics -framework IOKit -framework IOUSBHost -framework AudioToolbox -framework CoreAudio -framework AVFAudio -framework CoreFoundation -framework CoreGraphics -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework ImageIO -framework UniformTypeIdentifiers -framework Foundation -framework Network
HOST_SRC = $(SRC) $(GFX)
ifneq ($(filter ../%,$(filter-out ../gfx/%,$(HOST_SRC))),)
$(error host sources outside dm/host and dm/gfx need an object rule: $(filter ../%,$(filter-out ../gfx/%,$(HOST_SRC))))
endif
OBJ_DIR = gen/$(GAME)/obj
HOST_OBJ = $(foreach s,$(HOST_SRC),$(if $(filter ../gfx/%,$(s)),$(OBJ_DIR)/gfx/$(s:../gfx/%=%).o,$(OBJ_DIR)/host/$(s).o))   # the line's order: the link lays code out in it
HOST_BIN = gen/$(GAME)/dmhost
$(OBJ_DIR)/host/%.o: % Makefile ../mac/min_os.mk | $(HOST_GEN_H)
	@mkdir -p $(dir $@)
	$(CCACHE) clang $(HOST_CFLAGS) -MMD -MP -c $< -o $@
HOST_CXXFLAGS = $(CFLAGS) -std=c++17 -I$(SPIRV_CROSS)
$(OBJ_DIR)/gfx/%.cpp.o: ../gfx/%.cpp Makefile ../mac/min_os.mk | $(GAME_H) $(MSL_H)
	@mkdir -p $(dir $@)
	$(CCACHE) clang++ $(HOST_CXXFLAGS) -MMD -MP -c $< -o $@
$(OBJ_DIR)/gfx/%.o: ../gfx/% Makefile ../mac/min_os.mk | $(GAME_H) $(MSL_H)
	@mkdir -p $(dir $@)
	$(CCACHE) clang $(HOST_CFLAGS) -MMD -MP -c $< -o $@
$(HOST_BIN): $(HOST_OBJ) $(VPX_LIB) $(OPUS_LIB) $(SPIRV_CROSS_LIB) Makefile ../mac/min_os.mk
	clang $(HOST_CFLAGS) -o $@ $(HOST_OBJ) $(VPX_LIB) $(OPUS_LIB) $(SPIRV_CROSS_LIB) -lc++ $(HOST_FRAMEWORKS)
	./$@ --check-tables || { rm -f $@; exit 1; }
	dsymutil $@
# The Mac app with the game's code inside it (native_app.m): make native EMBED=<folder of embed.S and link.flags, tools/embed_code.py outside this tree>. No code is loaded or made when it runs, so it
# can carry the hardened runtime without exceptions
NATIVE_BIN = gen/$(GAME)/native
NATIVE_SRC = main.c loader.c native_app.m
NATIVE_OBJ = $(NATIVE_SRC:%=$(OBJ_DIR)/native/%.o)
$(OBJ_DIR)/native/%.o: % Makefile ../mac/min_os.mk | $(HOST_GEN_H)
	@mkdir -p $(dir $@)
	$(CCACHE) clang $(HOST_CFLAGS) -DDM_EMBED=1 -MMD -MP -c $< -o $@
$(OBJ_DIR)/native/embed.o: $(EMBED)/embed.S
	@mkdir -p $(dir $@)
	clang $(filter -mmacosx-version-min=% -arch arm64,$(HOST_CFLAGS)) -c $< -o $@
# Not in the app: the Vulkan and OpenGL layers and the shader translator (the game uses neither), and every call that has Metal compile from source (no_source.h: these two files once more, with DM_EMBED)
$(OBJ_DIR)/native/gfx/%.o: ../gfx/% Makefile ../mac/min_os.mk | $(GAME_H) $(MSL_H)
	@mkdir -p $(dir $@)
	$(CCACHE) clang $(HOST_CFLAGS) -DDM_EMBED=1 -MMD -MP -c $< -o $@
NATIVE_AGAIN = nvn/nvn_mtl.m nvn/host_msl.m
NATIVE_GFX = $(NATIVE_AGAIN:%=$(OBJ_DIR)/native/gfx/%.o)
NATIVE_HOST = $(filter-out $(OBJ_DIR)/host/main.c.o $(OBJ_DIR)/host/loader.c.o $(OBJ_DIR)/gfx/vk/% $(OBJ_DIR)/gfx/gl/% $(NATIVE_AGAIN:%=$(OBJ_DIR)/gfx/%.o),$(HOST_OBJ))
.PHONY: native
native: $(NATIVE_BIN)
$(NATIVE_BIN): $(NATIVE_HOST) $(NATIVE_GFX) $(NATIVE_OBJ) $(OBJ_DIR)/native/embed.o $(VPX_LIB) $(OPUS_LIB) Makefile
	clang $(HOST_CFLAGS) -o $@ $(NATIVE_HOST) $(NATIVE_GFX) $(NATIVE_OBJ) $(OBJ_DIR)/native/embed.o $(VPX_LIB) $(OPUS_LIB) -lc++ $(HOST_FRAMEWORKS) $(shell cat $(EMBED)/link.flags)
ifneq ($(strip $(GAME)),)
-include $(HOST_OBJ:.o=.d) $(NATIVE_OBJ:.o=.d) $(NATIVE_GFX:.o=.d)
endif
# dm/host/dmhost (what the run commands, regress.py and CI start) is a copy of this game's gen/<id>/dmhost with its dSYM, made again whenever the two differ: another game's or
# an older build's (make's whole-second times could not tell two games' builds in one second apart)
dmhost: $(HOST_BIN) FORCE
	@cmp -s $(HOST_BIN) $@ || { rm -rf $@ $@.dSYM && cp $(HOST_BIN) $@ && cp -R $(HOST_BIN).dSYM $@.dSYM; }
clean:   # the host and everything make generates for it (gen/: the profile headers, each game's objects and host, and the libvpx build; dmhost_* and *.dSYM beside them, as in .gitignore)
	rm -rf gen dmhost dmhost_* *.dSYM
.PHONY: clean
