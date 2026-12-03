#!/bin/bash
# Host preview harness build — clang/clang++, no package install, no cmake.
# Usage: ./build.sh [after|before]
#   after  (default): link firmware/main/dashboard.{cpp,hpp} (current tree)
#   before          : link the dashboard (and its preview driver) from git commit $BEFORE_REF
#
# Output lives in $FW_WORK (default: firmware/build-preview, git-ignored; LVGL v9.5.0 is cloned there on first run)
#   $FW_WORK/preview/preview_<mode>            compiled binary
#   $FW_WORK/preview/<mode>_<scene>.png         rendered PNGs
set -euo pipefail
MODE="${1:-after}"
HERE="$(cd "$(dirname "$0")" && pwd)"
FW="$(cd "$HERE/../.." && pwd)"            # .../firmware
FW_WORK="${FW_WORK:-$FW/build-preview}"
OUT="$FW_WORK/preview"
LVGL="$FW_WORK/lvgl"
mkdir -p "$OUT"
if [[ ! -f "$LVGL/lvgl.h" ]]; then
  git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git "$LVGL"
fi

if [[ "$MODE" == "before" ]]; then
  REF="${BEFORE_REF:-d5700fd}"
  rm -rf "$FW_WORK/before_src"; mkdir -p "$FW_WORK/before_src"
  for f in $(git -C "$FW/.." ls-tree --name-only "$REF" firmware/main/ | grep '/dashboard'); do
    git -C "$FW/.." show "$REF:$f" > "$FW_WORK/before_src/$(basename "$f")"
  done
  # The preview driver must match that version's page list.
  git -C "$FW/.." show "$REF:firmware/tools/preview/preview_main.cpp" > "$FW_WORK/before_src/preview_main.cpp" 2>/dev/null \
    || rm -f "$FW_WORK/before_src/preview_main.cpp"
  # Its relative include would otherwise resolve to the current header through -I$HERE.
  [[ -f "$FW_WORK/before_src/preview_main.cpp" ]] && \
    sed -i.bak 's#"../../main/dashboard.hpp"#"dashboard.hpp"#' "$FW_WORK/before_src/preview_main.cpp"
  DASH_SRC="$FW_WORK/before_src/dashboard.cpp"
  DASH_INC="-I$FW_WORK/before_src -I$FW/core"
else
  DASH_SRC="$FW/main/dashboard.cpp"
  DASH_INC="-I$FW/main -I$FW/core"
fi

CXX="${CXX:-clang++}"
CC="${CC:-clang}"
# On macOS 26 the /usr/lib tapi stubs are broken for /usr/bin/clang; force the Xcode SDK
# we have (no package install required: macOS ships this once Xcode CLT is installed).
SDK="${PREVIEW_SDK:-$(xcrun -sdk macosx --show-sdk-path 2>/dev/null || true)}"
SYSROOT=()
if [[ -n "$SDK" && -d "$SDK" ]]; then SYSROOT=(-isysroot "$SDK"); fi
# PREVIEW_DEFS: extra -D flags for design comparisons, e.g. PREVIEW_DEFS=-DGTI_LOGO_COLOR=0xf33449
CXXFLAGS=(-std=c++17 -O1 -g -Wall -Wno-deprecated-declarations ${PREVIEW_DEFS:-}
          -fno-exceptions -fno-rtti
          "${SYSROOT[@]}"
          -I"$HERE" -I"$LVGL" -I"$LVGL/src" $DASH_INC
          -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE)
CFLAGS=(-std=c11 -O1 -g -Wno-deprecated-declarations
        "${SYSROOT[@]}"
        -I"$HERE" -I"$LVGL" -I"$LVGL/src"
        -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE)
LDFLAGS=("${SYSROOT[@]}" -lz)

OBJDIR="$FW_WORK/preview/obj_$MODE"
mkdir -p "$OBJDIR"

