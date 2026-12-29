#!/bin/zsh
# tools/make_sweep.sh: the test app that plays a list of matches (build/sweep/Smash-Sweep.app, for tools/sweep_roster_stages.py). The same engine and files as the app that is played, with one more hook
# compiled in (hle_smash.c DM_SWEEP_HOOK) and one more gate in the game's code (patches.py). Everything of it stays in build/sweep; app/Smash.app, build/native and build/engine are not touched.
P="${0:A:h:h}"; W="$P/build/sweep"; G=01006A800016E000; L="$P/work/logs"; T="$P/engine/dm/tools"
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer PATH="$P/.venv/bin:$PATH"
room() { df -k / | awk 'END{printf "%.1f", $4 / 1048576}'; }
enough() { (( $(room) >= 30 )) || { echo "only $(room) GB free: stopped, 30 are needed"; exit 1; }; }
before=$(room); (( before >= 100 )) || { echo "only $before GB free: not started, 100 are needed"; exit 1; }; mkdir -p "$W"
# 1. The game's code with the extra gate: main is rewritten again when the rewriter, this game's patches or main have changed; the other modules are those of build/engine/patched4k
key=$(cat "$T"/*.py "$P/engine/dm/games/$G/patches.py" "$P/build/step1/extract/v2031616/ExeFS/main" | shasum -a 256 | cut -c1-64)
if [ "$(cat "$W/rw.key" 2>/dev/null)" != "$key" ]; then
  mkdir -p "$W/rw-main"; echo "rewriting the game's main module (some minutes)"
  DM_SWEEP_HOOK=1 DM_GAME="$P/engine/dm/games/$G" DM_REWRITE_J="${JOBS:-6}" nice -n 15 python "$T/patch_nso.py" "$P/build/step1/extract/v2031616/ExeFS/main" "$W/rw-main" main > "$L/sweep-rewrite.log" 2>&1 || { tail -5 "$L/sweep-rewrite.log" | cut -c1-300; exit 1; }
fi
[ "$(awk -F'\t' '$1 == "0x17880e8" && $2 == 32' "$W/rw-main/main.obs.tsv" | wc -l | tr -d ' ')" = 1 ] || { echo "[RED] the gate is not in the rewritten code"; exit 1; }
echo "$key" > "$W/rw.key"; mkdir -p "$W/rw"
for f in "$P"/build/engine/patched4k/*(.); do [[ ${f:t} == main.* ]] || [ "$W/rw/${f:t}" -nt "$f" ] || cp -c "$f" "$W/rw/${f:t}" || exit 1; done
for f in "$W"/rw-main/main.*(.); do cp -c "$f" "$W/rw/${f:t}" || exit 1; done
# 2. The program: every object of it apart from the played app's
python "$P/tools/embed_code.py" "$W/rw" "$W/native" || exit 1; enough
cd "$P/engine/dm/host" || exit 1
nice -n 15 make -s -k -j"${JOBS:-6}" GAME=$G SWEEP=1 OBJ_DIR=../../../build/sweep/obj NATIVE_BIN=../../../build/sweep/program EMBED=../../../build/sweep/native ../../../build/sweep/program > "$L/sweep-native.log" 2>&1; r=$?
grep -E "error:|rror [0-9]|ld: |warning:" "$L/sweep-native.log" | cut -c1-300 | head -20; [ $r = 0 ] || exit $r
strings -a "$W/program" | grep -q "DM_FIGHT_LIST" || { echo "[RED] the program has no hook"; exit 1; }
# 3. The app; then what only the build needed goes (it made it itself, and makes it again)
PROGRAM="$W/program" CODE="$W/native/code" "$P/tools/make_app.sh" "$W" Smash-Sweep local.player.smash.sweep || exit 1
rm -f "$W/program" "$W/obj/native/embed.o" "$W"/native/embed/*.patched.bin; enough
echo "build/sweep/Smash-Sweep.app: ready. Free on this disk: $before GB before, $(room) GB now"
