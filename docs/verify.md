# Smash Native — Verification Guide

One short guide pointing to the existing checks. Do not add a second test system.

## 1. Release Gate (Required Before Any Ship/Sync)
**Controller signing.** Supply the local signing identity privately through `PAIR_SIGN_ID` to `tools/make_app.sh`. Keep tracing off and never log signing diagnostics. The helper in `Contents/Helpers/Controller Helper.app` is signed first, then Smash, both with `--timestamp=none`. The certificate contains private details. Keep these builds local. Without an identity the packer labels the ad hoc build ineligible for release and hands-free is disabled. `fresh_run.sh` uses the same packer for its small test app. Its unique test identifier cannot authorize the helper.

Both the release gate and installer require a whole app and helper, the expected identifiers, the same Apple-issued leaf certificate, designated requirements without cdhash, hardened runtime and zero entitlements. The check compares certificates in memory. The offline pairing tests use simulated devices, window trees and a temporary helper directory. They cannot establish whether macOS retains permissions or whether the helper presses Connect in a real window.

Run the full bundle + ASan/UBSan + plain-timed test gate (through `build-lock.zsh`, one heavy job at a time and no `--max` or `--jobs`; what runs on one core for over about 20 seconds goes through the small line, `AGENTS.md`):
```zsh
"$HOME/bin/build-lock.zsh" \
  --slot --wait 3600 -- ./tools/check_app.sh --release "app/Super Smash Bros. Ultimate.app"
```
**Only `--release` ends with `PASS: every check`, and only that counts for a release** (some 2.5 to 4 minutes, by how many cores `build-lock.zsh` gives it and how busy the Mac is; its last lines name the seconds of each step and of the longest tests). Without it, it is the everyday gate, after a repair: it leaves out the ten drawing parts of `t_osk_view_mac` and Smash's help pages (`tools/test_web_pages.sh`), ends with exit code 0 and says `PASS, BUT NOT A RELEASE`.
**Tests that fail by chance** (only when one has failed for no reason anybody knows, never as a step of a release; the player, 28 Dec): `./tools/check_app.sh --again=10 <app>`, through the same line, builds once and then runs every test of `--release` ten times in a row, side by side (some 10 to 20 minutes). One that fails names the run; look for the cause, do not repeat it.
**The shader library:** the build's own (`build/step1/shader/cache/b-14a987267e99.img`, 5.9 GB) also holds the text of each shader and two reports. The game asks it only for `.metallib`, `.json` and `inputs.tsv`, and the finished program has no call that compiles text (`no_source.h`), so `make_app.sh` packs an image without the text. It also leaves out 22,196 of the 22,197 stand-ins (`_bp`): in the engine's other games they draw until a pipeline is compiled, and Smash compiles none. The one that stays draws the thick lines of Stage Builder (`LINES` in `finish_pipelines.py`). The finished app asks for no other stand-in, whatever `DM_PSO_HYBRID` says (`pull_load` in `nvn_mtl.m`; `t_stand_ins`). The small image lies beside the set of finished graphics, not in it (`build/final-shaders/b-14a987267e99.img`, 1.5 GB, made by itself when it is missing; one that is there and holds other shaders than the build's own is never written over, and `make_app.sh` stops).

For a fast post-sync bundle check on `~/Desktop/Games/Super Smash Bros. Ultimate.app`:
```zsh
./tools/check_app.sh --bundle-only "$HOME/Desktop/Games/Super Smash Bros. Ultimate.app"
```
`tools/check_app.sh` verifies both signatures, 0 entitlements, 0 `DM_SWEEP_HOOK`, Apple libraries only (arm64), byte-for-byte engine binary, the controller guide's 15 pictures (`assets/guide`), 83/83 archives, 81,790/81,790 pipelines, every file in the app's `shaders/` and `game/` byte for byte as in `build/final-shaders` and `build/step1` (`tools/same_files.py`, some 6 s), the packed shader library against the build's own one, file by file, and that every shader library the 83 archives were made from is in the app (`tools/same_shaders.py`, 8 s), the parts made once by their contents (`tools/check_made.py`: 101 modules of the game's code, 35,012 shaders, 81,790 pipelines counted in the archives themselves), all 99 add-ons, 6 fonts and the starting progress, the saved state of the engine it was made from (`DMCommit` in `Info.plist`; one made with unsaved changes ends in `+` and fails), no source or build switch (the Makefile) newer than the program (`tools/check_sources.py`), 40,188/40,188 recorded pipelines, that our scripts keep off the player's things (`tools/test_guards.sh`), every word of the 101 rewritten modules in the program itself (`tools/check_modules.py`, 3 s), the app's name, (with the tests only, and only when the checks of the bundle passed) that the app's own program asks for exactly the finished pipelines (`tools/check_numbers.py`), the project's own rules by its sources (`tools/check_rules.py`; `check_calls.py`: every call of the game to the console is answered; `check_tests.py`: every past fault in `tools/past-faults.tsv` still has its test; `check_judges.py`: no script that judges says yes to nothing at all), and the judge of pictures on made-up runs (`tools/test_ghosts.py`), and 79 test suites, 78 without `--release`: 58 with ASan+UBSan (54 host suites: `t_swkbd_osk`, `t_host_dialog`, `t_osk_view_mac` in 10 parts, three at a time (all must pass; only with `--release`), `t_ctrl_guide`, `t_home_quit`, `t_album`, `t_err`, `t_latency`, `t_hid`, `t_jc1`, `t_pad_hid_mac`, `t_pad_gip_mac`, `t_pad_switch2_apple`, `t_pad_pro`, `t_pad_gip`, `t_pad_xusb`, `t_pad_ds3`, `t_pad_steam`, `t_motion_pro_mac`, `t_switch2`, `t_switch2_usb`, `t_switch2_usb_mac`, `t_haptics_apple`, `t_pad_hid`, `t_stick_deadzone`, `t_pad_apple`, `t_pad_gc_mac`, `t_pad_press_mac`, `t_front_input`, `t_oe`, `t_fs`, `t_save_sync`, `t_save_sync_metadata`, `t_fs_commit_list`, `t_account_save`, `t_movie_avc`, `t_front_present`, `t_ctrl_prompt`, `t_kbd_hid_mac`, `t_system_event`, `t_audren_work`, `t_lifecycle`, `t_audio_device`, `t_native_app`, `t_crash_alarm`, `t_audio` (without a word it opens no sound output), `t_audio_spsc`, `t_movie_vpx`, `t_pctl`, `t_time`, `t_nro`, `t_objmap`, `t_stall_log`, `t_swkbd`; plus `t_inbetween`, `t_link_latch`, `t_link_drain`, `tools/test_controllers.sh`; `t_inbetween` runs once more in a plain build, for its timing), `t_fs_commit_list_tsan` with the check for threads that get in each other's way, 13 on the graphics chip with Metal's own checks (`t_present_alloc`, `t_sparse_tiles`, `t_img_pool`, `t_shmap_warm`, `t_final_refused`, `t_fn_bake`, `t_present_snap suspend_full`, `t_present_snap ticket`, `t_present_queue repeat`, `t_perf_order --cpu`, `t_vbuf`, `t_cmd_memory`, `t_border`; no window) and 7 built as the app is, with its switches (`t_hmap`, `t_pso_skey`, `t_bind_stages`, `t_present_rescue`, `t_link_latch_cb`, `t_ubp_running`, `t_draw_cache`). With `--release` also Smash's own help pages, out of the app that is judged. A full run also fails when an engine source is newer than the built program.

