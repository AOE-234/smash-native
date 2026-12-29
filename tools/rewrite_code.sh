#!/bin/zsh
# tools/rewrite_code.sh: all 101 modules of the game's code rewritten into a new folder, judged there (tools/check_made.py), and only then put in the place of the old ones, which stay beside them under a name with
# the date. For the day the rewriter or a patch changes (docs/verify.md). Never run patch_nso.py into build/engine/patched4k itself: half a run leaves new code with old tables, and the packed code is linked to it.
# Heavy, some 10 minutes: through the build lock. Ends with "NOT DONE" and changes nothing when a module fails or the numbers are not the known ones
P="${0:A:h:h}"; cd "$P" || exit 1; O=build/engine/patched4k; N="$O.new"; S=build/step1; T=engine/dm/tools; L=work/logs; py=.venv/bin/python
no() { echo "NOT DONE: $1; $O is as it was"; exit 1; }
unset DM_SWEEP_HOOK DM_PATCH_FRONT DM_EXEFS_PATCHES DM_GAMES_DIR; export DM_GAME="$P/engine/dm/games/01006A800016E000" PYTHONDONTWRITEBYTECODE=1
[ -e "$N" ] && no "$N is left from an earlier try: look at it, then delete it"
mkdir -p "$N" "$L" && cp $S/nro_v2031616/nro.tsv "$N/" || no "no new folder"
for f in $S/extract/v2031616/ExeFS/{main,sdk,subsdk0} $S/nro_v2031616/nro*.nro; do m="${${f:t}%.nro}"
  $py $T/patch_nso.py "$f" "$N" "$m" > "$L/rewrite-$m.log" 2>&1 || no "$m ($L/rewrite-$m.log)"
  grep -H '\[RED\]' "$L/rewrite-$m.log" && no "$m says red"; done
(cd $T && shasum -a 256 decomp.py jump_solver.py monolith_region.py native_c.py nso_match.py re_engine_region.py) >> "$N/build_src.sha256" || no "the sums"   # what the rewriter loads and does not list itself
$py tools/embed_code.py "$N" "$N/try" && $py tools/check_made.py code "$N" "$N/try/embed" $S/extract/v2031616/RomFS.img || no "the new code was not accepted"
rm -rf "$N/try"; old="$O-$(date +%Y-%m-%d-%H%M)"
[ ! -e "$old" ] && mv "$O" "$old" && mv "$N" "$O" && $py tools/embed_code.py "$O" build/native && { echo "done; the old code is in $old"; exit 0; }
echo "STOPPED HALF WAY: the old code is in $old, the new in $N or $O; put $old back as $O and run tools/embed_code.py $O build/native"; exit 1
