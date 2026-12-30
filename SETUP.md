# Setting up Smash Native on a Mac

There are two ways to build **Super Smash Bros. Ultimate** on a Mac:

- **Way 1** uses **upstream `nxnative`** at the exact commit this project started from (`4e4d06cd1565c731a8efe47e582daa5143eaba90`) to build a playable Mac app in one command. It gives **upstream's app, not this fork's changes**, and needs nothing that is missing from this repository.
- **Way 2** is the full **Smash Native** build (4K, 120 fps in-between frames, all 81,790 Metal pipelines baked offline, hardened runtime, and the 79-suite verification gate). It cannot be finished from a fresh checkout today because several local inputs are not in this repository.

Upstream's Mac app for this game was built from that commit on the owner's Mac; neither Way 1 nor Way 2 has been tried from a fresh checkout on a second Mac.

> **Bring your own legal dump and keys.** This repository contains no game ROMs, extracted game data, console keys (`prod.keys`), saves, shaders, or precompiled pipelines. You must supply your own legally dumped copy of **Super Smash Bros. Ultimate** (Ver. 13.0.5) and your own `prod.keys`. Never download game files or keys, and never bypass copy protection.

---

## Way 1: upstream `nxnative` Mac app with one command

This fork's `engine/scripts/build_ipa_from_nsp.py` does not support `--platform mac-app` (`dm/mac/pack_app.py` was removed here). To build a playable Mac app right away, clone upstream `nxnative` at the exact commit this project started from.

### 1. Requirements

- **Mac:** Apple Silicon Mac with **macOS 26.6 or later** and **Xcode 27.0 or later** (Xcode 27.2 recommended/tested).
- **Free disk space:** About **twice the game's size plus 10 GB** (at least 50 GB free recommended).
- **Your own game files:** Your legally dumped **Super Smash Bros. Ultimate** base game, Ver. 13.0.5 update (`v2031616`), and any DLC (`.nsp`, `.xci`, `.nsz`, or `.xcz`), plus your `prod.keys`.

### 2. Clone upstream `nxnative` and install tools (once)

1. Install Xcode at `/Applications/Xcode.app`, open it once to accept the license, select it, and install the Metal Toolchain:
   ```zsh
   sudo xcode-select -s /Applications/Xcode.app
   xcodebuild -downloadComponent MetalToolchain
   xcrun metal --version
   xcrun metal-tt -version
   ```
2. Clone upstream `nxnative` at the pinned commit:
   ```zsh
   git clone https://github.com/seedds/nxnative.git
   cd nxnative
   git checkout 4e4d06cd1565c731a8efe47e582daa5143eaba90
   ```
   This also brings upstream's prebuilt extraction tool, `dm/tools/nx_extract_bin/nx_extract`, which this repository leaves out.
3. Install Homebrew dependencies and Python packages (requires arm64 Python 3.12 or newer; a new Terminal window needs the `source` line again before you build):
   ```zsh
   brew install python xcodegen zstd glslang
   "$(brew --prefix)/bin/python3" -m venv .venv
   source .venv/bin/activate
   python3 -m pip install lz4 "capstone>=5,<6" fonttools nsz zbic "backports.zstd; python_version < '3.14'"
   ```

### 3. Put your game files in one folder

Put your base game, update, and DLC files in one folder, for example:

```text
~/Games/Smash/
  Super Smash Bros. Ultimate [01006A800016E000][v0].nsp
  Super Smash Bros. Ultimate [01006A800016E800][v2031616].nsp
  ... (DLC files)
```

### 4. Build the Mac app

Run from inside the `nxnative/` checkout:

```zsh
DM_PREWARM_UPLOAD_URL= python3 scripts/build_ipa_from_nsp.py ~/Games/Smash -k ~/keys/prod.keys --platform mac-app
```

- **Time:** 30–60 minutes on the first build; rebuilds are much faster.
- **Output:** By default, a double-clickable `.app` saved inside your game folder (`~/Games/Smash/`). Pass `-o /path/to/Smash.app` to put it elsewhere.
- **Do not share or upload the built `.app`:** It contains your extracted game data and shaders.

### Prewarm list sharing (read before building)

