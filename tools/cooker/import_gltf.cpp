#include "import_gltf.h"

#include <te/platform/platform.h>

#include <cgltf.h>

#include <cstring>

namespace te::cook {

namespace {

const char* stemOf(const char* path, std::string& out) {
    const char* s = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            s = p + 1;
        }
    }
    out = s;
    const usize dot = out.rfind('.');
    if (dot != std::string::npos) {
        out.resize(dot);
    }
    return out.c_str();
}

std::string dirOf(const char* path) {
    std::string d = path;
    const usize slash = d.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : d.substr(0, slash + 1);
}

bool readAccessorFloats(const cgltf_accessor* acc, usize comps, std::vector<f32>& out) {
    if (!acc) {
        return false;
    }
    out.resize(acc->count * comps);
    const cgltf_size n = cgltf_accessor_unpack_floats(acc, out.data(), out.size());
    return n == out.size();
}

void readPrimitive(const cgltf_primitive& p, const cgltf_data* data, ImportedPrimitive& out, bool& skinned) {
    const cgltf_accessor* pos = nullptr;
    const cgltf_accessor* nrm = nullptr;
    const cgltf_accessor* uv0 = nullptr;
    const cgltf_accessor* col = nullptr;
    const cgltf_accessor* jnt = nullptr;
    const cgltf_accessor* wgt = nullptr;
    for (cgltf_size a = 0; a < p.attributes_count; ++a) {
        const cgltf_attribute& at = p.attributes[a];
        switch (at.type) {
        case cgltf_attribute_type_position: pos = at.data; break;
        case cgltf_attribute_type_normal: nrm = at.data; break;
        case cgltf_attribute_type_texcoord:
            if (at.index == 0) uv0 = at.data;
            break;
        case cgltf_attribute_type_color:
            if (at.index == 0) col = at.data;
            break;
        case cgltf_attribute_type_joints:
            if (at.index == 0) jnt = at.data;
            break;
        case cgltf_attribute_type_weights:
            if (at.index == 0) wgt = at.data;
            break;
        default: break;
        }
    }
    if (!pos) {
        return;
    }
    std::vector<f32> tmp;
    readAccessorFloats(pos, 3, tmp);
    out.positions.resize(pos->count);
    for (usize i = 0; i < pos->count; ++i) {
        out.positions[i] = {tmp[i * 3], tmp[i * 3 + 1], tmp[i * 3 + 2]};
    }
    if (nrm && nrm->count == pos->count && readAccessorFloats(nrm, 3, tmp)) {
        out.normals.resize(nrm->count);
        for (usize i = 0; i < nrm->count; ++i) {
            out.normals[i] = {tmp[i * 3], tmp[i * 3 + 1], tmp[i * 3 + 2]};
        }
    }
    if (uv0 && uv0->count == pos->count && readAccessorFloats(uv0, 2, tmp)) {
        out.uv0.resize(uv0->count);
        for (usize i = 0; i < uv0->count; ++i) {
            out.uv0[i] = {tmp[i * 2], tmp[i * 2 + 1]};
        }
    }
    if (col && col->count == pos->count) {
        const usize comps = cgltf_num_components(col->type);
        if (readAccessorFloats(col, comps, tmp)) {
            out.colors.resize(col->count);
            for (usize i = 0; i < col->count; ++i) {
                out.colors[i] = {tmp[i * comps], tmp[i * comps + 1], tmp[i * comps + 2],
                                 comps == 4 ? tmp[i * comps + 3] : 1.0f};
            }
        }
    }
    if (jnt && wgt && jnt->count == pos->count && wgt->count == pos->count) {
        out.joints.resize(pos->count * 4);
        out.weights.resize(pos->count * 4);
        cgltf_uint j[4];
        for (cgltf_size i = 0; i < pos->count; ++i) {
            cgltf_accessor_read_uint(jnt, i, j, 4);
            for (int k = 0; k < 4; ++k) {
                out.joints[i * 4 + static_cast<usize>(k)] = static_cast<u8>(j[k] > 255 ? 255 : j[k]);
            }
            cgltf_accessor_read_float(wgt, i, &out.weights[i * 4], 4);
        }
        skinned = true;
    }
    if (p.indices) {
        out.indices.resize(p.indices->count);
        for (cgltf_size i = 0; i < p.indices->count; ++i) {
            out.indices[i] = static_cast<u32>(cgltf_accessor_read_index(p.indices, i));
        }
    } else {
        out.indices.resize(pos->count);
        for (usize i = 0; i < pos->count; ++i) {
            out.indices[i] = static_cast<u32>(i);
        }
    }
    if (p.material) {
        out.material = static_cast<i32>(p.material - data->materials);
    }
}

