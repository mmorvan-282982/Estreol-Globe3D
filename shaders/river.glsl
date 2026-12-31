// EAUX INTÉRIEURES, partie de terrain.frag
//
// Rôle    : donne la luminance d'un pixel de fleuve, de rivière ou de lac.
// Entrée  : la distance à la rive et le courant, tirés de la carte par Rivers.cpp, la photo aérienne, le Soleil et le ciel.
//
// Étapes  : 1. rides poussées par le vent et emportées par le courant  2. reflet du ciel et de la berge  3. éclat du Soleil
//           4. couleur de l'eau et du fond  5. écume des rapides
// La mer a de longues vagues ; ici, l'eau est lisse et porte des rides de quelques décimètres à quelques mètres.
const float RIPPLE_PATCH = 64.0;    // côté du motif de rides (m), comme kRipplePatch

// Tirage de 0 à 1 attaché à un point entier. Calculé sur des entiers : aucun motif régulier, même vu de loin.
float rippleHash(vec2 p, float period) {
    uvec2 v = uvec2(mod(p, period));
    uint h = v.x * 374761393u + v.y * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float((h ^ (h >> 16u)) & 65535u) / 65535.0;
}
// Bruit continu et ses deux pentes, qui se répètent avec la période donnée.
vec3 rippleNoise(vec2 p, float period) {
    vec2 i = floor(p), f = fract(p), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = rippleHash(i, period), b = rippleHash(i + vec2(1, 0), period), c = rippleHash(i + vec2(0, 1), period), d = rippleHash(i + vec2(1, 1), period), k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}

// Pentes des rides (vers l'est et le nord) et, en z, la variance perdue parce que les plus fines passent sous le pixel.
vec3 ripples(vec2 q, float width) {
    vec2 slope = vec2(0.0);
    float lost = 0.0, f = 20.0, a = 1.0;
    for (int i = 0; i < 5; ++i) {
        float keep = 1.0 - smoothstep(0.25, 0.8, width * f);
        if (keep > 0.0) slope += rippleNoise(q * f + float(i) * 0.37, f).yz * a * keep;
        lost += a * a * (1.0 - keep * keep) * 0.12;
        f *= 2.0;
        a *= 0.72;
    }
    return vec3(slope.x, -slope.y, lost);   // le motif va vers le sud, comme les tuiles
}

