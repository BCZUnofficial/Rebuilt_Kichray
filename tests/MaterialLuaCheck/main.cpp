#include <fstream>
#include <iomanip>
#include <iostream>
#include "xrCore.h"
#include "NativeWorldMaterialScripts.h"

namespace nm = native_world_material;

struct TestTextures : nm::TextureLookup {
    bool detailed;
    explicit TestTextures(bool value) : detailed(value) {}

    nm::TextureInfo Describe(const std::string&) const override {
        nm::TextureInfo info;
        if (detailed) {
            info.detail = "detail\\detail_grnd_grass";
            info.detail_scale = 3.25f;
        }
        return info;
    }
};

// Keep every field of the CPU recipe in source order. No padding or pointers
// enter the comparison and a sampler written twice retains both operations.
void write_material(std::ostream& out, const nm::Material& material) {
    for (const auto& e : material.elements) {
        out << "element " << e.priority << ' ' << e.strict_sorting << ' ' << e.emissive << ' '
            << e.distortion << ' ' << e.wallmark << ' ' << e.detail_scale << ' '
            << std::quoted(e.detail_identity) << ' ' << e.passes.size() << '\n';
        for (const auto& p : e.passes) {
            out << "pass " << std::quoted(p.vertex_shader) << ' ' << std::quoted(p.pixel_shader)
                << ' ' << unsigned(p.screen) << ' ' << std::quoted(p.screen_matrix) << '\n';
            const auto& s = p.state;
            out << "state " << s.fog << ' ' << s.z_test << ' ' << s.z_write << ' ' << s.blend
                << ' ' << s.alpha_test << ' ' << s.lighting << ' ' << unsigned(s.blend_source)
                << ' ' << unsigned(s.blend_destination) << ' ' << s.alpha_ref << '\n';
            for (const auto& t : p.samplers)
                out << "sampler " << std::quoted(t.name) << ' ' << std::quoted(t.texture) << ' '
                    << unsigned(t.address) << ' ' << unsigned(t.min_filter) << ' ' << unsigned(t.mip_filter)
                    << ' ' << unsigned(t.mag_filter) << ' ' << t.projective << '\n';
            for (const auto& op : p.source_operations)
                out << "op " << unsigned(op.kind) << ' ' << op.sampler << ' ' << op.a << ' '
                    << op.b << ' ' << op.c << ' ' << std::quoted(op.texture) << '\n';
        }
    }
}

bool run() {
    NativeWorldMaterialScripts scripts;
    for (int cycle = 1; cycle <= 2; ++cycle) {
        std::string error;
        if (!scripts.Load(error)) {
            std::cerr << error << '\n';
            return false;
        }
        std::ifstream names("names.txt");
        std::ofstream out(cycle == 1 ? "passes-1.txt" : "passes-2.txt", std::ios::binary);
        unsigned compiled = 0;
        std::string name;
        while (std::getline(names, name)) {
            const bool available = scripts.Has(name.c_str());
            out << "material " << std::quoted(name) << ' ' << available << '\n';
            if (!available) continue;
            for (bool detailed : {false, true}) {
                std::vector<std::string> textures = {"act\\act_stalker"};
                if (detailed) textures.push_back("lmap#1_1");
                nm::Material material;
                if (!scripts.Compile(name.c_str(), textures, TestTextures(detailed), material, error)) {
                    std::cerr << name << ": " << error << '\n';
                    return false;
                }
                out << "detail " << detailed << '\n';
                write_material(out, material);
                ++compiled;
            }
        }
        out.close();
        if (!names.eof() || !out || compiled == 0) return false;
        scripts.Unload();
        if (scripts.Has("clouds")) return false;
        std::cout << "material VM cycle " << cycle << " compiled " << compiled << " descriptions\n";
    }
    return true;
}

int main() {
    char library[MAX_PATH] = {};
    if (!GetModuleFileNameA(GetModuleHandleA("xrLua.dll"), library, sizeof(library))) return 1;
    std::cout << "xrLua " << library << '\n';
    Core._initialize("materialcheck", nullptr, TRUE, "fsgame.ltx");
    const bool ok = run();
    Core._destroy();
    return ok ? 0 : 1;
}