Apps built with Way 1 by default embed upstream's prewarm inbox URL (`dm/services/prewarm-inbox/endpoint.txt`). When the app starts, if new graphics pipelines were recorded in `pso_user.tsv`, it compares them against upstream's list and uploads only the newly added rows along with the game title ID and version.

- **To disable it at build time (recommended):** Prefix the build command with `DM_PREWARM_UPLOAD_URL=` as shown above.
- **To disable it after building:** Turn off **Contribute prewarm lists automatically** in the app's settings.

Way 2's Step 1 (`tools/build_step1.sh`) already sets `DM_PREWARM_UPLOAD_URL=` to turn this off.

### What Way 1 gives vs. Way 2

- **What Way 1 gives:** Upstream `nxnative`'s playable Mac app for Super Smash Bros. Ultimate at 1080p and 60 fps (with the 98 fighter NRO modules, Mac shaders, and upstream prewarmed base pipelines), with no missing files.
- **What Way 1 lacks compared with Way 2:** Way 1 does **not** include any of this fork's changes: no 4K patches, no 120 fps in-between frames (`skeletons.bin`, `copies.tsv`, `player.bin`), no redesigned controller screen, no controller-driven help pages/host dialogs, no resilient save retries, no hardened-runtime embedded binary, no 81,790 offline-baked Metal pipelines across 83 archives (it compiles unseen pipelines on demand), and no 79-suite Smash release gate (`tools/check_app.sh --release`).

---

## Way 2: the full Smash Native build (not finishable from a fresh checkout today)

Way 2 is the full pipeline documented in [docs/verify.md](docs/verify.md) and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). It targets **macOS 27.0+**, requires at least **100 GB free**, and uses this repository's `.venv` (`tools/requirements.txt`, recorded on Python 3.14.7) plus the build-lock helper:

```zsh
"$(brew --prefix)/bin/python3" -m venv .venv
.venv/bin/pip install -r tools/requirements.txt
mkdir -p ~/bin && cp -n tools/build-lock.zsh ~/bin/ && chmod +x ~/bin/build-lock.zsh
mkdir -p work/logs
```

(`cp -n` keeps an existing `~/bin/build-lock.zsh` if you already have one.)

### Building `nx_extract` from `engine/`

The prebuilt `engine/dm/tools/nx_extract_bin/nx_extract` binary is not included in this repository because it holds key-derivation constants. If you run extraction from `engine/`, build it first using Microsoft's .NET 10 SDK cask (`engine/dm/tools/native_tools.sh` rejects source-built .NET formulas):

```zsh
brew install --cask dotnet-sdk
./engine/dm/tools/native_tools.sh nx_extract
```

### What is missing today (Way 2)

Way 2 cannot finish end-to-end from a fresh checkout because these inputs are expected on disk and are **not** in this repository:

- **Unexplained recorded pipelines (`build/gfxlist/unexplained.tsv`):** `tools/gfxlist/build_list.py:35,64,92` reads `build/gfxlist/unexplained.tsv`.
- **Starting save folder (`save/from-smash-couch`):** `tools/make_app.sh:61` copies `save/from-smash-couch` into `Contents/Resources/progress` and aborts if absent.
- **Third-party licence files under `upstream/`:** `tools/make_app.sh:63` copies `upstream/OpenSmash-Ultimate/LICENSE` and `upstream/MacNativeGames/LICENSE` and aborts if missing (both texts exist in `engine/dm/third_party/` instead).
- **Step 1 app icon path:** `tools/make_app.sh:62` copies `app/Smash Step 1.app/Contents/Resources/AppIcon.icns`.
- **Hardcoded shader library hash (`b-14a987267e99.img`):** `tools/make_app.sh:14`, `tools/finish_pipelines.py:28`, `tools/check_app.sh`, and `docs/verify.md:152` expect shader version `14a987267e99`.
- **Incremental updater (`tools/install_app.sh`):** `tools/install_app.sh:13-14` hardcodes two specific SHA-1s (`3ab494f8fcf900097a2d28131fd6c3ddc6de28ac` for the candidate and `fe8131ed11f22b478eb5dd953b728886c9ecb14f` for the backup), a candidate path (`build/app/Super Smash Bros. Ultimate.app`), and a backup path (`build/app-backup-before-smooth/Super Smash Bros. Ultimate.app`); for a first install, copy `build/app-final/Super Smash Bros. Ultimate.app` directly.
- **Fighter-pick reference (`tools/eight_picks.txt`):** Removed because it held tiny samples of game pictures; `tools/compare_eight.py --picks` expects it.

