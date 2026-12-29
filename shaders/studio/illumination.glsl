#include "trace.glsl"
float sigma(vec4 s) { return (s.x * .64 + s.w * .175) * u.volume.x; }
float transmittance(vec3 p, vec3 d, float distanceLimit) {
    float optical = 0.;
    float t = .56 * gasH;
    for (int i = 0; i < 14 && t < distanceLimit && optical < 6.; i++) {
        float h = min(distanceLimit - t, gasH * (1. + .21 * i * i));
        optical += h * sigma(sampleAtlas(gasTex, p + d * (t + .45 * h), false));
        t += h;
    }
    return exp(-optical);
}
void illuminate(ivec3 c, ivec3 slot) {
    vec3 p = worldPoint(c) + .5 * float(lightRate() - 1) * gasH;
    vec3 location = atlasUV(p, false);
    vec4 s = textureLod(gasTex, location, 0), b = textureLod(chemTex, location, 0);
    vec3 local = incandescence(s, b);
    float sun = 1.;
    if (max(max(s.x, s.w), s.y) > .00005) {
        vec3 d = u.point.xyz - p;
        float dist = length(d);
        sun = sunVisibility(p, vec3(0, 1, 0)) * transmittance(p, u.sun.xyz, 96.);
        local += u.pointColor.rgb * transmittance(p, norm(d), dist) / (64. + dot(d, d));
        d = u.panel.xyz - p;
        local += u.panelColor.rgb / (128. + dot(d, d)) * transmittance(p, norm(d), length(d)) * .65;
        // Nearby emission sampled over a larger stencil than the leaf voxel.
        if (!smokeOnly() && sceneID != Boil)
            for (int i = 0; i < 6; i++) {
                vec3 direction = vec3(0);
                direction[i / 2] = i % 2 == 0 ? 1. : -1.;
                vec3 uv = atlasUV(p + direction * 3.4, false);
                if (uv.x >= 0.)
                    local += .18 * incandescence(textureLod(gasTex, uv, 0), textureLod(chemTex, uv, 0));
            }
    }
    imageStore(lighting, slot, vec4(local, sun));
}
void scatterLight(ivec3 c, ivec3 slot) {
    vec3 sum = vec3(0);
    vec3 p = worldPoint(c) + .5 * float(lightRate() - 1) * gasH;
    vec4 field = sampleAtlas(gasTex, p, false);
    if (multiLight && sigma(field) > .0001) {
        // Diffusion approximation to indirect in-scattering at two radii.
        for (int j = 0; j < 12; j++) {
            vec3 axis = vec3(0);
            axis[j / 4] = (j % 2 == 0 ? 1. : -1.) * (j % 4 < 2 ? 2.4 : 7.);
            vec3 uv = atlasUV(p + axis, false);
            if (uv.x < 0.)
                continue;
            vec4 l = textureLod(lightTex, lightUV(uv), 0);
            float k = 1. - exp(-sigma(textureLod(gasTex, uv, 0)) * length(axis));
            sum += k * (l.xyz + l.w * u.sunColor.rgb * .44);
        }
    }
    imageStore(bounce, slot, vec4(sum * (.6 / 12.), 0));
}