echo "[1/3] compiling LVGL ($LVGL)"
LV_SRCS=$(find "$LVGL/src" -name '*.c' \
          ! -path "*/drivers/*" \
          ! -path "*/others/*" \
          ! -path "*/libs/freetype/*" \
          ! -path "*/libs/libpng/*" \
          ! -path "*/libs/lodepng/*" \
          ! -path "*/libs/libjpeg_turbo/*" \
          ! -path "*/libs/tjpgd/*" \
          ! -path "*/libs/gif/*" \
          ! -path "*/libs/lottie/*" \
          ! -path "*/libs/rlottie/*" \
          ! -path "*/libs/ffmpeg/*" \
          ! -path "*/libs/qrcode/*" \
          ! -path "*/libs/barcode/*" \
          ! -path "*/libs/bmp/*" \
          ! -path "*/libs/tiny_ttf/*" \
          ! -path "*/libs/lz4/*" \
          ! -path "*/libs/lzma/*" \
          ! -path "*/libs/svg/*" \
          ! -path "*/libs/xml/*" \
          ! -path "*/libs/spng/*")
# Keep misc, core, display, draw, font, indev, layouts, themes, tick, widgets, stdlib, osal,
# debugging, libs/bin_decoder (image decoder lv_init calls unconditionally).
> "$OBJDIR/.manifest"
for f in $LV_SRCS; do
  o="$OBJDIR/$(echo "$f" | sed 's#/#_#g').o"
  echo "$o" >> "$OBJDIR/.manifest"
  # Rebuild on a newer source or a changed lv_conf.h (it switches widgets on and off).
  if [[ ! -f "$o" || "$f" -nt "$o" || "$HERE/lv_conf.h" -nt "$o" ]]; then
    "$CC" "${CFLAGS[@]}" -c "$f" -o "$o"
  fi
done

echo "[2/3] compiling dashboard + core + font + preview_main"
"$CXX" "${CXXFLAGS[@]}" -c "$DASH_SRC" -o "$OBJDIR/dashboard.o"
# Round-2 split: compile the per-page sidecars when they exist in the chosen tree.
DASH_DIR="$(dirname "$DASH_SRC")"
DASH_EXTRA_OBJS=()
for src in "$DASH_DIR"/dashboard_*.cpp; do
  side="$(basename "$src" .cpp)"
  # Design previews can replace only the boot scene without touching installed firmware.
  if [[ "$side" == "dashboard_boot" && -n "${PREVIEW_BOOT_SOURCE:-}" ]]; then
    src="$PREVIEW_BOOT_SOURCE"
  fi
  if [[ -f "$src" ]]; then
    "$CXX" "${CXXFLAGS[@]}" -c "$src" -o "$OBJDIR/$side.o"
    DASH_EXTRA_OBJS+=("$OBJDIR/$side.o")
  fi
done
"$CXX" "${CXXFLAGS[@]}" -c "$FW/core/engine.cpp"   -o "$OBJDIR/engine.o"
"$CXX" "${CXXFLAGS[@]}" -c "$FW/core/protocol.cpp" -o "$OBJDIR/protocol.o"
"$CXX" "${CXXFLAGS[@]}" -c "$FW/core/elm.cpp"      -o "$OBJDIR/elm.o"
"$CC"  "${CFLAGS[@]}"   -c "$FW/main/fonts/gti_digits_84.c" -o "$OBJDIR/gti_digits_84.o"
for size in 96 48; do
  "$CC" "${CFLAGS[@]}" -c "$FW/main/fonts/gti_digits_${size}.c" -o "$OBJDIR/gti_digits_${size}.o"
done
PREVIEW_SRC="$HERE/preview_main.cpp"
[[ "$MODE" == "before" && -f "$FW_WORK/before_src/preview_main.cpp" ]] && PREVIEW_SRC="$FW_WORK/before_src/preview_main.cpp"
"$CXX" "${CXXFLAGS[@]}" -c "$PREVIEW_SRC" -o "$OBJDIR/preview_main.o"

echo "[3/3] linking preview_$MODE"
"$CXX" "${CXXFLAGS[@]}" -o "$OUT/preview_$MODE" \
    "$OBJDIR/preview_main.o" "$OBJDIR/dashboard.o" \
    "${DASH_EXTRA_OBJS[@]+${DASH_EXTRA_OBJS[@]}}" \
    "$OBJDIR/engine.o" "$OBJDIR/protocol.o" "$OBJDIR/elm.o" \
    "$OBJDIR/gti_digits_84.o" "$OBJDIR/gti_digits_96.o" "$OBJDIR/gti_digits_48.o" \
    $(cat "$OBJDIR/.manifest") \
    "${LDFLAGS[@]}"
echo "built: $OUT/preview_$MODE"