### Way 2 commands in order

Place your base game, Ver. 13.0.5 update, and all 99 DLC add-ons flat in `game/build-input/` (no subfolders), then run from the repository root, one heavy job at a time:

1. **Clone the pinned upstream `nxnative/` checkout** expected by `tools/build_step1.sh`:
   ```zsh
   git clone https://github.com/seedds/nxnative.git nxnative
   git -C nxnative checkout 4e4d06cd1565c731a8efe47e582daa5143eaba90
   ```
2. **Step 1 — Unpack game and compile shaders** (30–60 min; re-run with `PACK=1` if the final Swift launcher stage fails inside `sandbox-exec`):
   ```zsh
   KEYS=/path/to/prod.keys ./tools/build_step1.sh build/step1-work "app/Smash Step 1.app"
   mv build/step1-work build/step1
   ```
3. **Build the development engine (`dmhost`):**
   ```zsh
   ~/bin/build-lock.zsh --slot --wait 3600 -- ./tools/make_engine.sh
   rg 'HOST_MSL_COMPILER "none"' engine/dm/host/gen/msl-macosx/host_msl_gen.h
   ```
   `rg` must print nothing.
4. **Rewrite and embed the 101 game modules (~10 min):**
   ```zsh
   ~/bin/build-lock.zsh --slot --wait 3600 -- ./tools/rewrite_code.sh
   ```
5. **Build pipeline list, skeletons, texture copies, and all 81,790 Metal pipelines (4–7 min):**
   ```zsh
   mkdir -p build/final/host
   .venv/bin/python tools/gfxlist/build_list.py --out build/final/list-1.tsv
   .venv/bin/python tools/skeletons.py build/final/skeletons.bin
   ~/bin/build-lock.zsh --slot --wait 3600 -- ./tools/copy_kinds.sh build/final/copies.tsv
   ~/bin/build-lock.zsh --slot --wait 3600 -- .venv/bin/python tools/finish_pipelines.py build/final/list-1.tsv build/final/work build/final/pso-full
   .venv/bin/python tools/check_made.py pipelines build/final/pso-full
   ```
   Expect `81790 of 81790`. Then record the host's own pipelines (`player.bin`; opens a silent window once):
   ```zsh
   FINAL="$PWD/build/final" ./tools/final_run.sh host-pso DM_HOST_PSO_ALL=1 DM_HOST_PSO_OUT="$PWD/build/final/host/player.bin"
   grep "own pipelines" build/runs/host-pso/host.log
   ./tools/end_runs.sh
   ```
   Wait for `all of them kept` with no `[RED]` before running `./tools/end_runs.sh`.
6. **Build native binary, pack `Super Smash Bros. Ultimate.app`, and run release verification (2.5–4 min):**
   ```zsh
   ~/bin/build-lock.zsh --slot --wait 3600 -- zsh -c './tools/make_native.sh && PAIR_SIGN_ID="<your signing identity>" ./tools/make_app.sh "$PWD/build/app-final" && ./tools/check_app.sh --release "build/app-final/Super Smash Bros. Ultimate.app"'
   ```
   Expect `PASS: every check`. `tools/make_app.sh` packs `Super Smash Bros. Ultimate.app` (the program inside is still `Smash`, bundle ID `local.player.smash`) together with `Contents/Helpers/Controller Helper.app`. A real Apple-issued signing certificate passed as `PAIR_SIGN_ID` (`tools/controller_sign.sh`) is required for `--release` and hands-free Bluetooth pairing; omitting `PAIR_SIGN_ID` produces a working ad-hoc build without hands-free pairing (verify it with `--with-tests` or `--bundle-only` instead of `--release`).