## 2. Isolated Live App Runs (`tools/app_run.sh` + `build/GAME-LOCK`)
Always run live Smash checks with `build-lock.zsh --exclusive`, `build/GAME-LOCK`, and `tools/app_run.sh` (muted, isolated `DM_ROOT`/`DM_SAVE`/`DM_ALBUM_DIR` in `$TMPDIR`, never on Desktop):
```zsh
"$HOME/bin/build-lock.zsh" \
  --exclusive --wait 3600 -- zsh -c '
  source tools/run_guard.sh; guard_lock || exit 2; R="$TMPDIR/smash-check-$$"; guard_run "$R"   # guard_lock: the project's build/GAME-LOCK, also from a working copy
  trap "guard_end && rm -rf \"\$R\"" EXIT; trap "exit 130" INT; trap "exit 143" TERM HUP   # ends this game only, also when cut short, and gives the lock back; the folder stays when the game cannot be ended
  ./tools/app_run.sh "app/Super Smash Bros. Ultimate.app" "$R" DM_NO_GUIDE=0 && guard_took || exit 1
  # Drive inputs with ./tools/ctl.sh "$R" ...
  # Inspect "$R/last run.log" and "$R/latency-logs/session-*.log" (long waits: guard_step sleep 20)
'
```
- **Note:** `tools/app_run.sh` hides the Controller Guide by default (`DM_NO_GUIDE=1`) so unattended runs reach the title screen. Pass `DM_NO_GUIDE=0` explicitly to test the guide.
- **Smash Couch's saves untouched:** `./tools/save_sums.sh` before and after gives the same sums (it only reads them; the player's yes first when a brief closes that folder).
- **Leftover games:** `./tools/end_runs.sh` ends every test game (`run_dev.sh` and `app_run.sh`). Exit 0: none runs; 1: one would not end; 3: a Smash that no test opened is running, perhaps the player playing (named, never ended). Time nothing unless it says 0.
- **A log that leaves the Mac:** hand on a cleaned copy, `./tools/clean_log.sh <log> <new file>` (no typed names, account name or name of the sound output). When typed text runs over several lines it writes nothing and names the line (exit 1).
- **A long live run of your own:** beside it `guard_beside <pid> <folder> &` (`tools/run_guard.sh`): a controller's button, a film, a call or the player's own game ends it. Open its games with `DM_PAD_PRESS_TO_JOIN=1`, otherwise the log names no press.
- **One short start, with the player away (`tools/short_start.sh <app>`, some 2 minutes, seen on the screen, silent):** a packed app, or `app/Super Smash Bros. Ultimate.app` once it is installed. It waits for nothing: it refuses unless the Mac was left alone for 30 minutes, with no controller, film, call or game, and ends at the first of them (exit code 4: nothing is said about the app). `PASS` needs the title screen by its picture, `83 of 83 files`, `0 not there`, no red line, a clean end and no crash report.
- **Simulated 60 Hz check:** Pass `DM_TEST_SCREEN_HZ=60` (simulates a 60 Hz TV without changing the Dell monitor's hardware mode).

- **The live check with nobody at the Mac (`tools/live_check.sh`, some 20 minutes):** starts only after 10 minutes without a key or the mouse, with no game open and both locks free, and ends cleanly at the first real input, a controller's button, a film or a call; in step c only at a key, the mouse or the trackpad, so c only when the player is away, also from the TV. It judges `build/app-small` against `build/app-backup-before-menus/Smash.app`, in the project itself or in a working copy in its `build/`. In the project it only ever opens or ends a Smash in `build/`, never `app/Super Smash Bros. Ultimate.app`. `--dry` tries everything but the screen. Its top says what each letter does; the results are in `build/runs/live-26dec/<time>/RESULTS.txt`. Start it from T3 Code, which may use Accessibility, as a background job with two hours.

## 3. Extra Checks
- **Whatever the app needs from its own bundle** gets a line in the check at the start of `native_app.m`, so that a damaged or half-copied app says so and does not end without a word.
- **The borrowed project's own check scripts** (`engine/scripts/check_ci.py`, `regress.py`, `run_tool_tests.py`, `lint_c.py`, `.github/`) are not ours and partly broken. Never report their result as a check of Smash; `tools/check_app.sh` is the judge.
- **A new game version:** after unpacking it, `rg '^\[RED\]' build/step1/logs/extract_*.log` must find nothing (a set of manual pages that could not be read is otherwise replaced by the old one, and the step ends well).
- **Key leak check:** `.venv/bin/python tools/check_no_keys.py <path> ...` (also base64, spaced and packed forms, packed files in a tar and names of files; its last line names what it could not look into; exit 2 when a file or folder could not be read). `--git <repository>` looks through a whole history, deleted files too: with the real keys only after the player's yes.
- **Smash's saves never get a failure back:** after a refused Commit Smash ends itself; after a failed write it plays on and later writes only what has changed since, so the next save would be mixed from two states. So every call of `hle_fs.c` that changes the save waits and tries again until the Mac can do it. `t_fs` section 14, in the gate, plays through a full disk at the start, in a write and in a Commit.
- **A save folder changed by hand while Smash runs:** what the game changes goes only onto a copy of the folder it read (found by its number, wherever it was moved; a link to a disk without such numbers, as exFAT, is copied whole into Smash's own folder before the game reads any of it, and Smash waits if that fails), and only a folder known by its number as Smash's own older save is deleted; anything else found in the save's place is kept as `Progress (put there while playing <time>)`. **A name is no proof that something is Smash's:** all it makes for a save lies in one folder of its own, `Progress.work-<that folder's own macOS number>`, and only there does it clear anything. It reaches that folder by the number too, so another one put in its place while Smash runs is neither published nor cleared; the next start clears it, also what a cut-off swap left in it. Start copies are counted, taken for the same save and removed only when their note names their own number and they hold exactly what it was written for, nothing more; for that they are read at each start (about 5 ms for 8 MB, up to ten of them when a new copy is made). Logs and `Progress.size` carry a mark with their own number (`ss_mark`); anything else under a name that Smash needs, `Progress.lock` too, is renamed `... (put aside <time>)`, and if that fails it stays and Smash goes on without its own. The logs of the version before have no mark, so the first start puts them aside once. `t_fs_orders`, in the gate (some 30 s), puts every event before every step that it can matter to (also another folder in the work folder's place), and a save, a file and a link under every name Smash uses or once used; after a change to `hle_fs.c` or `save_sync.c` run `t_fs_orders all` (some minutes). A wrong order is played again with its log by `t_fs_orders one <start> <script> <step>:<event> ...`, the numbers as it printed them.
- **Frame ghost / flicker check:** `.venv/bin/python tools/ghosts.py <shots_dir> <prefix>` (pictures made by `fight_pictures.sh` or `menu_pictures.sh`; a run counts only when it does not say "too few")
- **Simulation double-step check:** `.venv/bin/python tools/double_steps.py <fight.tsv>` (finds about nine in ten single double steps: a motion that changes its own speed in that moment hides one. It cannot see a game that takes two steps for every picture all along; that one misses refreshes, which `every_refresh.py` counts)
- **Heavy 8-player stages:** `./tools/heavy_stages.sh <name> <stage...>` (verifies 8 fighters + 0 missed refreshes + GPU time)
- **Old against new, eight players (`tools/compare_eight.sh`, some 4 minutes, alone on the Mac):** the same eight set fighters, dice and presses on both builds, screen kept awake, no picture during the fight. It first proves from both logs that the fights match, and otherwise prints `NOT COMPARABLE` with the reasons and no timing (exit 3).
  ```zsh
  "$HOME/bin/build-lock.zsh" \
    --exclusive --wait 3600 -- ./tools/compare_eight.sh "app/Super Smash Bros. Ultimate.app" "build/app-final/Super Smash Bros. Ultimate.app"
  ```
  Two runs already made: `.venv/bin/python tools/compare_eight.py <old run> <new run>` (it needs their `shots/eight-picked.png`; the kept runs of 23 and 24 Dec lost theirs in the cleanup of 26 Dec and are all `NOT COMPARABLE` now, the verdicts of then are in `work/logs`). Who was picked is read off the picture before each fight (`compare_eight.py --picks <run>`, against `eight_picks.txt` in `tools` (not in the public copy: made from pictures of your own game)); after a wrong pick the game is started again, three times at most, and then it stops as `NOT COMPARABLE`. With nobody at the Mac: `./tools/live_check.sh --only c`.
- **One build or test by hand (`tools/run_capped.py [--small] [--gb N] <command ...>`):** waits until the Mac is calm, takes its turn in the build lock (`--small`: what runs on one core) and ends the command above 6 GB.
- **Help and notice pages (in the gate only with `--release`):** after a change to `hle_web.c` or `web_apple.m`, `./tools/test_web_pages.sh` (about a minute, no game, no window, no sound; through the big line, as it runs four at a time).
- **A repaired fault** gets its test into the gate and its line into `tools/past-faults.tsv`.
- **Threads that get in each other's way (not in the gate, but for the saves):** after a change to `hle_hid.c`, `haptics_apple.m` or a controller reader, `t_hid_tsan` and `tsan-run-pads` in `engine/dm/host/tests`.
- **Which graphics tests by hand** (`engine/dm/gfx/tests`, `make check_<test>`), beside the gate's:
  | Changed | Run |
  |---|---|
  | when a picture goes out (`nvn_link_*.h`, `metalDisplayLink`) | `t_link_ticks`, `t_link_latch_cb`, `t_link_latch`, `t_link_drain` |
  | halfway pictures (`nvn_inbetween.inc`) | `t_inbetween` |
  | recording commands (`hle_nvn.c`) | `t_nvn`, `t_cmd_memory` |
  | shared memory of pictures, waiting between drawings (`ad_*`) | `t_alias_scope`, `t_perf_order` |
  | buffers and uniform blocks | `t_vbuf`, `t_sb_snap`, `t_ubp_running`, `t_invalidate_sync` |
  | finding finished pipelines (`nvn_pso_*`) | `t_pso_skey`, `t_hmap`, `t_scan_cache`, `t_final_refused` |
- **One engine test by hand with ASan+UBSan:** always into an empty folder of its own (`B=/private/tmp/<name>`), or `make asan`. In the usual `build` folder `SAN=` does not rebuild what is there, and the old plain program runs.
- **Full rebuild (serialized, requires ≥ 100 GB free).** Into `build/app-final`, never over the approved `app/Super Smash Bros. Ultimate.app` (`make_app.sh` refuses `app/` and `Desktop/Games`; only `install_app.sh` puts an app there, after the reviewer's approval of that exact version per `AGENTS.md`):
  ```zsh
  "$HOME/bin/build-lock.zsh" \
    --slot --wait 3600 -- zsh -c './tools/make_native.sh && ./tools/make_app.sh "$PWD/build/app-final" && ./tools/check_app.sh --release "build/app-final/Super Smash Bros. Ultimate.app"'
  ```
  When a patch of the game's code (`engine/dm/games/01006A800016E000/patches.py`, `engine/dm/tools/sdk_patches.py`) or the rewriter (`patch_nso.py` there and what it loads) has changed, first make the game's code again, otherwise the change is not in the app and the gate fails with `game's patches`. Always all 101 modules in one run, in a new folder; the old one stays beside it (some 10 minutes; **not tried with the real rewriter yet**: with nothing changed, all modules have to come out byte for byte as they are):
  ```zsh
  "$HOME/bin/build-lock.zsh" --slot --wait 3600 -- ./tools/rewrite_code.sh
  ```
  It ends with `NOT DONE` and changes nothing when a module fails or the numbers are not the known ones (`tools/check_made.py`); numbers that changed on purpose are changed there, with the reason in the commit.
  Never run `patch_nso.py` into `build/engine/patched4k` itself: half a run leaves new code with old tables, and one module alone leaves the others old.
  Only after `PASS: every check` and the reviewer's approval of exactly that version (`AGENTS.md`, "Testing and review"; no further question to the player):
  1. **Backup: the whole app,** not only its program: `B="build/app-backup-$(date +%Y-%m-%d-%H%M)"; mkdir "$B" && cp -Rcp "app/Super Smash Bros. Ultimate.app" "$B/"` (a clone, takes no room at first; a folder that is there already is refused, as a second app copied into it would mix with the first), then the SHA-1 of the program and `codesign --verify --strict` **of the copy**, `"$B/Super Smash Bros. Ultimate.app"`. The two together prove every file. When `Desktop/Games/Smash.app` differs from `app/`, a backup of it too.
  2. **Find every file that differs** between the installed app and the new one, and put in only those, each with its own time (`cp -cp` beside it, then `mv`). Copying the whole new app makes macOS check it all again, some 85 s at the next start. `tools/install_app.sh` expects the candidate in `build/app` and a whole, verified copy of the installed version in the folder its `BACK` names (now `build/app-backup-before-smooth/Super Smash Bros. Ultimate.app`). Reconcile those paths, both program hashes and the list of changed files with the reviewed build. Rehearse on two clones with `--try` first. The installer checks the release signature before changing either app. Restore puts back the verified backup’s program, name, seal and bundled Controller Helper. The shared copy in Application Support stays in place.
  3. Both apps: SHA-1, `codesign --verify --strict`, `--bundle-only`. Then update `work/handoff.md` and add the release to `work/worklog.md`.
  - **Going back means all the files that were changed,** from the backup: `./tools/install_app.sh restore` in the project's folder (some 25 s, Smash closed, after the player's yes). The program alone would not do: its signature belongs to the seal and the shader library of its own version, so macOS would find the app damaged. The backups up to 24 Dec hold only the program: to go back that far, put it into the whole app of `app-backup-before-menus` in a new folder, sign it again as `make_app.sh` does, and check it before it is used.
  (From the rebuild until then the gate rightly fails on `app/Super Smash Bros. Ultimate.app`: it is not the engine's program of now.)
  The sweep's test app is a step of its own, only when a sweep is planned: `./tools/make_sweep.sh`.

## 4. A new big macOS (28), and any macOS update
- **After every macOS update, before the next game night:** `./tools/check_macos.sh` (some seconds, no game, no window). `PASS`: macOS still takes the installed app's 83 archives and, from `player.bin`, its own programs and the pipeline that draws to the screen. `FAIL`: do not start Smash; it would end at its first picture. Then one normal start with `tools/app_run.sh`, whose log must say `83 of 83 files` and `0 not there`.
- Small updates (27.x) are expected to pass; **macOS 28 is expected to refuse all 83**, because the files are made for one big version. Do not install it before there is time for the steps below.

**What is made once, and what it takes to make it again**

| Part | Today | Made by | Needed again when |
|---|---|---|---|
| Game's code | 101 modules, `build/engine/patched4k` | `tools/rewrite_code.sh`, some 10 minutes (section 3) | the rewriter or a patch changes |
| Shaders | 35,012, `build/step1/shader/cache/b-14a987267e99.img` | steps S below, some 6 minutes | a file in `FILES` (`engine/dm/gfx/tools/dmsh_chain.py`) changes. **Not** for a new macOS |
| Pipelines | 81,790 in 83 archives, `build/final/pso-full` | step 1, 4 to 7 minutes | a new big macOS, or new shaders |

**First, before macOS or Xcode is updated and before any of these steps**, keep what there is (clones: they take no room at first, but do not help against a broken disk):
```zsh
cd "$HOME/Desktop/Projects/Smash Native"; B="build/before-$(date +%Y-%m-%d-%H%M)"; mkdir "$B" && cp -Rcp build/final build/step1 build/engine/patched4k build/native "app/Super Smash Bros. Ultimate.app" "$B/"
L="$HOME/bin/build-lock.zsh"; export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
```
- `build/step1` cannot be made again quickly: it holds the only library with the shaders' text, the shader store (`shader/cache/cas-14a987267e99.db`) and the shader map (`profile/`). Never tidy it away, and never run `tools/build_step1.sh` on it (the script refuses: it takes only a new or empty folder, or its own).
- Never make the app's pipelines with `pso_offline.py` by itself: `tools/finish_pipelines.py` is the one that refuses a set with pipelines missing.
- Never renew `dmsh_chain.lock` because of a new Xcode: it is one of the `FILES`, so every shader would get a new version. A newer compiler is accepted as it is.
- Installing macOS, Xcode or its Metal tools needs the player's yes. Afterwards `xcrun metal --version` and `xcrun metal-tt -version` must both answer; if not: `xcodebuild -downloadComponent MetalToolchain`.

**A new big macOS: the pipelines again. Not tried yet.** Everything goes into a new folder; `build/final` stays as it is (`finish_pipelines.py` refuses it):
```zsh
N="$PWD/build/final-macos28"; mkdir -p "$N/host"; cp -c build/final/{list-1.tsv,skeletons.bin,copies.tsv} "$N/"
# 0. the development program of today's sources: step 1 asks it which pipelines the game wants, and does not look how old it is
"$L" --slot --wait 3600 -- ./tools/make_engine.sh
rg 'HOST_MSL_COMPILER "none"' engine/dm/host/gen/msl-macosx/host_msl_gen.h    # must find nothing: otherwise Apple's Metal tools did not answer and the player has no shaders of its own, though the step ended well
# 1. the pipelines. Made for the macOS this runs on; OSMIN=28.0 in front names another. Its first line says which; the last must say "81790 of 81790"
"$L" --slot --wait 3600 -- .venv/bin/python tools/finish_pipelines.py "$N/list-1.tsv" "$N/work" "$N/pso-full" && .venv/bin/python tools/check_made.py pipelines "$N/pso-full"
# 2. the small texture copies macOS needs a program for
"$L" --slot --wait 3600 -- ./tools/copy_kinds.sh "$N/copies.tsv"
# 3. the player's own pipelines: a run of the development program that keeps every one it can ask for. IT OPENS THE GAME (silent, in a window, own folder); the file must not be there yet
FINAL="$N" ./tools/final_run.sh host-pso DM_HOST_PSO_ALL=1 DM_HOST_PSO_OUT="$N/host/player.bin"
grep "own pipelines" build/runs/host-pso/host.log    # wait for "all of them kept" (Dec 2026: 69 kinds of passes, 56 kernels, 297 pipelines in all), with no [RED] among these lines; then:
./tools/end_runs.sh
# 4. pack and judge with the new set (the small shader library is made beside it, in build/final-macos28-shaders)
"$L" --slot --wait 3600 -- env FINAL="$N" zsh -c './tools/make_native.sh && ./tools/make_app.sh "$PWD/build/app-final" && ./tools/check_app.sh --release "build/app-final/Super Smash Bros. Ultimate.app"'
./tools/check_macos.sh "build/app-final/Super Smash Bros. Ultimate.app"
```
- If step 1 cannot read the old shader library, nothing is lost: make the shaders again (S), then start here again.
- If `check_macos.sh` or the app says that macOS keeps a thread's slots differently: `emit_slot_addr` in `engine/dm/tools/patch_nso.py` has to follow, then the game's code again (section 3).
- A new macOS translates even unchanged shaders for the chip anew: run `work/prompt suite 2026-12-27/runs/4-checks/float_to_int.swift` once (how: its top; no window, exit 0 means the same as the Switch).
- Then a live run (`83 of 83 files`, `0 not there`), a fight, and the reviewer, as for any release. `make_app.sh` writes the macOS the set was made for into the app as its lowest one. Afterwards `FINAL` has to be set for every later build, or the new folder takes the place of `build/final` (keep the old one under another name).

**S. The shaders again. Not tried this way yet.** Only for a proven fault in a locked file, on a branch of its own, with the reviewer's approval. No console keys and no game files are needed: the split shaders are in `build/step1/shader/pkg`. (A repair in the translator's C# also needs that rebuilt first, `engine/dm/tools/native_tools.sh`: it needs the .NET SDK and downloads packages, so the player's yes.)
```zsh
G=01006A800016E000; S="$PWD/build/step1-new"; [ ! -e "$S" ] && cp -Rcp build/step1 "$S" && rm -f "$S"/shader/cache/*    # in the clone only: old pieces must not come back
.venv/bin/python engine/dm/gfx/tools/dmsh_chain.py --header; V=$(.venv/bin/python engine/dm/gfx/tools/dmsh_chain.py); echo $V    # the new version, now also in the engine
"$L" --slot --wait 3600 -- env DM_GAMES_DIR="$S/profile" DM_GAMES_FIRST=1 DM_GAME=$G DMSH_TARGETS=mac DMSH_TABLE_MEMO="$S/shader/cache" .venv/bin/python engine/dm/gfx/tools/own_compilers.py "$S/shader/pkg" "$S/shader/cache" > work/logs/shaders-new.log 2>&1
grep -E '^shaders [0-9]|^\[RED\]' work/logs/shaders-new.log    # one line, no [RED]: must say "shaders 35012: ok 35012"; the step ends well also when some failed
.venv/bin/python tools/check_made.py every-shader "$S/shader/cache/b-$V.img" "$S/profile/$G/shader_map.tsv"
.venv/bin/python tools/check_made.py texts "$S/shader/cache/cas-$V.db" build/step1/shader/cache/cas-14a987267e99.db    # names every shader whose Metal text is no longer today's: only the intended ones may be there (then write the new numbers into TEXTS)
for t in shader_map shader_pairs shader_facts; do cmp "build/step1/profile/$G/$t.tsv" "$S/profile/$G/$t.tsv"; done    # no difference
mv build/step1 build/step1-old && mv "$S" build/step1    # only after all checks
```
The new version has a new name, and the old one is written into `tools/finish_pipelines.py`, `make_app.sh`, `check_app.sh`, `install_app.sh` and `test_guards.sh` (`rg 14a987267e99 tools`): change them all. Then all pipelines, steps 0 to 4 above, with another name for `N`: the old ones belong to the old shaders.

**Counted at the end** (the gate does it): 101 modules, 35,012 shaders, 81,790 pipelines in 83 archives, 40,188 of 40,188 recorded rows.
**Going back:** what was there before lies in `build/before-...` or has kept its name with `-old`: rename it back, then make the program and the app again.

How today's `player.bin` was made, 22 Dec 2026, 12:37 AM, from that night's session log: step 3 with `build/final`, after deleting the file of an earlier try. Later engine versions have not made one again.
