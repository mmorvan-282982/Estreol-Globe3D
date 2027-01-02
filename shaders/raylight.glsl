// LUMIÈRE D'UN POINT TOUCHÉ PAR UN RAYON, commune aux variantes GF_RAYS de light.frag et reflect.frag
//
// S'il est visible à l'écran, sa vraie couleur y est lue, textures comprises. Sinon, il est éclairé ici d'après sa teinte : Soleil, avec un second rayon pour l'ombre, et ciel.
// Utilise uColor, uDepth, uTransmittance, screen.glsl, atmosphere.glsl et rays.glsl.
vec3 skyLight(vec3 up) {                // lumière du ciel, divisée par pi, comme dans building.frag
    float level = smoothstep(-0.12, 0.35, dot(up, uSunDir));
    return (mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), level) * level * 0.55 + vec3(0.0010, 0.0014, 0.0024) * (1.0 - level)) / PI;
}
vec3 radianceAt(vec3 from, vec3 dir, Hit h, vec3 up) {
    vec3 at = from + dir * h.t, c = toCamera(at);
    if (c.z > uNear) {
        vec2 uv = onScreen(c);
        if (all(greaterThan(uv, vec2(0.002))) && all(lessThan(uv, vec2(0.998)))) {
            float there = uNear / max(textureLod(uDepth, uv, 0.0).r, 1e-9);
            if (abs(there - c.z) < 0.25 + 0.012 * c.z) return texelFetch(uColor, ivec2(uv * vec2(textureSize(uColor, 0))), 0).rgb;
        }
    }
    float facing = dot(h.normal, uSunDir);
    vec3 light = skyLight(up) * (0.5 + 0.5 * max(dot(h.normal, up), 0.0));
    if (facing > 0.0 && !blocked(liftOff(at, h.normal), uSunDir, 1500.0, HOUSES))
        light += sunTransmittance(uTransmittance, length(uCamKm), dot(up, uSunDir)) * facing / PI;
    return h.albedo * light;
}
