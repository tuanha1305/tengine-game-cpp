// Chung voi MaterialUbo. GLES yeu cau khoi uniform giong nhau giua cac stage.
layout(set = 1, binding = 2) uniform MaterialData {
    vec4 baseColor;
    vec4 params; // x = alpha cutoff (0 = khong test), y = unlit (1), z = khong co texture (1), w = splat (1) / nuoc (2)
    vec4 tiling; // splat: so lan lap UV moi lop; nuoc: x = chu ky song/m, y = toc do, z = bien do (m)
    vec4 params2; // x = lightmap (1 thuong, 2 event), y = mask (1), z = glow (1), w = wind (1)
    vec4 params3; // x = backdrop (1), y = skybox (1), z = chieu sang 2 mat |n.l| (1), w = LightmapSpecular (1): tiling = (key xyz, gloss)
    vec4 params4; // LightmapSpecular: highlight rgb, w = fillPower; nuoc sau: waveST2
    vec4 params5; // x = bake dem (1), y = mask dem (1), z = nuoc do sau mau (1 haze, 2 cube), w = co bed (1)
    vec4 params6; // nuoc sau: wavePower (x, y trong so 2 lop song)
    vec4 params7; // nuoc sau: depthPower (x duong phan xa, y duong nhuom, z mu fresnel (0 = 1), w mu spec)
    vec4 params8; // nuoc sau: reflectTint rgb, w = cao do bed cao nhat
    vec4 params9; // nuoc sau: bed x0, z0, canh (m), cao do thap nhat
} material;
