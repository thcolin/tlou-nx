#!/bin/bash
# Compile empaqueter. Usage : construire.sh <copie du port Mac (mac-src)> <port Mac construit (mac-cap)> <sortie>
set -e
R=$(cd "$(dirname "$0")/.." && pwd); M=$1/3rdparty; G=$2/runtime/modules/libSceGnmDriver; X=$M/gcn-recompiler/externals
I="-I$M/gcn-recompiler/include -I$M/gcn-recompiler/src -I$M/spirv-cross -I$G -I$2/runtime/core -I$X/boost -I$X/fmt/include -I$X/magic_enum/include -I$X/sirit/include -I$X/sirit/externals/SPIRV-Headers/include -I$X/sirit/externals/SPIRV-Headers/include/spirv/unified1 -DGCN_HAVE_MSL -DFMT_HEADER_ONLY"
mkdir -p $3; cd $3
[ -f cap.o ] || clang++ -std=c++20 -O2 $I -c $G/ps4_gnm_capture.cpp -o cap.o
clang++ -std=c++23 -O2 -w $I -c $R/commun/glsl.cpp -o glsl.o & a=$!
clang++ -std=c++23 -O2 -g -w $I -c $R/mac/empaqueter.cpp -o empaqueter.o & b=$!
wait $a; wait $b
clang++ empaqueter.o glsl.o cap.o $G/ps4_gnm_resources.o $G/ps4_gnm_membudget.o $M/gcn-recompiler/libgcn_recompiler.a $M/spirv-cross/libspirv-cross.a -lz -framework Metal -framework Foundation -o empaqueter
