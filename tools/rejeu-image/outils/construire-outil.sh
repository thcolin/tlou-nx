# Compile un outil de tools/rejeu-image/mac contre la copie de travail. Usage : construire-outil.sh convertir
set -e
E3=$(cd "$(dirname "$0")" && pwd); R=$HOME/orca/workspaces/tlou-nx/tlou-switch/tools/rejeu-image/mac
M=$E3/mac-src/3rdparty; G=$E3/mac-cap/runtime/modules/libSceGnmDriver; X=$M/gcn-recompiler/externals
I="-I$M/gcn-recompiler/include -I$M/gcn-recompiler/src -I$M/spirv-cross -I$G -I$E3/mac-cap/runtime/core -I$X/boost -I$X/fmt/include -I$X/magic_enum/include -I$X/sirit/include -I$X/sirit/externals/SPIRV-Headers/include -I$X/sirit/externals/SPIRV-Headers/include/spirv/unified1 -DGCN_HAVE_MSL -DFMT_HEADER_ONLY -idirafter $E3/olympus/third_party/deko3d/include"
mkdir -p $E3/outil; cd $E3/outil
[ -f cap.o ] || clang++ -std=c++20 -O2 $I -c $G/ps4_gnm_capture.cpp -o cap.o
clang++ -std=c++23 -O2 -g $I -c $R/glsl.cpp -o glsl.o &
clang++ -std=c++23 -O2 -g -w $I -x objective-c++ -fobjc-arc -c $R/$1.cpp -o $1.o & wait %1 && wait %2
clang++ $1.o glsl.o cap.o $G/ps4_gnm_resources.o $G/ps4_gnm_membudget.o $M/gcn-recompiler/libgcn_recompiler.a $M/spirv-cross/libspirv-cross.a -lz -framework Metal -framework Foundation -o $1
