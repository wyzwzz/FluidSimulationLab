#include "studio.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numeric>
#include <random>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/constants.hpp>
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include <stb_image.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace studio {
uint World::material(vec3 color, float rough, float metal, float emission, int pattern) {
    materials.push_back({vec4(color, 1), vec4(rough, metal, emission, float(pattern)), vec4(0)});
    return uint(materials.size() - 1);
}
void World::face(vec3 a, vec3 b, vec3 c, uint mat, bool solid) {
    vec3 crossProduct = cross(b - a, c - a);
    if (dot(crossProduct, crossProduct) < 1e-12f)
        return;
    vec4 n(normalize(crossProduct), 0);
    triangles.push_back({vec4(a, float(mat)), vec4(b, float(solid)), vec4(c, 0), n, n, n, {0, 0, 0, 0}});
    if (solid)
        colliders++;
}
void World::box(vec3 center, vec3 half, uint mat, bool solid, mat3 basis) {
    for (int axis = 0; axis < 3; axis++) {
        int i = (axis + 1) % 3, j = (axis + 2) % 3;
        for (float sign : {-1.f, 1.f}) {
            vec3 p = center + basis[axis] * half[axis] * sign;
            vec3 x = basis[i] * half[i] * sign, y = basis[j] * half[j];
            face(p - x - y, p + x - y, p + x + y, mat, solid);
            face(p - x - y, p + x + y, p - x + y, mat, solid);
        }
    }
}
void World::cylinder(vec3 a, vec3 b, float r, uint mat, bool solid, int sides) {
    vec3 axis = normalize(b - a);
    vec3 x = normalize(cross(axis, std::abs(axis.y) > .91f ? vec3(1, 0, 0) : vec3(0, 1, 0))),
         y = cross(axis, x);
    auto normal = [&](int i) {
        float ang = two_pi<float>() * (i % sides) / sides;
        return x * std::cos(ang) + y * std::sin(ang);
    };
    for (int i = 0; i < sides; i++) {
        vec3 n = normal(i), m = normal(i + 1), u = n * r, v = m * r;
        face(a, a + v, a + u, mat, solid);
        face(b, b + u, b + v, mat, solid);
        face(a + u, a + v, b + v, mat, solid);
        triangles.back().na = vec4(n, 0);
        triangles.back().nb = triangles.back().nc = vec4(m, 0);
        face(a + u, b + v, b + u, mat, solid);
        triangles.back().na = triangles.back().nc = vec4(n, 0);
        triangles.back().nb = vec4(m, 0);
    }
}
namespace {
using Pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
Pixels readImage(const cgltf_image* src, const fs::path& root, int& w, int& h) {
    int channels;
    stbi_uc* data = nullptr;
    if (src->buffer_view) {
        const auto* v = src->buffer_view;
        if (v->size <= INT_MAX)
            data = stbi_load_from_memory(cgltf_buffer_view_data(v), int(v->size), &w, &h, &channels, 4);
    } else if (src->uri) {
        std::string uri = src->uri;
        if (uri.starts_with("data:")) {
            auto comma = uri.find(',');
            if (comma != std::string::npos && uri.substr(0, comma).ends_with(";base64")) {
                auto encoded = uri.substr(comma + 1);
                size_t len = encoded.size() * 3 / 4;
                for (size_t i = encoded.size(); i > 0 && encoded[i - 1] == '=' && len; i--)
                    --len;
                void* dst = nullptr;
                cgltf_options opts{};
                if (len > 0 && len <= INT_MAX &&
                    cgltf_load_buffer_base64(&opts, len, encoded.data(), &dst) == cgltf_result_success) {
                    data =
                        stbi_load_from_memory(static_cast<const stbi_uc*>(dst), int(len), &w, &h, &channels, 4);
                    std::free(dst);
                }
            }
        } else {
            uri.resize(cgltf_decode_uri(uri.data()));
            data = stbi_load((root / uri).string().c_str(), &w, &h, &channels, 4);
        }
    }
    return Pixels(data, stbi_image_free);
}
} // namespace
void World::loadGltf(const fs::path& path) {
    cgltf_options options{};
    cgltf_data* data{};
    auto file = path.string();
    if (cgltf_parse_file(&options, file.c_str(), &data) != cgltf_result_success)
        throw std::runtime_error("Unable to parse glTF " + file);
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> freeData(data, cgltf_free);
    if (cgltf_load_buffers(&options, data, file.c_str()) != cgltf_result_success ||
        cgltf_validate(data) != cgltf_result_success)
        throw std::runtime_error("Invalid glTF or missing mesh buffer " + file);
    uint base = uint(materials.size());
    int tile = 512;
    int cols = std::max(1, int(std::ceil(std::sqrt(double(data->materials_count)))));
    if (cols > 16)
        throw std::runtime_error("glTF exceeds 256 material limit");
    atlasW = atlasH = cols * tile;
    atlas.assign(size_t(atlasW) * atlasH * 4, 255);
    for (size_t i = 0; i < data->materials_count; i++) {
        auto& m = data->materials[i];
        auto& p = m.pbr_metallic_roughness;
        vec3 color = glm::make_vec3(p.base_color_factor);
        vec3 emission = glm::make_vec3(m.emissive_factor);
        float strength = glm::length(emission);
        auto id = material(strength > 0 ? emission / strength : color, p.roughness_factor, p.metallic_factor,
                           strength);
        auto* tex = p.base_color_texture.texture;
        if (!tex || !tex->image)
            continue;
        int w{}, h{};
        auto pix = readImage(tex->image, path.parent_path(), w, h);
        if (!pix)
            throw std::runtime_error("Cannot decode glTF base color texture");
        int ox = int(i % cols) * tile, oy = int(i / cols) * tile;
        materials[id].atlas = vec4(ox + .5f, oy + .5f, tile - 1, tile - 1) / float(atlasW);
        for (int y = 0; y < tile; y++)
            for (int x = 0; x < tile; x++)
                std::copy_n(pix.get() + 4 * (size_t(y * h / tile) * w + x * w / tile), 4,
                            atlas.data() + 4 * ((oy + y) * atlasW + ox + x));
    }
    uint fallback = material({.51f, .46f, .37f});
    size_t start = triangles.size();
    vec3 lo(1e20f), hi(-1e20f);
    for (size_t n = 0; n < data->nodes_count; n++) {
        auto* node = &data->nodes[n];
        if (!node->mesh)
            continue;
        if (data->scene) {
            auto root = node;
            while (root->parent)
                root = root->parent;
            auto first = data->scene->nodes;
            if (std::find(first, first + data->scene->nodes_count, root) == first + data->scene->nodes_count)
                continue;
        }
        mat4 transform;
        cgltf_node_transform_world(node, value_ptr(transform));
        mat3 normals = transpose(inverse(mat3(transform)));
        for (size_t j = 0; j < node->mesh->primitives_count; j++) {
            auto& p = node->mesh->primitives[j];
            if (p.type != cgltf_primitive_type_triangles)
                continue;
            auto* pos = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
            auto* norm = cgltf_find_accessor(&p, cgltf_attribute_type_normal, 0);
            auto* tex = cgltf_find_accessor(&p, cgltf_attribute_type_texcoord, 0);
            if (!pos)
                continue;
            size_t count = p.indices ? p.indices->count : pos->count;
            for (size_t k = 0; k + 2 < count; k += 3) {
                vec3 v[3]{}, ns[3]{};
                vec2 uv[3]{};
                for (int l = 0; l < 3; l++) {
                    size_t index = p.indices ? cgltf_accessor_read_index(p.indices, k + l) : k + l;
                    if (!cgltf_accessor_read_float(pos, index, value_ptr(v[l]), 3))
                        throw std::runtime_error("Unsupported position accessor");
                    v[l] = transform * vec4(v[l], 1);
                    if (norm && cgltf_accessor_read_float(norm, index, value_ptr(ns[l]), 3))
                        ns[l] = normals * ns[l];
                    if (tex)
                        cgltf_accessor_read_float(tex, index, value_ptr(uv[l]), 2);
                    lo = min(lo, v[l]);
                    hi = max(hi, v[l]);
                }
                size_t size = triangles.size();
                face(v[0], v[1], v[2], p.material ? base + uint(p.material - data->materials) : fallback, true);
                if (size == triangles.size())
                    continue;
                auto& t = triangles.back();
                if (norm && length(ns[0]) > 0 && length(ns[1]) > 0 && length(ns[2]) > 0) {
                    t.na = vec4(normalize(ns[0]), 0);
                    t.nb = vec4(normalize(ns[1]), 0);
                    t.nc = vec4(normalize(ns[2]), 0);
                }
                t.c.w = uv[0].x;
                t.na.w = uv[0].y;
                t.uv = vec4(uv[1], uv[2]);
            }
        }
    }
    if (triangles.size() == start)
        throw std::runtime_error("No nondegenerate glTF triangles");
    vec3 d = hi - lo;
    float scale = 42.f / std::max({d.x, d.y, d.z});
    for (size_t i = start; i < triangles.size(); i++) {
        auto& t = triangles[i];
        for (auto p : {&t.a, &t.b, &t.c})
            *p = vec4((vec3(*p) - vec3((hi.x + lo.x) * .5f, lo.y, (hi.z + lo.z) * .5f)) * scale +
                          vec3(48, .05f, 32),
                      p->w);
    }
}
// A depth-first BVH with escape indices for stackless traversal on devices
// without hardware queries. In both paths primitive IDs index the same array.
void World::finish() {
    if (triangles.empty())
        throw std::runtime_error("Empty environment");
    nodes.clear();
    auto split = [&](auto&& build, int begin, int end) -> void {
        int index = int(nodes.size());
        nodes.emplace_back();
        vec3 lo(1e20f), hi(-1e20f);
        for (int i = begin; i < end; i++) {
            const auto& t = triangles[i];
            lo = min(lo, min(vec3(t.a), min(vec3(t.b), vec3(t.c))));
            hi = max(hi, max(vec3(t.a), max(vec3(t.b), vec3(t.c))));
        }
        bool leaf = end - begin <= 4;
        if (!leaf) {
            vec3 d = hi - lo;
            int axis = d.x > d.y ? 0 : 1;
            if (d.z > d[axis])
                axis = 2;
            int mid = (begin + end) / 2;
            auto centroid = [axis](const Triangle& t) { return t.a[axis] + t.b[axis] + t.c[axis]; };
            std::nth_element(triangles.begin() + begin, triangles.begin() + mid, triangles.begin() + end,
                             [&](auto& a, auto& b) { return centroid(a) < centroid(b); });
            build(build, begin, mid);
            build(build, mid, end);
        }
        nodes[index] = {vec4(lo - .0001f, leaf ? float(begin) : -1.f),
                        vec4(hi + .0001f, leaf ? float(end) : float(nodes.size()))};
    };
    split(split, 0, int(triangles.size()));
}
namespace {
vec3 environment(vec3 d, int stage) {
    vec3 rgb = mix(vec3(.24f, .28f, .32f), vec3(.075f, .115f, .18f), glm::smoothstep(0.f, 1.f, d.y));
    if (stage == 1) {
        rgb = mix(vec3(1.25f, 1.65f, 2.f), vec3(.075f, .32f, .83f), glm::smoothstep(-.03f, .86f, d.y));
        float cosine = std::max(dot(d, normalize(vec3(-.56f, .83f, -.45f))), 0.f);
        rgb += vec3(1, .83f, .6f) * (std::pow(cosine, 9.f) * 1.6f + std::pow(cosine, 550.f) * 54);
        return mix(vec3(.24f, .25f, .18f), rgb, glm::smoothstep(-.18f, 0.f, d.y));
    }
    if (stage == 2)
        rgb *= vec3(.15f, .19f, .27f);
    auto panel = [&](vec3 n, float w, float h, vec3 light) {
        n = normalize(n);
        vec3 right = normalize(cross(n, vec3(0, 1, 0))), up = cross(n, right);
        float z = dot(d, n);
        if (z <= 0)
            return;
        float t = std::max(std::abs(dot(d, right)) / w, std::abs(dot(d, up)) / h) / z;
        rgb += light * (1.f - glm::smoothstep(.97f, 1.04f, t));
    };
    panel({-.8f, .65f, .38f}, .62f, .42f, stage == 2 ? vec3(.9f, 1.7f, 2.6f) : vec3(3.4f, 3.7f, 4.2f));
    panel({.97f, .27f, -.5f}, .08f, .76f, stage == 2 ? vec3(2.2f, .42f, .06f) : vec3(10.f, 8.f, 6.f));
    panel({.16f, .68f, -1.f}, 1.2f, .13f, stage == 2 ? vec3(.6f, 1.f, 1.5f) : vec3(4.5f));
    return rgb;
}
void environmentMaps(World& w, const Options& opts, int stage) {
    if (!opts.environment.empty()) {
        int components{};
        std::unique_ptr<float, decltype(&stbi_image_free)> hdr(
            stbi_loadf(opts.environment.string().c_str(), &w.skyW, &w.skyH, &components, 4), stbi_image_free);
        if (!hdr)
            throw std::runtime_error("Cannot decode HDR panorama");
        w.sky.resize(size_t(w.skyW) * w.skyH);
        std::memcpy(w.sky.data(), hdr.get(), w.sky.size() * sizeof(vec4));
    } else {
        w.skyW = 512;
        w.skyH = 256;
        for (int y = 0; y < w.skyH; y++)
            for (int x = 0; x < w.skyW; x++) {
                float theta = pi<float>() * (y + .5f) / w.skyH,
                      phi = two_pi<float>() * ((x + .5f) / w.skyW - .5f);
                vec3 d =
                    vec3(std::cos(phi) * std::sin(theta), std::cos(theta), std::sin(phi) * std::sin(theta));
                w.sky.emplace_back(environment(d, stage), 1.f);
            }
    }
    // Periodic high-pass noise, rank remapped to a uniform distribution.
    std::mt19937 rng(59301);
    std::vector<float> white(128 * 128), detail(white.size());
    std::vector<int> index(white.size());
    std::iota(index.begin(), index.end(), 0);
    w.blue.resize(white.size() * 4);
    for (int channel = 0; channel < 4; channel++) {
        for (float& v : white)
            v = float(rng()) / 4294967296.f;
        for (int i = 0; i < int(white.size()); i++) {
            float smooth = 0;
            for (int y = -1; y <= 1; y++)
                for (int x = -1; x <= 1; x++)
                    smooth += white[((i / 128 + y) & 127) * 128 + ((i + x) & 127)] * (x ? 1 : 2) * (y ? 1 : 2);
            detail[i] = white[i] - smooth / 16;
        }
        std::sort(index.begin(), index.end(), [&](int i, int j) { return detail[i] < detail[j]; });
        for (int i = 0; i < int(index.size()); i++)
            w.blue[4 * index[i] + channel] = uint8_t(i / 64);
    }
}
} // namespace
void World::load(const Options& opts, int stage, int scenario) {
    *this = World{};
    atlasW = atlasH = 1;
    atlas.assign(4, 255);
    environmentMaps(*this, opts, stage);
    auto graphite = material({.047f, .062f, .082f}, .26f, .72f);
    auto steel = material({.58f, .65f, .73f}, .18f, .95f);
    auto brassPipe = material({.29f, .121f, .052f}, .42f, .76f);
    auto copper = material({.88f, .40f, .13f}, .25f, .88f);
    auto gold = material({.97f, .68f, .26f}, .16f, .97f);
    auto limestone = material({.59f, .48f, .34f}, .74f, 0, 0, 1);
    auto concrete = material({.09f, .125f, .158f}, .7f, .1f, 0, 1);
    auto tile = material(stage == 1 ? vec3(.18f, .48f, .53f) : vec3(.13f, .28f, .34f), .23f, .05f, 0, 2);
    auto porcelain = material({.86f, .81f, .69f}, .19f);
    auto wood = material({.26f, .091f, .025f}, .74f, 0, 0, 3);
    auto coal = material({.13f, .054f, .018f}, .86f, 0, 0, 4);
    auto led = material({.55f, .86f, 1.f}, .2f, 0, 2.8f);
    auto warm = material({1, .27f, .046f}, .24f, 0, 3.5f);
    auto basalt = material({.115f, .13f, .118f}, .82f, 0, 0, 7);
    auto floor = stage == 0   ? material({.068f, .084f, .105f}, .39f, .19f, 0, 1)
                 : stage == 1 ? limestone
                              : concrete;
    box({48, -6, 32}, {510, 1, 510}, floor);
    bool pool = catalog[scenario].water && scenario != Quench && scenario != OilFire;
    box({48, -2.75f, 32}, {50.8f, 2.25f, 34.8f}, graphite);
    box({48, -1, 32}, {50.4f, .7f, 34.4f}, stage == 1 ? limestone : steel);
    box({48, -.32f, 32}, {50, .32f, 34}, pool ? tile : stage == 0 ? graphite : concrete);
    for (int s : {-1, 1}) {
        box({48, .04f, 32 + 32.45f * s}, {48.77f, .065f, .24f}, gold);
        box({48 + 48.45f * s, .04f, 32}, {.24f, .065f, 32.2f}, gold);
        box({48, -2.41f, 32 + 34.83f * s}, {49, .064f, .06f}, stage == 2 ? warm : led);
        box({48 + 50.83f * s, -2.41f, 32}, {.06f, .064f, 33}, stage == 2 ? warm : led);
    }
    if (stage == 1) {
        // Open colonnade and vaulted arcade. Surrounding plants cast broken shadows.
        for (int i = -4; i <= 4; i++) {
            float x = 48.f + 44.f * i;
            box({x, 25, -53}, {4, 30, 6}, limestone);
            for (float y : {-2.f, 2.f, 54.f, 58.f})
                box({x, y, -53}, {5.6f, 1.3f, 7}, limestone);
            vec3 a(x - 7.f, 62, -46);
            for (int j = 0; j <= 20; j++) {
                float ang = float(j) * pi<float>() / 20;
                vec3 b(x + 22 - 18 * std::cos(ang), 54 + 18 * std::sin(ang), -46);
                if (j > 0) {
                    vec3 c(a.x, 82, -46), d(b.x, 82, -46);
                    face(a, b, d, limestone);
                    face(a, d, c, limestone);
                    face(a, a - vec3(0, 0, 14), b, limestone);
                    face(b, a - vec3(0, 0, 14), b - vec3(0, 0, 14), limestone);
                }
                a = b;
            }
            box({x, 69, -53}, {4, 14, 7}, limestone);
        }
        box({48, 84, -53}, {206, 1.3f, 9}, limestone);
        garden(limestone, wood);
    } else if (stage == 2) {
        box({48, 38, -37}, {170, 50, 2}, concrete);
        box({-47, 42, 32}, {2, 52, 130}, concrete);
        for (int i = -4; i <= 4; i++) {
            float x = 48.f + i * 36;
            box({x, 37, -32}, {1.6f, 46, 1}, graphite);
            if (i != 0)
                box({x, 46, -30}, {.31f, 10, .55f}, i % 3 == 0 ? warm : led);
            for (int k = 0; k < 6; k++)
                box({x + 18, 31.f + k * 4, -33}, {11, .55f, .65f}, graphite);
        }
        for (int k = 0; k < 4; k++) {
            float y = 2.5f + k * 5.6f;
            cylinder({-40, y, -23}, {147, y, -23}, 2.2f, k % 2 ? brassPipe : graphite);
            for (int j = 0; j < 7; j++)
                cylinder({j * 28.f - 39, y, -23}, {j * 28.f - 37, y, -23}, 2.8f, graphite);
        }
        for (int k = 0; k < 14; k++)
            box({-39.f + 13 * k, 78, -8}, {.83f, 1.3f, 50}, graphite);
    } else {
        // Seamless studio sweep behind the object.
        for (int i = 0; i < 128; i++) {
            auto pos = [](int j) {
                float a = half_pi<float>() * j / 128;
                return vec3(0, 45 - 50 * std::cos(a), -74 - 50 * std::sin(a));
            };
            vec3 a = pos(i), b = pos(i + 1), x(1300, 0, 0);
            face(a - x, a + x, b + x, floor);
            face(a - x, b + x, b - x, floor);
        }
        box({48, 172, -126}, {1300, 127, 2}, floor);
    }
    if (scenario == Falls || scenario == River) {
        std::mt19937 random(841);
        std::uniform_real_distribution<float> variation(-1.f, 1.f);
        auto rock = [&](vec3 center, vec3 radius) {
            constexpr int sides = 11, levels = 6;
            vec3 shell[levels + 1][sides];
            float phase = variation(random) * pi<float>();
            for (int k = 0; k <= levels; k++) {
                float a = float(k) * pi<float>() / levels;
                for (int j = 0; j < sides; j++) {
                    float theta = j * two_pi<float>() / sides + phase;
                    vec3 n(std::cos(theta) * std::sin(a), -std::cos(a), std::sin(theta) * std::sin(a));
                    if (k == 0 || k == levels)
                        n = {0, k == 0 ? -1.f : 1.f, 0};
                    else
                        n *= 1 + .165f * variation(random);
                    n.x += n.y * .17f;
                    shell[k][j] = center + radius * n;
                }
            }
            for (int k = 0; k < levels; k++)
                for (int j = 0; j < sides; j++) {
                    int next = (j + 1) % sides;
                    face(shell[k][j], shell[k + 1][j], shell[k + 1][next], basalt, true);
                    face(shell[k][j], shell[k + 1][next], shell[k][next], basalt, true);
                }
        };
        if (scenario == Falls) {
            // A pair of raised flumes feeds the two sheets at the lip.
            for (int i : {0, 1}) {
                float x = i ? 56.f : 38.f, y = i ? 56.f : 61.f;
                box({x, y * .5f, -2}, {9, y * .5f, 11}, limestone, true);
                box({x, y - 1, -2}, {9.4f, 1, 11.3f}, basalt, true);
                for (float s : {-1.f, 1.f})
                    box({x + s * 8.25f, y + 3.5f, -2}, {.74f, 3.5f, 11.3f}, limestone, true);
                box({x, y + 3.4f, -3}, {7.6f, 3.4f, .3f}, graphite);
                box({x, y + 7, -2}, {9.4f, .6f, 11.5f}, limestone);
            }
            for (int j = 0; j < 15; j++) {
                float x = 5.f + 6.2f * j;
                float y = 8 + 18 * std::exp(-glm::pow((x - 48) / 29, 2.f)) + variation(random) * 5;
                rock({x, 0, 7 + variation(random) * 5}, {7, y, 8});
            }
        } else {
            for (int j = 0; j < 10; j++) {
                vec3 center(17 + (j % 4) * 19.f, 0, 10 + ((j * 3) % 7) * 7.f);
                rock(center, {6 + variation(random), 9 + float(j % 4) * 2.1f, 7 + variation(random)});
            }
        }
    }
    if (scenario == Breaker) {
        box({79, 4, 32}, {3.5f, 14, 32}, limestone, true, mat3_cast(angleAxis(-.15f, vec3(0, 0, 1))));
        for (float z = 3; z < 64; z += 7)
            box({75, 6, z}, {1.8f, 9, 1.6f}, concrete, true);
    }
    if (scenario == Wake) {
        for (int j = 0; j < 5; j++) {
            vec3 p(20.f + j * 14, 0, 12.f + (j % 3) * 15);
            float height = 22.f + (j % 3) * 5;
            box(p, {5, height, 6}, limestone, true);
            for (float h = 2; h < height - 1; h += 3.5f)
                box(p + vec3(0, h, 0), {5.05f, .68f, 6.05f}, graphite);
            box(p + vec3(0, height + .4f, 0), {5.5f, .45f, 6.5f}, concrete);
        }
    }
    if (scenario == Room) {
        box({48, 61, 30}, {47, 1.6f, 30}, concrete, true);
        box({48, 30, 1}, {47, 30, 1}, concrete, true);
        box({1, 30, 30}, {1, 30, 30}, concrete, true);
        for (float x : {4.f, 91.f})
            for (float z : {9.f, 55.f}) {
                box({x, 30, z}, {2.6f, 30, 3.1f}, graphite, true);
                box({x, 54, z}, {3, 3, 3.5f}, brassPipe);
            }
        for (float x = 9; x < 90; x += 16) {
            box({x, 32, 2.2f}, {.7f, 27, .84f}, graphite);
            box({x + 6, 49, 3}, {4.2f, .6f, .42f}, led);
            box({x + 8, 29, 2.45f}, {5.5f, 11.5f, .16f}, porcelain);
            box({x + 8, 29, 2.67f}, {.35f, 11.5f, .4f}, graphite);
            box({x + 8, 29, 2.67f}, {5.5f, .36f, .4f}, graphite);
            box({x, 58, 30}, {1.2f, 2.1f, 30}, graphite);
        }
        for (float y : {4.f, 7.f, 10.f})
            cylinder({3, y, 5}, {94, y, 5}, 1.1f, brassPipe);
        box({17, 8, 13}, {6, 8, 9}, wood, true);
        box({77, 6, 14}, {8, 6, 7}, wood, true);
    }
    if (scenario == Tap || scenario == Pour || scenario == Torch) {
        auto metal = scenario == Pour ? copper : steel;
        vec3 p = scenario == Torch ? vec3(13, 24, 32) : vec3(48, 54, 32);
        vec3 a = scenario == Torch ? p - vec3(26, 7, 0) : p - vec3(0, -6, 46);
        cylinder(a - vec3(0, a.y + 5, 0), a, 2.25f, metal);
        vec3 b = scenario == Torch ? mix(a, p, .7f) : vec3(p.x, a.y, p.z);
        cylinder(a, b, 2.25f, metal);
        cylinder(b, p, 2.35f, metal);
        cylinder(p, mix(p, b, .54f), 2.7f, graphite);
        cylinder(p, mix(p, b, .18f), 2.86f, metal);
    }
    if (scenario == Boil) {
        cylinder({23, 48, 30}, {73, 48, 30}, 3.6f, steel, true);
        cylinder({23, 48, 40}, {73, 48, 40}, 3.6f, steel, true);
        for (float x : {22.f, 74.f})
            box({x, 48, 35}, {1.5f, 4, 10}, graphite, true);
    }
    if (scenario == Quench) {
        for (int i = -11; i <= 11; i++) {
            float width = std::sqrt(18.f * 18.f - i * i * 2.25f);
            box({48, .09f, 32 + 1.5f * i}, {width, .093f, .43f}, graphite);
        }
        cylinder({-9, 27, 50}, {3, 28, 46}, 3.1f, copper);
        cylinder({1, 27.83f, 46.66f}, {4, 28, 46}, 3.55f, graphite);
    }
    if (scenario == Candle) {
        cylinder({48, 0, 32}, {48, 19, 32}, 4.7f, porcelain);
        cylinder({48, 19, 32}, {48, 21, 32}, .28f, graphite);
        cylinder({48, 0, 32}, {48, 1, 32}, 9, copper);
    }
    if (scenario == Smoke || scenario == Boil || scenario == PoolFire) {
        cylinder({48, 0, 32}, {48, 1.1f, 32}, scenario == PoolFire ? 19.f : 7.f, graphite);
        cylinder({48, 1.1f, 32}, {48, 1.4f, 32}, scenario == PoolFire ? 18.f : 6.6f, copper);
    }
    if (scenario == Camp || scenario == Quench || scenario == Room) {
        for (int i = 0; i < 6; i++) {
            float a = (i / 3) * half_pi<float>() + .12f * i;
            vec3 d(std::cos(a), 0, std::sin(a));
            vec3 mid = vec3(48, 2.4f + (i / 3) * 4.6f, 32) + cross(d, vec3(0, 1, 0)) * float(i % 3 - 1) * 5.7f;
            cylinder(mid - d * 14.f, mid + d * 14.f, 2.43f, coal, true, 16);
        }
    }
    if (!opts.model.empty())
        loadGltf(opts.model);
    else if (scenario == Showcase) {
        for (int j = 0; j < 5; j++) {
            float x = 12.f + 18 * j;
            auto mat = j == 0 ? copper : j == 1 ? porcelain : j == 2 ? steel : j == 3 ? gold : wood;
            cylinder({x, 0, 32}, {x, 6.f + j * 2, 32}, 7.8f, graphite);
            cylinder({x, 6.f + j * 2, 32}, {x, 7.f + j * 2, 32}, 7.9f, gold);
            cylinder({x, 7.f + j * 2, 32}, {x, 19.f + j * 2, 32}, 6.6f, mat, true, 64);
        }
    }
    finish();
}
} // namespace studio
