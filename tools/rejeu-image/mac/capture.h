// Lecture d'une capture compacte (capture-mac.patch) : la mémoire du jeu avance passe par passe.
#pragma once
#include <sys/mman.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "gcn_recompiler.h"
#include "ps4_gnm_capture.h"

constexpr uint64_t kBase = 0x1000000000ull, kSpan = 0x200000000ull, kPage16 = 16384;
struct Rec { uint32_t kind, pass, size, extra; uint64_t addr; size_t at; };
struct Capture {
    std::string dir;
    ps4gnm_capture::FrameRec frame;
    std::vector<uint8_t> flux;
    std::vector<Rec> recs;
    uint8_t* mem = nullptr;          // mem[a - kBase]
    std::vector<uint8_t> present;    // une page de 16 Kio vue ou non
    size_t next = 0;
    bool Open(const std::string& d) {
        dir = d;
        std::string err;
        if (!ps4gnm_capture::LoadFrame(d, &frame, &err)) return fprintf(stderr, "%s\n", err.c_str()), false;
        if (!ps4gnm_capture::ReadFile(d + "/flux.bin", &flux)) return false;
        for (size_t i = 0; i + 32 <= flux.size();) {
            uint32_t h[8];
            memcpy(h, &flux[i], 32);
            if (h[0] != 0x58554C46u || i + 32 + h[3] > flux.size()) return fprintf(stderr, "flux coupé à %zu\n", i), false;
            recs.push_back({h[1], h[2], h[3], h[6], h[4] | (uint64_t)h[5] << 32, i + 32});
            i += 32 + h[3];
        }
        mem = (uint8_t*)mmap(nullptr, kSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
        present.assign(kSpan / kPage16, 0);
        return mem != MAP_FAILED;
    }
    // Mémoire telle que la passe l'a lue
    void Advance(uint32_t pass) {
        for (; next < recs.size(); ++next) {
            const Rec& r = recs[next];
            if (r.kind == 3) continue;
            if (r.pass > pass || (r.pass == pass && r.kind == 2)) break;
            memcpy(mem + (r.addr - kBase), &flux[r.at], r.size);
            present[(r.addr - kBase) / kPage16] = 1;
        }
    }
    bool Has(uint64_t a, uint64_t n) const {
        if (a < kBase || a + n > kBase + kSpan) return false;
        for (uint64_t p = (a - kBase) / kPage16; p <= (a - kBase + n - 1) / kPage16; ++p) if (!present[p]) return false;
        return true;
    }
    static bool Read(void* c, uint64_t a, void* dst, uint64_t n) {
        const Capture* s = (const Capture*)c;
        if (!n || !s->Has(a, n)) return false;
        memcpy(dst, s->mem + (a - kBase), n);
        return true;
    }
};
