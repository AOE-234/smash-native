# Smash Native (macOS Apple Silicon + Metal)

Source code, build pipeline, and fork of [nxnative](https://github.com/seedds/nxnative) for running **Super Smash Bros. Ultimate** (Ver. 13.0.5) natively on Apple Silicon Macs with Metal at 4K 120 fps, with ahead-of-time shader and pipeline baking and controller-only couch use.

> **No game files or keys included.** This repository contains only source code, build and verification scripts, documentation, and original controller-guide illustrations. It contains no game ROMs, extracted game data, console keys (`prod.keys`), saves, shaders, or precompiled pipelines. You must supply your own legally dumped game files and keys. Not affiliated with Nintendo or Bandai Namco.
>
> **Status:** Source code for people comfortable building software from the command line, not a download-and-play app. It has been built and tested on one Mac only; other Macs are untested.

## Setup

See [SETUP.md](SETUP.md) for full instructions. Start with **Way 1** in [SETUP.md](SETUP.md) to build upstream `nxnative`'s playable Mac app from your own game files and keys in one command (this gives upstream's app, not this fork's changes). **Way 2** documents the full Smash Native 4K 120 Hz / zero-runtime-compile build (which still depends on local files not in the repository today). [SETUP.md](SETUP.md) also includes a ready-to-paste prompt if you want an AI agent to run the setup for you.

## What is new

- **Simpler controller screen:** Redesigned with fewer settings, one place per player, and no player names (`engine/dm/host/ctrl_stage_mac.h`, `tools/controller_stage.m`). Pages use Smash's default buttons by place (on an Xbox controller, B chooses and starts, and A goes back).
- **In-app controller pairing:** Hold a controller's pairing button on the controller screen to connect from inside the app. For Xbox Bluetooth pairing, a small bundled Controller Helper (`tools/pair_helper`) presses **Connect** in macOS's own Bluetooth window (`BluetoothUIServer`) after a one-time Accessibility permission (scoped to `BluetoothUIServer` on macOS 27.3+). Hands-free pairing needs a real Apple-issued signing certificate passed as `PAIR_SIGN_ID` (`tools/controller_sign.sh`); an ad-hoc build works, but without hands-free. Tried with one Xbox controller in a separate test app, not yet in the finished app, and with no other kind.
- **Smoother controller screen and lower memory after launch:** Pictures are painted off the main thread into `IOSurface` buffers. Measured on one Mac at 4K, 120 Hz: a controller joining no longer stops the picture for about 0.1 s, and the first screen's pictures (about 213 MiB) are freed when it closes instead of staying until the game quits.
- **App renamed:** The Way 2 app is now called `Super Smash Bros. Ultimate.app` (the program inside, bundle ID, and `~/Library/Application Support/Smash` progress folder are unchanged).
- **Game pages and dialogs work by controller:** In-game help/notice web pages and host dialogs (errors, user selection, GPU-lost notice) can be operated with a controller alone.
- **Resilient saves:** Save calls that fail temporarily (such as a full or momentarily unavailable disk) wait and retry instead of stopping the game or mixing save state.
- **Expanded verification:** Added targeted `tools/check_*.py` checks covering console calls, rewritten modules, built artifacts, shader/pipeline counts, rules, past faults, and test judges.

## Highlights

- **Ahead-of-time code and pipelines:** Rewrites the 101 game modules once for Apple Silicon and 4K (`tools/rewrite_code.sh`, `tools/embed_code.py`) and bakes all 81,790 Metal pipelines across 83 archives offline (`tools/gfxlist/`, `tools/finish_pipelines.py`) with no runtime shader compilation.
- **120 Hz pacing:** Keeps the game's 60 Hz simulation and draws each frame twice (halfway and current) for 120 fps on 120 Hz displays, with pacing and comparison scripts (`tools/every_refresh.py`, `tools/compare_eight.sh`).
- **Controller-only couch UX:** Startup controller screen and pairing illustrations (`assets/guide/`), on-screen keyboard, and Switch, Switch 2, GameCube, PlayStation, and Xbox controller support.
- **Verification suite:** `tools/check_app.sh --release` checks the signed bundle, hardened runtime, Apple-only ARM64 libraries, baked shader and pipeline archives, `tools/check_*.py` checks, and 79 test suites (including ASan+UBSan, TSan, Metal GPU tests, and help-page tests).

## Before you build

- **Install the lock helper (for Way 2):** Scripts and docs call `~/bin/build-lock.zsh`. Copy the included stand-in once before building (keep your own if you already have one):
  ```zsh
  mkdir -p ~/bin && cp -n tools/build-lock.zsh ~/bin/ && chmod +x ~/bin/build-lock.zsh
  ```
- **Adjust default paths (for Way 2):** Scripts and docs default to `~/Desktop/Projects/Smash Native` for the project, `~/Desktop/Games` for the installed app, and a local path for `prod.keys` in `tools/build_step1.sh` (`KEYS`) and `tools/check_no_keys.py`. Update those paths for your Mac.
- **Tools needed:** An Apple Silicon Mac with Xcode and its Metal Toolchain (`xcodebuild -downloadComponent MetalToolchain`), Homebrew tools, and Python. See [SETUP.md](SETUP.md), [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), and [docs/verify.md](docs/verify.md).

## Repository layout

- **`engine/`** — Fork of [seedds/nxnative](https://github.com/seedds/nxnative) ([engine/README.md](engine/README.md), [engine/LICENSE](engine/LICENSE)).
- **`tools/`** — Build, packing, offline shader and pipeline baking, key-leak checking (`tools/check_no_keys.py`), and verification scripts (`tools/check_app.sh`, `tools/check_*.py`).
- **`docs/`** — [Architecture overview](docs/ARCHITECTURE.md) and [Verification and rebuild guide](docs/verify.md).
- **`assets/guide/`** — Original controller pairing illustrations used by the startup guide.

## Credits and License

- Original scripts, documentation, and assets in this repository are under the MIT License; see [LICENSE](LICENSE), except `engine/dm/gfx/nvn/nvn_inbetween.inc`, which is under **GPL-3.0-or-later** (parts adapted from OpenSmash-Ultimate; see [engine/dm/third_party/opensmash-ultimate/LICENSE](engine/dm/third_party/opensmash-ultimate/LICENSE)). An app built with that file has to follow the GPL when it is passed on.
- `engine/` is a fork of [seedds/nxnative](https://github.com/seedds/nxnative) (MIT License; see [engine/LICENSE](engine/LICENSE)).
- Includes work adapted from MacNativeGames (MIT License; see [engine/dm/third_party/macnativegames/LICENSE](engine/dm/third_party/macnativegames/LICENSE)) and deko3d (zlib License; see [engine/dm/third_party/deko3d/LICENSE](engine/dm/third_party/deko3d/LICENSE)).
- Other third-party code inside `engine/dm/third_party` keeps its own licenses; see [engine/dm/third_party/README.md](engine/dm/third_party/README.md).
