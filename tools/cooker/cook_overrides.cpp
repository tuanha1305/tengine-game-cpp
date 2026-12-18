#include "cook_overrides.h"

#include <te/platform/platform.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace te::cook {

bool loadOverrides(const char* path, std::vector<NodeOverride>& out) {
    Vector<u8> bytes;
    if (!platform::readFile(path, bytes)) {
        TE_LOG_ERROR("cooker", "Khong doc duoc overrides '%s'", path);
        return false;
    }
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::istringstream in(text);
    std::string line;
    u32 lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream ls(line);
        std::string tok;
        if (!(ls >> tok) || tok[0] == '#') {
            continue;
        }
        if (tok != "node") {
            TE_LOG_WARN("cooker", "overrides:%u: bo qua '%s'", lineNo, tok.c_str());
            continue;
        }
        NodeOverride o;
        if (!(ls >> o.node)) {
            continue;
        }
        // ten node co the chua khoang trang ("XSZ_a (1)"): gop token cho den khi gap key=value hoac skip
        while (ls >> tok) {
            if (tok == "skip" || tok.find('=') != std::string::npos) {
                break;
            }
            o.node += " " + tok;
            tok.clear();
        }
        if (tok.empty()) {
            out.push_back(o);
            continue;
        }
        do {
            if (tok == "skip") {
                o.skip = true;
            } else if (tok.rfind("texture=", 0) == 0) {
                o.texture = tok.substr(8);
            } else if (tok.rfind("template=", 0) == 0) {
                o.tmpl = tok.substr(9);
            } else if (tok.rfind("layers=", 0) == 0) {
                std::string rest = tok.substr(7);
                for (int k = 0; k < 4 && !rest.empty(); ++k) {
                    const usize comma = rest.find(',');
                    o.layers[k] = rest.substr(0, comma);
                    rest = comma == std::string::npos ? std::string() : rest.substr(comma + 1);
                }
                o.splat = true;
            } else if (tok.rfind("tiling=", 0) == 0) {
                f32 t[4] = {16, 16, 16, 16};
                const int n = std::sscanf(tok.c_str() + 7, "%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3]);
                for (int k = n; k < 4 && n > 0; ++k) {
                    t[k] = t[n - 1];
                }
                o.tiling = {t[0], t[1], t[2], t[3]};
                o.hasTiling = n > 0;
            } else if (tok.rfind("color=", 0) == 0) {
                f32 c[4] = {1, 1, 1, 1};
                if (std::sscanf(tok.c_str() + 6, "%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3]) >= 3) {
                    o.color = {c[0], c[1], c[2], c[3]};
                    o.hasColor = true;
                }
            } else {
                TE_LOG_WARN("cooker", "overrides:%u: key khong biet '%s'", lineNo, tok.c_str());
            }
        } while (ls >> tok);
        out.push_back(o);
    }
    return true;
}

void applyOverrides(const std::vector<NodeOverride>& ov, const std::string& textureDir, ImportedScene& scene) {
    // dem so node dung moi mesh de clone khi can
    std::vector<u32> meshUsers(scene.meshes.size(), 0);
    for (const ImportedNode& n : scene.nodes) {
        if (n.mesh >= 0) {
            ++meshUsers[static_cast<usize>(n.mesh)];
        }
    }
    for (const NodeOverride& o : ov) {
        bool found = false;
        for (ImportedNode& n : scene.nodes) {
            if (n.name != o.node) {
                continue;
            }
            found = true;
            if (o.skip) {
                n.mesh = -1;
                continue;
            }
            if (n.mesh < 0) {
                continue;
            }
            usize mi = static_cast<usize>(n.mesh);
            if (meshUsers[mi] > 1) { // clone de khong anh huong node khac
                ImportedMesh copy = scene.meshes[mi];
                copy.name += "_" + o.node;
                scene.meshes.push_back(std::move(copy));
                --meshUsers[mi];
                meshUsers.push_back(1);
                mi = scene.meshes.size() - 1;
                n.mesh = static_cast<i32>(mi);
            }
            ImportedMaterial m;
            m.name = o.node + "_override";
            m.baseColor = o.hasColor ? o.color : float4{1, 1, 1, 1};
            m.forceTemplate = o.tmpl;
            auto loadImage = [&](const std::string& file) -> i32 {
                if (file.empty()) {
                    return -1;
                }
                ImportedImage img;
                img.name = file;
                const std::string full = textureDir + "/" + file;
                Vector<u8> bytes;
                if (!platform::readFile(full.c_str(), bytes)) {
                    TE_LOG_WARN("cooker", "overrides: khong doc duoc texture '%s'", full.c_str());
                    return -1;
                }
                img.encoded.assign(bytes.data(), bytes.data() + bytes.size());
                scene.images.push_back(std::move(img));
                return static_cast<i32>(scene.images.size() - 1);
            };
            m.baseColorImage = loadImage(o.texture);
            if (o.hasTiling) {
                m.splatTiling = o.tiling;
                m.hasTiling = true;
            }
            if (o.splat) {
                m.splat = true;
                m.splatTiling = o.tiling;
                for (int k = 0; k < 4; ++k) {
                    m.splatLayers[k] = loadImage(o.layers[k]);
                }
            }
            scene.materials.push_back(m);
            const i32 matIdx = static_cast<i32>(scene.materials.size() - 1);
            for (ImportedPrimitive& p : scene.meshes[mi].primitives) {
                p.material = matIdx;
            }
            TE_LOG_INFO("cooker", "override node '%s': texture=%s template=%s", o.node.c_str(),
                        o.texture.empty() ? "-" : o.texture.c_str(), o.tmpl.empty() ? "auto" : o.tmpl.c_str());
        }
        if (!found) {
            TE_LOG_WARN("cooker", "overrides: khong co node '%s'", o.node.c_str());
        }
    }
}

} // namespace te::cook
