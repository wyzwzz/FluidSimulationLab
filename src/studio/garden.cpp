#include "studio.hpp"
#include <cmath>
#include <random>
#include <glm/gtc/constants.hpp>

namespace studio {
void World::garden(uint stone, uint wood) {
    std::mt19937 rng(593);
    std::uniform_real_distribution<float> random(-1.f, 1.f);
    auto sample = [&]() { return random(rng); };
    auto foliage = material({.047f, .144f, .053f}, .9f, 0, 0, 5);
    auto cones = material({.095f, .216f, .052f}, .84f, 0, 0, 5);
    auto soil = material({.056f, .032f, .013f}, .99f);
    auto rim = material({.37f, .23f, .13f}, .8f, 0, 0, 1);
    auto tree = [&](vec3 origin, float height, float spread) {
        // A clipped cypress in a terracotta planter. Trunk and lateral
        // growth remain connected even in silhouette and reflected views.
        origin.y = -5;
        cylinder(origin, origin + vec3(0, 5, 0), 7.2f, rim, false, 16);
        cylinder(origin + vec3(0, 4.8f, 0), origin + vec3(0, 5.7f, 0), 7.9f, stone, false, 16);
        cylinder(origin + vec3(0, 5.6f, 0), origin + vec3(0, 5.8f, 0), 6.8f, soil, false, 16);
        cylinder(origin, origin + vec3(0, height * .78f, 0), 1.14f, wood, false, 9);
        vec3 lean(sample() * 1.6f, 0, sample() * 1.6f);
        constexpr int levels = 18, sides = 12;
        vec3 ring[levels + 1][sides];
        for (int k = 0; k <= levels; k++) {
            float t = float(k) / levels;
            vec3 core = origin + vec3(0, 10.f + t * (height - 10.f), 0) + t * t * lean;
            float radius = spread * (.05f + std::pow(std::sin(pi<float>() * (.008f + .988f * t)), .46f) *
                                                (1.34f - .95f * t));
            for (int j = 0; j < sides; j++) {
                float a = (j + .35f * float(k % 2)) * two_pi<float>() / sides;
                vec3 d(std::cos(a), 0, std::sin(a));
                vec3 tip = core + d * radius * (1.f + .15f * sample()) + vec3(0, sample() * .88f, 0);
                ring[k][j] = tip;
                if (k > 0 && k < levels) {
                    vec3 normal = vec3(-d.z, 0, d.x);
                    vec3 root = tip - d * radius * .56f;
                    for (int b = 0; b < 4; b++) {
                        vec3 end = tip + vec3(0, 1.9f + sample() * 1.7f, 0) + d * (1.1f + .95f * sample()) +
                                   normal * (sample() * 2);
                        vec3 side = normal * (.95f + .35f * sample());
                        face(root, tip + side, end, b == 0 ? cones : foliage);
                        face(root, end, tip - side, foliage);
                    }
                }
            }
        }
        for (int k = 0; k < levels; k++)
            for (int j = 0; j < sides; j++) {
                int n = (j + 1) % sides;
                face(ring[k][j], ring[k][n], ring[k + 1][j], foliage);
                face(ring[k][n], ring[k + 1][n], ring[k + 1][j], foliage);
            }
    };
    for (int j = -4; j <= 4; j++)
        tree({48 + 44.f * j, 0, -83 + sample() * 9}, 44 + sample() * 13, 9 + sample());
    for (int side : {-1, 1})
        for (int j = 0; j < 3; j++)
            tree({48 + side * 97.f, 0, -23 + 42.f * j}, 52 + sample() * 8, 10 + sample());
    // Retaining wall with a continuous coping and a run of relief panels.
    for (int k = 0; k < 3; k++) {
        bool back = k == 0;
        vec3 base = back ? vec3(48, -1, -108) : vec3(k == 1 ? -113.f : 209.f, -1, 32);
        vec3 line = back ? vec3(1, 0, 0) : vec3(0, 0, 1);
        box(base, line * 175.f + vec3(2, 4, 2), stone);
        box(base + vec3(0, 4.4f, 0), line * 175.f + vec3(2.8f, .54f, 2.8f), stone);
        for (int j = -14; j <= 14; j++)
            box(base + line * (j * 12.f), {2.8f, 4, 2.8f}, stone);
    }
    // Layered ridges surrounding the entire courtyard.
    for (int layer = 0; layer < 3; layer++) {
        uint hillside = material(mix(vec3(.12f, .22f, .18f), vec3(.36f, .47f, .55f), layer * .5f), 1, 0, 0, 6);
        constexpr int n = 224;
        vec3 rows[5][n];
        for (int j = 0; j < n; j++) {
            float a = two_pi<float>() * j / n;
            float h = 24.f + layer * 24.f + 14 * std::sin(a * 5 + layer * 3) + 9 * std::cos(a * 11 + layer) +
                      4 * std::sin(a * 29) + sample() * 4;
            for (int k = 0; k < 5; k++) {
                float t = k * .25f, r = 240 + 92.f * layer + 65 * t + sample() * 7;
                rows[k][j] = {48 + r * std::cos(a), -12 * (1 - t) + t * h + 3 * sample(), 32 + r * std::sin(a)};
            }
        }
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < n; j++) {
                int next = (j + 1) % n;
                face(rows[k][j], rows[k + 1][j], rows[k + 1][next], hillside);
                face(rows[k][j], rows[k + 1][next], rows[k][next], hillside);
            }
    }
}
} // namespace studio