void appendNode(const cgltf_data* data, const cgltf_node* node, i32 parent, ImportedScene& out) {
    ImportedNode n;
    n.name = node->name ? node->name : "";
    f32 m[16];
    cgltf_node_transform_local(node, m); // column-major
    const float4x4 m44{{m[0], m[1], m[2], m[3]}, {m[4], m[5], m[6], m[7]}, {m[8], m[9], m[10], m[11]},
                       {m[12], m[13], m[14], m[15]}};
    n.local = float3x4::fromFloat4x4(m44);
    n.parent = parent;
    n.mesh = node->mesh ? static_cast<i32>(node->mesh - data->meshes) : -1;
    n.skin = node->skin ? static_cast<i32>(node->skin - data->skins) : -1;
    out.nodes.push_back(n);
    const i32 self = static_cast<i32>(out.nodes.size() - 1);
    out.nodeRemap[static_cast<usize>(node - data->nodes)] = self;
    for (cgltf_size c = 0; c < node->children_count; ++c) {
        appendNode(data, node->children[c], self, out);
    }
}

} // namespace

bool importGltf(const char* path, ImportedScene& out) {
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    cgltf_result r = cgltf_parse_file(&opt, path, &data);
    if (r != cgltf_result_success) {
        TE_LOG_ERROR("cooker", "cgltf_parse_file('%s') = %d", path, static_cast<int>(r));
        return false;
    }
    r = cgltf_load_buffers(&opt, data, path);
    if (r != cgltf_result_success) {
        TE_LOG_ERROR("cooker", "cgltf_load_buffers('%s') = %d", path, static_cast<int>(r));
        cgltf_free(data);
        return false;
    }
    stemOf(path, out.name);
    const std::string dir = dirOf(path);

    // images
    out.images.resize(data->images_count);
    for (cgltf_size i = 0; i < data->images_count; ++i) {
        const cgltf_image& img = data->images[i];
        ImportedImage& o = out.images[i];
        o.name = img.name ? img.name : "";
        if (img.buffer_view && img.buffer_view->buffer && img.buffer_view->buffer->data) {
            const u8* src = static_cast<const u8*>(img.buffer_view->buffer->data) + img.buffer_view->offset;
            o.encoded.assign(src, src + img.buffer_view->size);
        } else if (img.uri && std::strncmp(img.uri, "data:", 5) != 0) {
            std::string full = dir + img.uri;
            cgltf_decode_uri(full.data() + dir.size());
            Vector<u8> bytes;
            if (platform::readFile(full.c_str(), bytes)) {
                o.encoded.assign(bytes.data(), bytes.data() + bytes.size());
            } else {
                TE_LOG_WARN("cooker", "Khong doc duoc image '%s'", full.c_str());
            }
            if (o.name.empty()) {
                o.name = img.uri;
            }
        }
    }
    // materials
    out.materials.resize(data->materials_count);
    for (cgltf_size i = 0; i < data->materials_count; ++i) {
        const cgltf_material& m = data->materials[i];
        ImportedMaterial& o = out.materials[i];
        o.name = m.name ? m.name : ("material_" + std::to_string(i));
        o.doubleSided = m.double_sided != 0;
        o.alphaCutoff = m.alpha_cutoff;
        o.alphaMode = m.alpha_mode == cgltf_alpha_mode_mask    ? AlphaMode::Mask
                      : m.alpha_mode == cgltf_alpha_mode_blend ? AlphaMode::Blend
                                                               : AlphaMode::Opaque;
        const cgltf_texture* tex = nullptr;
        if (m.has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness& pbr = m.pbr_metallic_roughness;
            o.baseColor = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2],
                           pbr.base_color_factor[3]};
            tex = pbr.base_color_texture.texture;
        } else if (m.has_pbr_specular_glossiness) {
            const cgltf_pbr_specular_glossiness& sg = m.pbr_specular_glossiness;
            o.baseColor = {sg.diffuse_factor[0], sg.diffuse_factor[1], sg.diffuse_factor[2], sg.diffuse_factor[3]};
            tex = sg.diffuse_texture.texture;
        }
        if (tex && tex->image) {
            o.baseColorImage = static_cast<i32>(tex->image - data->images);
        }
    }
    // meshes
    out.meshes.resize(data->meshes_count);
    for (cgltf_size i = 0; i < data->meshes_count; ++i) {
        const cgltf_mesh& m = data->meshes[i];
        ImportedMesh& o = out.meshes[i];
        o.name = m.name ? m.name : ("mesh_" + std::to_string(i));
        for (cgltf_size p = 0; p < m.primitives_count; ++p) {
            if (m.primitives[p].type != cgltf_primitive_type_triangles) {
                TE_LOG_WARN("cooker", "'%s' primitive %u: topology %d bo qua (chi tam giac)", o.name.c_str(),
                            static_cast<unsigned>(p), static_cast<int>(m.primitives[p].type));
                continue;
            }
            ImportedPrimitive prim;
            bool skinned = false;
            readPrimitive(m.primitives[p], data, prim, skinned);
            if (prim.positions.empty()) {
                continue;
            }
            prim.debugName = o.name + "#" + std::to_string(p);
            if (skinned) {
                ++out.skinnedPrimitives;
            }
            o.primitives.push_back(std::move(prim));
        }
    }
    // nodes: tu scene mac dinh (hoac scene 0), DFS cha truoc con
    out.nodeRemap.assign(data->nodes_count, -1);
    const cgltf_scene* scene = data->scene ? data->scene : (data->scenes_count ? &data->scenes[0] : nullptr);
    if (scene) {
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
            appendNode(data, scene->nodes[i], -1, out);
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            if (!data->nodes[i].parent) {
                appendNode(data, &data->nodes[i], -1, out);
            }
        }
    }
    // skins: joints -> index node trong out.nodes, inverse bind
    out.skins.resize(data->skins_count);
    for (cgltf_size i = 0; i < data->skins_count; ++i) {
        const cgltf_skin& sk = data->skins[i];
        ImportedSkin& o = out.skins[i];
        o.name = sk.name ? sk.name : "";
        o.joints.resize(sk.joints_count);
        o.inverseBind.assign(sk.joints_count, float3x4::identity());
        for (cgltf_size j = 0; j < sk.joints_count; ++j) {
            o.joints[j] = sk.joints[j] ? out.nodeRemap[static_cast<usize>(sk.joints[j] - data->nodes)] : -1;
            if (sk.inverse_bind_matrices && j < sk.inverse_bind_matrices->count) {
                f32 m[16];
                if (cgltf_accessor_read_float(sk.inverse_bind_matrices, j, m, 16)) {
                    const float4x4 m44{{m[0], m[1], m[2], m[3]}, {m[4], m[5], m[6], m[7]}, {m[8], m[9], m[10], m[11]},
                                       {m[12], m[13], m[14], m[15]}};
                    o.inverseBind[j] = float3x4::fromFloat4x4(m44);
                }
            }
        }
        if (o.name.empty()) {
            // ten theo node mesh dung skin nay (de dat duong dan asset)
            for (const ImportedNode& n : out.nodes) {
                if (n.skin == static_cast<i32>(i)) {
                    o.name = n.name;
                    break;
                }
            }
            if (o.name.empty()) o.name = "skin_" + std::to_string(i);
        }
    }
    // animations: kenh T/R/S theo node
    out.animations.resize(data->animations_count);
    for (cgltf_size i = 0; i < data->animations_count; ++i) {
        const cgltf_animation& an = data->animations[i];
        ImportedAnimation& o = out.animations[i];
        o.name = an.name ? an.name : ("anim_" + std::to_string(i));
        for (cgltf_size c = 0; c < an.channels_count; ++c) {
            const cgltf_animation_channel& ch = an.channels[c];
            if (!ch.target_node || !ch.sampler || !ch.sampler->input || !ch.sampler->output) continue;
            ImportedChannel ic;
            switch (ch.target_path) {
            case cgltf_animation_path_type_translation: ic.path = AnimPath::Translation; break;
            case cgltf_animation_path_type_rotation: ic.path = AnimPath::Rotation; break;
            case cgltf_animation_path_type_scale: ic.path = AnimPath::Scale; break;
            default: continue; // weights (morph) bo qua
            }
            ic.interp = ch.sampler->interpolation == cgltf_interpolation_type_step          ? AnimInterp::Step
                        : ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline ? AnimInterp::CubicSpline
                                                                                             : AnimInterp::Linear;
            ic.node = out.nodeRemap[static_cast<usize>(ch.target_node - data->nodes)];
            if (ic.node < 0) continue;
            const usize comps = ic.path == AnimPath::Rotation ? 4u : 3u;
            if (!readAccessorFloats(ch.sampler->input, 1, ic.times)) continue;
            const usize perKey = ic.interp == AnimInterp::CubicSpline ? comps * 3 : comps;
            if (ch.sampler->output->count != ic.times.size() * (perKey / comps)) continue;
            if (!readAccessorFloats(ch.sampler->output, comps, ic.values)) continue;
            for (f32 t : ic.times) {
                if (t > o.duration) o.duration = t;
            }
            o.channels.push_back(std::move(ic));
        }
    }
    cgltf_free(data);
    return true;
}

} // namespace te::cook
