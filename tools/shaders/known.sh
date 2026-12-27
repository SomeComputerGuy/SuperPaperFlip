#!/bin/sh
# known.sh GX_REPLAY: makes the shaders of all known states (runtime/src/vk/gx_states.inc) for the app to bring along.
# After every change of gx.vert, gx.frag, gx_state.glsl, the list of states, or made_for(), kSources, read_part() or shader_id() in gx_pipelines.cpp: build
# gx_replay, run this, build again.
set -e
OUT=$(dirname "$0")/../../runtime/shaders/gx_known_shaders.zst
"$1" --write-shaders "$OUT.raw"
zstd -q -f -19 "$OUT.raw" -o "$OUT"
rm "$OUT.raw"
ls -l "$OUT"
