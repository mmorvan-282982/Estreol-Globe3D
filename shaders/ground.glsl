// MATIÈRE DU SOL DE PRÈS, partie de terrain.frag
//
// Rôle    : une photo aérienne s'arrête à une vingtaine de centimètres. De plus près, ce fichier y ajoute le grain de la matière probable : touffes
//           d'herbe, mottes de terre, granulats. La couleur moyenne reste celle de la photo.
// Limite  : la matière est déduite de la seule couleur. Le grain est inventé, ce n'est pas un relevé.
struct Ground { vec3 albedo; vec2 slope; float puddle; };

Ground refineGround(vec3 albedo, float slope) {
    Ground o = Ground(albedo, vec2(0.0), 0.0);
    vec2 q = uWaveOrigin[7].xy + vUv * uWaveOrigin[7].z;
    float width = max(length(dFdx(q)), length(dFdy(q))), metres = width * RIPPLE_PATCH;
    float high = max(albedo.r, max(albedo.g, albedo.b)), low = min(albedo.r, min(albedo.g, albedo.b)), vivid = (high - low) / max(high, 1e-3);
    float grass = smoothstep(0.02, 0.22, (albedo.g - max(albedo.r, albedo.b)) / max(high, 1e-3));
    float mineral = (1.0 - smoothstep(0.12, 0.38, vivid)) * (1.0 - grass);
    float near = (1.0 - smoothstep(0.05, 0.22, metres)) * uGround;
    if (near > 0.0) {
        // Du décimètre au centimètre. Une taille plus fine que le pixel est retirée, sinon elle scintille.
        // Chaque taille est tournée autrement : la grille du bruit ne se voit pas. Les quatre rotations sont entières, donc sans raccord entre les tuiles.
        const float SIZE[4] = float[](19.0, 51.0, 154.0, 410.0);
        const vec2 TURN[4] = vec2[](vec2(3.0, 4.0), vec2(4.0, -3.0), vec2(-4.0, 3.0), vec2(0.0, 5.0));
        vec4 force = grass * vec4(0.20, 0.30, 0.34, 0.26) + mineral * vec4(0.07, 0.05, 0.10, 0.17) + (1.0 - grass - mineral) * vec4(0.13, 0.20, 0.20, 0.16);
        float shade = 0.0;
        for (int i = 0; i < 4; ++i) {
            float keep = 1.0 - smoothstep(0.25, 0.7, width * SIZE[i] * 5.0);
            if (keep <= 0.0) continue;
            mat2 m = mat2(TURN[i].x, TURN[i].y, -TURN[i].y, TURN[i].x);
            vec3 v = rippleNoise(m * q * SIZE[i] + float(i) * 0.31, SIZE[i]);
            v.yz = v.yz * m * 0.2;      // pente ramenée aux axes du lieu
            shade += (v.x - 0.5) * 2.0 * force[i] * keep;
            o.slope += vec2(v.y, -v.z) * force[i] * keep * 0.55;   // vers l'est et le nord
        }
        o.albedo *= clamp(1.0 + shade * near, 0.35, 1.7);
        o.slope *= near;
    }
    // Sol mouillé : plus sombre, et des flaques là où un sol dur est plat.
    if (uWetness > 0.0) {
        o.albedo *= 1.0 - uWetness * mix(0.25, 0.45, mineral);
        float hollow = rippleNoise(q * 18.0, 18.0).x * 0.65 + rippleNoise(q * 60.0 + 0.4, 60.0).x * 0.35;
        o.puddle = max(mineral, gRut) * (1.0 - smoothstep(0.03, 0.09, slope)) * smoothstep(0.0, 0.10, hollow - 1.0 + 0.72 * uWetness + 0.35 * gRut) * (1.0 - smoothstep(0.4, 1.5, metres));
        o.slope *= 1.0 - o.puddle;
    }
    return o;
}
