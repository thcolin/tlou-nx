# tissu.sh <uni|mil> : le tissu traduit, exécuté sur le processeur et comparé au Mac
T=~/orca/workspaces/tlou-nx/tlou-switch/tools/rejeu-image/outils; cp $T/tissu.h $T/tissu-principal.cpp t/tissu/
python3 $T/tissu.py glsl2-$1 t/tissu/$1.cpp; F=$(cd $1/flux/frame_*; pwd)
docker run --rm --cpus 6 -v $PWD:/e:ro -v $PWD/t/tissu:/w -v "$F:/f:ro" -w /w tlou-uam-build sh -c "g++ -std=c++20 -O1 -fpermissive -w $1.cpp tissu-principal.cpp -o $1 2>&1 | grep error | head -20; ./$1 /f /e/glsl2-$1/tissu.txt"