7. **Install:**
   ```zsh
   mkdir -p "$HOME/Desktop/Games"
   cp -Rcp "build/app-final/Super Smash Bros. Ultimate.app" "$HOME/Desktop/Games/Super Smash Bros. Ultimate.app"
   ./tools/check_app.sh --bundle-only "$HOME/Desktop/Games/Super Smash Bros. Ultimate.app"
   ```

---

## First start and controllers

- Way 2 writes saves and logs to `~/Library/Application Support/Smash` and screenshots to `~/Pictures/Smash`.
- On launch in Way 2, the controller screen is simpler, with fewer settings, one place per player, and no player names (`engine/dm/host/ctrl_stage_mac.h`). Pages use Smash's default buttons by place (on an Xbox controller, B chooses and starts, and A goes back). Its pictures are painted off the main thread into `IOSurface` buffers—measured on one Mac at 4K, 120 Hz, a controller joining no longer stops the picture for about 0.1 s, and the first screen's pictures (about 213 MiB) are freed when it closes instead of staying until the game quits.
- To connect a controller from inside the app, hold the controller's pairing button on this screen. For Xbox Bluetooth pairing, the bundled Controller Helper (`tools/pair_helper`, copied to `~/Library/Application Support/Controller Helper/Controller Helper.app` when signed) presses **Connect** in macOS's own Bluetooth window (`BluetoothUIServer`) after a one-time Accessibility permission (on macOS 27.3+, the app shows setup steps to grant scoped access to `BluetoothUIServer` in System Settings). Hands-free pairing needs a real Apple-issued signing certificate given as `PAIR_SIGN_ID` (`tools/controller_sign.sh`); an ad-hoc build works, but without hands-free. Tried with one Xbox controller in a separate test app, not yet in the finished app, and with no other kind.
- The on-screen keyboard, in-game help/notice pages, and host dialogs can all be operated with a controller alone.
- **After any macOS update (Way 2):** run `./tools/check_macos.sh` before playing. Major macOS upgrades require rebuilding the 83 pipeline archives ([docs/verify.md](docs/verify.md), Section 4).

## What usually goes wrong

- **`HOST_MSL_COMPILER "none"`:** Xcode's Metal Toolchain is missing or `xcode-select` points to Command Line Tools instead of `/Applications/Xcode.app`.
- **`work/logs/...: No such file or directory` (Way 2):** Run `mkdir -p work/logs` before `make_engine.sh` or `make_native.sh`.
- **`build_step1.sh` fails at the Swift launcher step (Way 2):** Re-run with `PACK=1` on the same work folder.
- **`DMCommit` ends with `+` (Way 2):** Commit or revert local edits inside `engine/` before packing.
- **`make_app.sh` refuses `app/` or `~/Desktop/Games`:** Pack into `build/app-final`, verify it, then copy it out.

## Let an AI agent do it

If you already own a legal dump of Super Smash Bros. Ultimate (Ver. 13.0.5) and your `prod.keys`, an AI coding agent can check your Mac and run **Way 1** for you.

**Have ready first:**
- Your legally dumped game files and `prod.keys` on disk (know their paths).
- Enough free disk space (at least 50 GB for Way 1, 100 GB for Way 2) and Xcode installed.

**Prompt to paste into your AI agent:**

> Read `SETUP.md` in this repository from top to bottom before doing anything. Offer **Way 1** (cloning upstream `nxnative` at commit `4e4d06cd1565c731a8efe47e582daa5143eaba90` to build upstream's playable Mac app) by default, and explain clearly that Way 1 gives upstream's app (1080p, 60 fps, without this fork's changes) and that neither Way 1 nor Way 2 has been tried from a fresh checkout on a second Mac. First inspect my Mac (chip, macOS version, Xcode, Metal Toolchain, Homebrew tools, Python, free disk space) and report what is ready and what needs to be installed. Ask for my approval before installing any software or changing system settings, and ask whether I want to keep prewarm pipeline sharing off (`DM_PREWARM_UPLOAD_URL=`) or leave it on before building. Never download any game files or console keys, never print or upload `prod.keys` or game data, and never modify my original game dump or keys (treat them as read-only). Walk through the setup steps in order; if any step fails, stop immediately, show me the exact error and file path, and tell me what is needed to continue.
