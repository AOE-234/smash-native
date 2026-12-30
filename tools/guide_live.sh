#!/bin/zsh
# Run only on a free display. Isolated, silent native starts. No guide radio,
# controller listeners or changes to the app. --build stops before starting it.
# --animated uses the built probe once. --compare uses it three times: control, animated guide, control.
# The controls differ only by DM_NO_GUIDE. Each run has its own data folder.
set -eu -o pipefail
P="${0:A:h:h}"; cd "$P"
lock="$HOME/bin/build-lock.zsh"
report_frames() {
    awk '
      /^guide drawable 3840 x 2160 density 2.0$/ {density=1}
      /^guide closing images / {print; initial=$4}
      /^guide release / && NF==13 {
        print
        if($12>0)seen[$3]=1
        if($3==6 && $6==0 && $8==0 && $10==0)released=1
      }
      /^guide-frame / && NF==14 && $2<13.5 && $11>0 {
        i=int($2/4.5) "-" $3; n[i]++; samples++; last=$2
        period=1000/($11<120?$11:120)
        if($6>1.5*period)late[i]++
        if($14>1.5*period)miss[i]+=int($14/period+.5)-1
        phase=$5?"exit":$4==1?"controls":$4==2?"connect":"lineup"
        if($13>pause[phase])pause[phase]=$13
        if($14>target[phase])target[phase]=$14
        if($14>0)links++
        if($7>peak[i])peak[i]=$7
        if($13>outside[i])outside[i]=$13
        if($6>gap[i])gap[i]=$6
        paints[i]+=$10; pending[i]+=$12
      }
      END {
        if(!samples){print "No guide samples" > "/dev/stderr"; exit 1}
        for(i in n)print i,n[i],"ticks",late[i]+0,"late",miss[i]+0,"skipped targets",peak[i],"ms turn",outside[i],"ms outside",gap[i],"ms gap",paints[i],"paints",pending[i],"pending"
        for(p in pause)print p,pause[p],"ms outside max",target[p],"ms target gap max"
        if(!density || !initial || !seen[1] || !seen[3] || !seen[6] || !released || !links || last<13.4 || length(n)!=9 || length(pause)!=4){print "Incomplete guide trace" > "/dev/stderr";exit 1}
      }' "$1"
}
[[ ${1:-} != --report ]] || { report_frames "$2"; exit; }
if [[ ${1:-} == --compare || ${1:-} == --animated ]]; then
    exec "$lock" --exclusive --wait 3600 -- "$0" --inside "${1#--}"
fi
if [[ ${1:-} != --inside ]]; then
    (( $(df -k . | awk 'END {print $4}') >= 100000000 )) || exit 1
    "$lock" --slot --wait 3600 -- "$0" --inside build
    [[ ${1:-} == --build ]] && exit 0
    exec "$lock" --exclusive --wait 3600 -- "$0" --inside run
fi
if [[ $2 == build ]]; then
    cd engine/dm/host
    export PATH="$P/.venv/bin:$PATH"
    d=../../../build/engine/guide-timing
    mkdir -p "$d"
    awk '
      /^#include "ctrl_players_mac.h"/ {
          print "#include <stdatomic.h>"
          print "static _Atomic unsigned guide_paints; static _Atomic uint64_t guide_raster_ns;"
          print "#define CS_RASTER_DONE(t) (atomic_fetch_add(&guide_paints,1),atomic_fetch_add(&guide_raster_ns,(uint64_t)((CACurrentMediaTime()-(t))*1e9)))"
          hooks++
      }
      /^static void ui_turn\(double now\) {/ {
          print "#include \"guide_live.inc\""; print; print "    if(g_ui==UI_GUIDE && g_guide.phase==CG_OPEN){guide_sample(now);return;}"
          hooks++; next
      }
      /if \(CGSizeEqualToSize\(l.drawableSize, px\)\)/ { print "    px=CGSizeMake(3840,2160);"; hooks++ }
      /^static void pads_listen\(void\) {/ {print;print "    return;";hooks++;next}
      /^    hq_start\(\);/ {print "    return;";hooks++}
      /^ +guide_radio\(1\);/ {hooks++;next}
      /if \(g_ui == UI_GUIDE\) guide_radio\(ui_open/ {hooks++;next}
      {print}
      END {if(hooks!=7)exit 2}
    ' front_mac.m > "$d/front.m"
    # Replace just the front end in the native link. Keep the normal object and binary intact.
    cat > "$d/sample.mk" <<'MAKE'
include Makefile
probe := ../../../build/engine/guide-timing
$(probe)/front.o: $(probe)/front.m $(HOST_GEN_H)
	clang $(HOST_CFLAGS) -I. -I../../../tools -c $< -o $@
$(probe)/dmhost: $(subst $(OBJ_DIR)/host/front_mac.m.o,$(probe)/front.o,$(NATIVE_HOST)) $(NATIVE_GFX) $(NATIVE_OBJ) $(OBJ_DIR)/native/embed.o $(VPX_LIB) $(OPUS_LIB)
	clang $(HOST_CFLAGS) -o $@ $^ -lc++ $(HOST_FRAMEWORKS) $(shell cat $(EMBED)/link.flags)
MAKE
    make -s -f "$d/sample.mk" -j"${CARGO_BUILD_JOBS:-6}" GAME=01006A800016E000 EMBED=../../../build/native "$d/dmhost"
    codesign -f -s - -o runtime "$d/dmhost"
    exit 0
fi
unsetopt nounset
source tools/run_guard.sh
trap guard_end EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
LOCK_TRIES=1 guard_lock || exit 1
host="$P/build/engine/guide-timing/dmhost"
guard_program "$host" || exit 1
[[ "$host" -nt tools/guide_live.inc && "$host" -nt tools/guide_live.sh ]] || { echo "Rebuild the guide probe first"; exit 1; }
mode=$2
typeset -a times
trial() {
    local label=$1 off=$2 seconds=$3 r out log elapsed
    guard_free || exit 1
    r="guide-timing-$(date +%Y%m%d-%H%M%S)-$$-$label"; out="$P/build/runs/$r"; log="$out/host.log"
    guard_run "$out"
    tools/native_run.sh "$r" HOST=guide-timing DM_NO_GUIDE="$off" DM_SW2=0 DM_GUIDE_ASSETS="$P/assets/guide" || exit 1
    guard_took || exit 1
    guard_step sleep "$seconds" || exit 1
    guard_games || exit 1
    echo "$log"
    if [[ $mode == animated ]]; then report_frames "$log" || exit 1; return 0; fi
    elapsed=$(awk '/pipeline prepare: .*in .*workers/{for(i=1;i<=NF;i++)if($i=="in" && $(i+2)=="s")print $(i+1)}' "$log")
    [[ "$elapsed" == <->.<-> ]] || { echo "Missing pipeline time"; exit 1; }
    echo "$label pipeline preparation $elapsed s"
    times+=("$elapsed")
    if [[ $off == 0 ]]; then report_frames "$log" || exit 1; else
        grep -q 'front end: drawable 3840x2160' "$log" || exit 1
        if grep -Eq 'guide-frame|controller guide open' "$log"; then exit 1; fi
    fi
}
if [[ $2 == compare ]]; then trial before 1 10; fi
trial animated 0 23
if [[ $2 == compare ]]; then
    trial after 1 10
    awk -v a="$times[1]" -v b="$times[2]" -v c="$times[3]" 'BEGIN{printf "Guide minus mean control %+.3f s, controls %.3f and %.3f s\n",b-(a+c)/2,a,c}'
fi
