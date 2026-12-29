float spacing() { return dx * .5; }
float phi(vec3 p) {
    vec3 wall = max(-p, p - TANK);
    return max(max(max(wall.x, wall.y), wall.z), textureLod(sdfTex, p / TANK, 0).x);
}
vec3 surfaceNormal(vec3 p) {
    float s = spacing() * .94;
    return norm(vec3(phi(p + s * X) - phi(p - s * X), phi(p + s * Y) - phi(p - s * Y),
                     phi(p + s * Z) - phi(p - s * Z)));
}
float crossing(vec3 origin, vec3 d, float begin, float end, float side, int iterations) {
    float t = begin, last = begin;
    for (int i = 0; i < iterations && t < end; i++) {
        vec3 p = origin + t * d;
        float value = side * phi(p);
        if (value <= 0.) {
            for (int j = 0; j < 5; j++) {
                float mid = .5 * (last + t);
                if (side * phi(origin + mid * d) > 0.)
                    last = mid;
                else
                    t = mid;
            }
            return t;
        }
        // An inactive tile and its 26 neighbours have a uniform sign.
        // Jump across it without treating the truncated far-field value
        // as a distance. This also covers long paths from above the tank.
        ivec3 n = L / 4, c = clamp(ivec3(p / (4. * dx)), ivec3(0), n - 1);
        int cell = c.x + n.x * (c.y + n.y * c.z) + n.x * n.y * n.z;
        if (surfaceBlocks[cell] != 3u)
            value = max(value, 7. * spacing());
        last = t;
        t += max(.28 * spacing(), .79 * value);
    }
    return -1.;
}
int pixel(ivec2 p) { return p.x + imageSize(outA).x * p.y; }
