#!/bin/bash
# Sur le Mac : tire du port Mac (GPL-2.0-or-later) le décodage des descripteurs, des registres et du pavage, sans Metal.
# Usage : gnm.sh <libSceGnmDriver du port Mac> <sortie>
set -e
G=$1; O=$2; mkdir -p "$O"
f=$G/ps4_gnm_resources.mm
a=$(grep -n '^} // namespace$' $f | head -1 | cut -d: -f1); b=$(grep -n '^MTLSamplerDescriptor\* MakeSamplerDescriptor' $f | cut -d: -f1)
c=$(grep -n '^// 3. Registers' $f | cut -d: -f1); d=$(awk -v s="$(grep -n '^void DecodeRenderState(' $f | cut -d: -f1)" 'NR>s && /^}/{print NR; exit}' $f)
{ printf '#include "ps4_gnm_resources.h"\n#include "metal_constantes.h"\n#include <math.h>\n#include <string.h>\n#include <algorithm>\nnamespace ps4gnm {\n'
  sed -n "$((a+1)),$((b-1))p" $f; sed -n "$((c+2)),${d}p" $f; sed -n '/^void SetRegDefaults(/,/^}/p' $G/ps4_gnm_draw.mm; echo '} // namespace ps4gnm'; } > "$O/gnm.cpp"
{ echo '#import <Metal/Metal.h>'; echo '#include <cstdio>'; echo 'int main() {'
  grep -oE '\bMTL[A-Z][A-Za-z0-9_]+' "$O/gnm.cpp" | sort -u | while read n; do echo "printf(\"constexpr unsigned $n = %u;\\n\", (unsigned)$n);"; done; echo '}'; } > "$O/k.mm"
# un nom de type ou de commentaire n'est pas une constante : on retire ce que le compilateur refuse
while ! e=$(clang++ -std=c++17 -framework Metal -framework Foundation "$O/k.mm" -o "$O/k" -ferror-limit=0 2>&1); do
  l=$(echo "$e" | grep -oE 'k\.mm:[0-9]+' | cut -d: -f2 | sort -un | sed 's/$/d/'); [ -n "$l" ] || { echo "$e"; exit 1; }
  echo "$l" | sed -i '' -f - "$O/k.mm"
done
{ printf '#pragma once\ntypedef unsigned MTLPixelFormat, MTLVertexFormat, MTLTextureType, MTLBlendFactor, MTLBlendOperation, MTLCompareFunction, MTLStencilOperation, MTLSamplerAddressMode, MTLSamplerMinMagFilter, MTLSamplerMipFilter, MTLSamplerBorderColor, MTLPrimitiveType;\n'; "$O/k"; } > "$O/metal_constantes.h"; rm "$O/k" "$O/k.mm"
sed -i '' '/^static MTLTextureSwizzle /,/^}/d; /^MTLTextureSwizzleChannels /,/^}/d' "$O/gnm.cpp"
printf '#define DISPATCH_APPLY_AUTO 0\ntemplate <class C, class F> static void dispatch_apply_f(size_t n, int, C* c, F f) { for (size_t i = 0; i < n; i++) f((void*)c, i); }\n' >> "$O/metal_constantes.h"
cp $G/ps4_gnm_resources.h $G/ps4_gnm_capture.h $G/ps4_gnm_membudget.h "$O/"
sed -i '' '/MipCopySourceView/d' "$O/ps4_gnm_resources.h"
sed -i '' 's/@available([^)]*)/true/' "$O/gnm.cpp"