vec3 shadeInland(vec3 ground, float shore, vec2 flow, float fall, vec3 up, vec3 east, vec3 north, vec3 view, vec3 direct, vec3 sky, float mu) {
    float speed = length(flow), river = smoothstep(0.03, 0.10, speed), patch_ = RIPPLE_PATCH * max(length(up.xy), 0.05);
    vec2 q = uWaveOrigin[7].xy + vUv * uWaveOrigin[7].z;
    float width = max(length(dFdx(q)), length(dFdy(q)));
    // Rapides : là où le lit descend vite.
    float rapid = river * smoothstep(0.035, 0.12, fall) * smoothstep(0.6, 3.0, shore);
    speed *= 1.0 + 1.5 * rapid;

    // 1. Le motif suit le courant. Il se déformerait sans fin : deux copies décalées d'une demi-période s'effacent tour à tour, avant que cela se voie.
    const float CYCLE = 4.0;
    vec2 drift = vec2(flow.x, -flow.y) * (1.0 + 1.5 * rapid) / patch_, wind = vec2(cos(uWindAngle), -sin(uWindAngle)) * 0.35 / patch_ * uTime;
    float first = fract(uTime / CYCLE), second = fract(uTime / CYCLE + 0.5), blend = abs(1.0 - 2.0 * first);
    vec3 a = ripples(q - drift * (first - 0.5) * CYCLE - wind * (1.0 - river), width), b = ripples(q - drift * (second - 0.5) * CYCLE - wind * (1.0 - river) + 0.43, width);
    vec3 r = mix(a, b, blend);
    // Un lac est ridé au large, lisse à l'abri de la rive, avec des plages de vent.
    float gust = clamp(1.0 + 1.6 * gusts(uWaveOrigin[6].xy + vUv * uWaveOrigin[6].z), 0.2, 1.8), breeze = clamp(0.25 + 0.35 * uWaveHeight, 0.15, 1.0);
    float strength = mix(0.045 * breeze * gust * mix(0.35, 1.0, smoothstep(2.0, 22.0, shore)), 0.036 + 0.036 * speed + 0.16 * rapid, river);
    vec2 slope = r.xy * strength;
    float sigma2 = 0.0006 + r.z * strength * strength * 2.0, sigma = sqrt(0.5 * sigma2);
    vec3 n = normalize(up - east * slope.x - north * slope.y);
    n = normalize(n + view * max(0.0, 0.02 - dot(n, view)));
    float cosV = max(dot(n, view), 0.02);

    // 2. Reflet. Près d'une rive, un regard rasant y voit la berge et ses arbres, hauts de quelques mètres, avant le ciel.
    float fresnel = 0.02 + 0.98 * pow(1.0 - cosV, 5.0 * exp(-2.69 * sigma)) / (1.0 + 22.7 * pow(sigma, 1.5));
    vec3 mirror = reflect(-view, n);
    mirror = normalize(mirror + up * (max(0.0, 0.02 - dot(mirror, up)) + 1.2 * sigma * (1.0 - cosV)));
    vec3 light = direct * max(mu, 0.0) + sky;
    float rise = dot(mirror, up) / max(length(mirror - up * dot(mirror, up)), 1e-3);
    float bank = (1.0 - smoothstep(0.5, 1.5, rise * max(shore, 0.5) / 4.0)) * (1.0 - smoothstep(18.0, 25.0, shore));
    vec3 reflected = mix(skyRadiance(mirror, up, mu), vec3(0.045, 0.060, 0.028) * light / PI, bank * 0.8) * fresnel;

    // 3. Éclat du Soleil sur les facettes bien tournées.
    vec3 glitter = vec3(0.0), hv = normalize(view + uSunDir);
    float hz = dot(hv, up);
    if (hz > 0.05 && mu > -0.02) {
        vec2 s = -vec2(dot(hv, east), dot(hv, north)) / hz - slope;
        float v = 0.5 * sigma2 + 0.0004, p = exp(-0.5 * dot(s, s) / v) / (2.0 * PI * v), f = 0.02 + 0.98 * pow(1.0 - max(dot(view, hv), 0.0), 5.0);
        glitter = direct * min(p * f / (4.0 * hz * hz * hz * hz * max(cosV, 0.08 + sigma)), 5.0);
    }

    // 4. L'eau douce est chargée : on n'y voit guère à plus de deux ou trois mètres. Sa teinte vient en partie de la photo, donc du lieu.
    float depth = mix(20.0 * (1.0 - exp(-shore / 30.0)), 3.5 * (1.0 - exp(-shore / 6.0)), river);
    vec3 through = exp(-mix(vec3(0.42, 0.16, 0.18), vec3(0.95, 0.60, 0.80), river) * depth * 2.0 * clamp(30.0 / uClarity, 0.5, 2.5));
    vec3 own = mix(vec3(0.010, 0.030, 0.038), vec3(0.030, 0.042, 0.026), river), tone = mix(own, min(ground, vec3(0.16)) * 0.7, 0.5);
    vec3 bed = mix(ground, vec3(0.20, 0.165, 0.11), 0.45) * 0.75;
    vec3 colour = (tone * (1.0 - through) + bed * through) * light / PI * (1.0 - fresnel) + reflected + glitter;

    // 5. Écume : traînées dans les rapides, plus denses au pied des seuils.
    float lace = mix(rippleNoise((q - drift * (first - 0.5) * CYCLE) * 96.0, 96.0).x * rippleNoise((q - drift * (first - 0.5) * CYCLE) * 40.0, 40.0).x,
                     rippleNoise((q - drift * (second - 0.5) * CYCLE + 0.43) * 96.0, 96.0).x * rippleNoise((q - drift * (second - 0.5) * CYCLE + 0.43) * 40.0, 40.0).x, blend);
    float foam = clamp(rapid * smoothstep(0.30 - 0.18 * rapid, 0.55, lace) * uFoam, 0.0, 0.85);
    gFace = n;
    gMirror = fresnel * (1.0 - foam) * (1.0 - 0.8 * bank);   // la berge approchée ci-dessus y est déjà
    return mix(colour, vec3(0.70) * (direct * max(dot(n, uSunDir), 0.0) + sky) / PI, foam);
}
