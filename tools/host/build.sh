#!/bin/sh
# Builds the game for this PC (Linux), for testing without a console: the same sources, with host.c and
# include/ in place of VitaSDK and vitaGL (EGL and desktop GL). Writes .host/sh2.
#   tools/host/build.sh [output]
set -e
cd "$(dirname "$0")/../.."
OUT=${1:-.host/sh2}
OBJ=.host/obj
mkdir -p "$OBJ" "$(dirname "$OUT")"
ls port/source/*.c port/source/vita/*.c port/source/game/view/*.c tools/host/host.c |
	OBJ=$OBJ xargs -P "$(nproc)" -I{} sh -c '${CC:-cc} -std=gnu17 -O1 -g -w -ffunction-sections -fdata-sections \
		-fno-strict-aliasing -D__vita__ -DSH2_VITA -DSH2_VERSION=\"host\" ${RELEASE:+-DSH2_RELEASE} -Itools/host/include -Iport/source \
		-c {} -o "$OBJ/$(echo {} | tr / _).o"'
${CC:-cc} $(ls port/source/*.c port/source/vita/*.c port/source/game/view/*.c tools/host/host.c | tr / _ | sed "s#.*#$OBJ/&.o#") \
	-Wl,--gc-sections -Wl,--wrap=main -lEGL -lGL -lm -lpthread -o "$OUT"
