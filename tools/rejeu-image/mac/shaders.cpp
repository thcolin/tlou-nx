// Étape A : compile chaque permutation d'étage de la capture en GLSL. Usage : shaders <frame_dir> <sortie>
#include <sys/stat.h>
#include "capture.h"
#include "glsl.h"
int main(int c, char** v) {
    Capture k;
    if (c < 3 || !k.Open(v[1])) return 1;
    mkdir(v[2], 0755);
    gcn_profile prof;
    ProfilMaxwell(&prof);
    gcn_set_log_level(5);
    std::map<std::pair<int, uint64_t>, std::vector<Etage*>> cache;
    int n = 0, rate = 0;
    FILE* f = fopen((std::string(v[2]) + "/liste.txt").c_str(), "w");
    for (auto& p : k.frame.passes) {
        k.Advance(p.index);
        if (!p.skipped.empty()) continue;
        std::vector<uint32_t> regs;
        std::string err;
        if (!ps4gnm_capture::LoadRegs(k.dir, p.regs_file, &regs, &err)) return fprintf(stderr, "%s\n", err.c_str()), 1;
        for (auto& s : p.stages) {
            const gcn_hw_stage hw = s.stage == "vs" ? GCN_HW_VS : s.stage == "ps" ? GCN_HW_PS : GCN_HW_CS;
            const gcn_sw_stage sw = hw == GCN_HW_VS ? GCN_SW_VERTEX : hw == GCN_HW_PS ? GCN_SW_FRAGMENT : GCN_SW_COMPUTE;
            gcn_runtime_info rt;
            gcn_runtime_info_from_regs(regs.data(), regs.size(), hw, sw, &prof, &rt);
            uint64_t code;
            uint32_t ud[16];
            gcn_stage_from_regs(regs.data(), regs.size(), hw, &code, ud);
            auto& l = cache[{hw, code}];
            Etage* e = nullptr;
            for (Etage* x : l) if (!x->sh || gcn_shader_is_compatible(x->sh, ud, &rt, Capture::Read, &k)) { e = x; break; }
            if (e) continue;
            e = new Etage;
            l.push_back(e);
            gcn_compile_desc d{};
            d.hw_stage = hw; d.sw_stage = sw; d.code_addr = code; d.runtime = &rt; d.profile = &prof;
            memcpy(d.user_data, ud, 64);
            d.read_guest = Capture::Read; d.read_ctx = &k;
            char msg[512] = "";
            const gcn_status st = gcn_compile(&d, &e->sh, msg, sizeof msg);
            const int num = n++;
            if (st != GCN_OK) { rate++; fprintf(f, "%d %s %llx ECHEC %s\n", num, s.stage.c_str(), (unsigned long long)s.pgm_hash, msg); e->sh = nullptr; continue; }
            gcn_shader_get_info(e->sh, &e->info);
            for (uint32_t i = 0; i < e->info.num_buffers; i++) e->buf.emplace_back(), gcn_shader_get_buffer(e->sh, i, &e->buf.back());
            for (uint32_t i = 0; i < e->info.num_images; i++) e->img.emplace_back(), gcn_shader_get_image(e->sh, i, &e->img.back());
            for (uint32_t i = 0; i < e->info.num_samplers; i++) e->smp.emplace_back(), gcn_shader_get_sampler(e->sh, i, &e->smp.back());
            const bool ok = VersGlsl(*e);
            rate += !ok;
            std::string types;
            for (auto& b : e->buf) types += "GFPQDSC"[b.type], types += b.is_written ? "w" : "";
            fprintf(f, "%d %s %llx %s buf=%s tex=%zu img=%zu att=%u flat=%u sub=%d lds=%u wg=%ux%ux%u null=%u guest=%d passe=%u\n", num, s.stage.c_str(), (unsigned long long)s.pgm_hash,
                    ok ? "ok" : e->erreur.c_str(), types.c_str(), e->unites.size(), e->stockage.size(), e->info.num_vertex_attribs, e->info.flatbuf_size_dw,
                    e->glsl.find("ubgroup") != std::string::npos, e->info.shared_memory_size, e->info.workgroup_size[0], e->info.workgroup_size[1], e->info.workgroup_size[2],
                    e->info.null_image_reads, e->info.uses_guest_memory, p.index);
            if (!ok) continue;
            char nom[64];
            snprintf(nom, sizeof nom, "/%04d.%s", num, hw == GCN_HW_VS ? "vert" : hw == GCN_HW_PS ? "frag" : "comp");
            FILE* g = fopen((v[2] + std::string(nom)).c_str(), "w");
            fwrite(e->glsl.data(), 1, e->glsl.size(), g);
            fclose(g);
        }
    }
    fclose(f);
    printf("%d étages, %d échecs\n", n, rate);
}
