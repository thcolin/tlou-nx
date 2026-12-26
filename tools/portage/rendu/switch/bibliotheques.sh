#!/bin/bash
# Dans l'image devkitpro/devkita64 : gcn-recompiler, SPIRV-Cross et le décodage GNM pour la Switch.
# Montages : /gcn (gcn-recompiler), /spirv-cross, /gnm (libSceGnmDriver du port Mac), /o (sortie).
set -e
P=/opt/devkitpro/devkitA64/bin/aarch64-none-elf-; X=/gcn/externals; mkdir -p /o/obj
A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -O2 -ffunction-sections -fdata-sections -D__SWITCH__ -DNDEBUG -w"
I="-I/gcn/include -I/gcn/src -I/gcn -I/o -I$X/fmt/include -I$X/magic_enum/include -I$X/boost -I$X/sirit/include -I$X/sirit/src -I$X/sirit/externals/SPIRV-Headers/include -I$X/sirit/externals/SPIRV-Headers/include/spirv/unified1 -DFMT_USE_NONTYPE_TEMPLATE_ARGS=0"
[ -f /o/gcn_build_id.h ] || echo '#define GCN_BUILD_ID "switch"' > /o/gcn_build_id.h
mkdir -p /o/boost; [ -f /o/boost/limits.hpp ] || echo '#include <limits>' > /o/boost/limits.hpp
un() { o=/o/obj/$(echo "$1" | tr / _).o; [ "$o" -nt "$1" ] && return; echo "$1"; ${P}g++ -std=gnu++23 $A $I $2 -c "$1" -o "$o"; }
export -f un; export P A I X
{ find /gcn/src/shader_recompiler -name '*.cpp'; ls $X/sirit/src/*.cpp $X/sirit/src/instructions/*.cpp; echo $X/fmt/src/format.cc
  echo /gcn/src/video_core/amdgpu/pixel_format.cpp; echo /gcn/src/compat/shim.cpp; echo /gcn/src/api/gcn_recompiler.cpp; echo /gcn/src/api/gcn_shader_cache.cpp; echo /gcn/src/api/gcn_spirv_geometry.cpp
  ls /spirv-cross/spirv_{cfg,cross,parser,cross_parsed_ir,glsl}.cpp; } | xargs -P "${1:-3}" -I{} bash -c 'un {} || { echo "ÉCHEC {}";  }'
rm -f /o/librendu-tiers.a; ${P}ar rcs /o/librendu-tiers.a /o/obj/*.o; ls -la /o/librendu-tiers.a
