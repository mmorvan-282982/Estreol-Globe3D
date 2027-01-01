// EAUX INTÉRIEURES, partie de terrain.frag
//
// Rôle    : donne la luminance d'un pixel de fleuve, de rivière ou de lac.
// Entrée  : la distance à la rive et le courant, tirés de la carte par Rivers.cpp, le relief, la photo aérienne, le Soleil et le ciel.
//
// Étapes  : 0. écoulement déduit du gradient d'altitude : sens, vitesse, rapides, chutes, remous (readStream)
//           1. rides poussées par le vent et emportées par le courant  2. reflet du ciel et de la berge  3. éclat du Soleil
//           4. couleur de l'eau et du fond  5. écume des rapides et du bassin  6. nappe des chutes
// La mer a de longues vagues ; ici, l'eau est lisse et porte des rides de quelques décimètres à quelques mètres.
const float RIPPLE_PATCH = 64.0;    // côté du motif de rides (m), comme kRipplePatch

// Tirage de 0 à 1 attaché à un point entier. Calculé sur des entiers : aucun motif régulier, même vu de loin.
float rippleHash(vec2 p, vec2 period) {
    uvec2 v = uvec2(mod(p, period));
    uint h = v.x * 374761393u + v.y * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float((h ^ (h >> 16u)) & 65535u) / 65535.0;
}
// Bruit continu et ses deux pentes, qui se répètent avec la période donnée.
vec3 rippleNoise(vec2 p, vec2 period) {
    vec2 i = floor(p), f = fract(p), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = rippleHash(i, period), b = rippleHash(i + vec2(1, 0), period), c = rippleHash(i + vec2(0, 1), period), d = rippleHash(i + vec2(1, 1), period), k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}
vec3 rippleNoise(vec2 p, float period) { return rippleNoise(p, vec2(period)); }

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

// ÉCOULEMENT. La carte donne le tracé et le sens général du cours d'eau ; le relief donne tout le reste.
const float GRAVITY = 9.81;
struct Stream {
    vec2 dir;       // sens local de l'eau, vers l'est et le nord
    float speed;    // vitesse (m/s)
    float slope;    // pente de la surface dans le sens du courant
    float fall;     // 1 sur une chute ou une cascade
    vec2 grade;     // gradient du relief, lissé
    float drop;     // hauteur déjà tombée depuis le bord de la chute (m)
    float below;    // hauteur restant à tomber (m)
    float churn;    // brassage au pied d'une chute, de 0 à 1, qui s'éteint vers l'aval
};

// Altitude (m) en un point de la tuile. Hors du relief chargé, le terrain est prolongé selon sa pente, pour que le courant ne change pas au raccord.
float bedHeight(vec2 uv, float side) {
    vec2 p = uv * uHeightUv.xy + uHeightUv.zw, margin = 0.5 / vec2(textureSize(uHeightTex, 0)), c = clamp(p, margin, 1.0 - margin);
    vec2 past = (p - c) / uHeightUv.xy * side, g = textureLod(uDerivedTex, c, 0.0).xy;
    return textureLod(uHeightTex, c, 0.0).r + dot(g * min(1.0, 0.15 / max(length(g), 1e-4)), vec2(past.x, -past.y));
}
// 1 si le point est en eau, 0 à terre.
float wetAt(int map, vec2 uv) {
    vec2 p = clamp(uv * uLayers[map].uv.xy + uLayers[map].uv.zw, 0.0, 1.0);
    float a = textureLod(uPool[int(uLayers[map].tile.x)], vec3(p, uLayers[map].tile.y), 0.0).a;
    return smoothstep(-0.5, 0.5, (a * 2.0 - 1.0) * uLayers[map].info.z);
}

// map : place de la carte d'eau parmi les couches ; flow : courant lu dans la carte (m/s) ; shore : distance à la rive (m) ; h : altitude (m).
Stream readStream(int map, vec2 flow, float shore, float h) {
    float base = length(flow);
    Stream s = Stream(vec2(1.0, 0.0), base, 0.0, 0.0, vec2(0.0), 0.0, 0.0, 0.0);
    if (base < 0.03 || uHasElevation == 0) return s;    // lac
    float side = uWaveOrigin[7].z * RIPPLE_PATCH * max(length(vUp.xy) / length(vUp), 0.05);   // côté de la tuile (m)
    vec2 axis = flow / base;
    // Gradient moyen sur une dizaine de mètres : un pixel isolé du relief porte surtout du bruit.
    float texel = side / (uHeightUv.x * float(textureSize(uHeightTex, 0).x));
    s.grade = textureLod(uDerivedTex, vUv * uHeightUv.xy + uHeightUv.zw, max(0.0, log2(8.0 / texel))).xy;
    float steep = length(s.grade);
    vec2 downhill = -s.grade / max(steep, 1e-4);

    // Chute : pente forte, avec de l'eau juste au-dessus. Une paroi de gorge qui déborde un peu sur la carte a de la terre au-dessus : ce n'en est pas une.
    // L'eau y suit la ligne de plus grande pente, et non l'axe du fleuve : en fer à cheval, elle tombe de tous les côtés.
    float reach = clamp(4.0 * shore, 3.0, 24.0);
    float fed = max(wetAt(map, vUv - vec2(downhill.x, -downhill.y) * reach / side), smoothstep(0.3, 0.7, dot(axis, downhill)));
    s.fall = smoothstep(0.16, 0.48, steep) * fed;
    s.dir = normalize(mix(axis, downhill, s.fall) + axis * 1e-3);
    vec2 ahead = vec2(s.dir.x, -s.dir.y) / side;        // un mètre vers l'aval, en part de tuile

    // Pente de la ligne d'eau sur 80 m. Il faut qu'elle descende des deux côtés : le bruit du relief, lui, monte d'un côté.
    const float SPAN = 40.0;
    float here = clamp(-dot(s.grade, s.dir), -0.3, 0.3);
    float upper = mix(here, (bedHeight(vUv - ahead * SPAN, side) - h) / SPAN, wetAt(map, vUv - ahead * SPAN));
    float lower = mix(here, (h - bedHeight(vUv + ahead * SPAN, side)) / SPAN, wetAt(map, vUv + ahead * SPAN));
    s.slope = clamp(min(0.5 * (upper + lower), 0.002 + 1.1 * max(min(upper, lower), 0.0)) - 0.0015, 0.0, 0.5);
    // Sans axe connu, la carte longe la rive au hasard, lentement : le relief dit alors de quel côté descend l'eau.
    float turn = (1.0 - smoothstep(0.2, 0.4, base)) * (1.0 - smoothstep(-0.006, -0.002, 0.5 * (upper + lower)));
    s.dir *= 1.0 - 2.0 * step(0.5, turn);

    // Vitesse : formule de Manning-Strickler, V = R^(2/3) S^(1/2) / n, sans beaucoup dépasser le régime critique. Le frottement ralentit l'eau près des rives.
    float depth = 0.4 + 3.1 * (1.0 - exp(-shore / 8.0));
    float pulled = pow(depth, 0.667) * sqrt(s.slope) / 0.035, calm = base * mix(0.45, 1.0, 1.0 - exp(-shore / 4.0));
    s.speed = min(sqrt(calm * calm + pulled * pulled), 1.3 * sqrt(GRAVITY * depth) + calm);

    // Vers l'amont, tant qu'on reste dans l'eau : hauteur du bord de la chute, et brassage qu'elle laisse derrière elle.
    const float STEPS[8] = float[8](3.0, 7.0, 13.0, 22.0, 36.0, 58.0, 92.0, 140.0);
    float open = 1.0, last = h, at = 0.0, lip = h, high = 0.0, cliff = 0.0;
    vec2 place = vec2(0.0);             // tronçon qui contient la plus forte chute
    for (int i = 0; i < 8 && open > 0.01; ++i) {
        vec2 p = vUv - ahead * STEPS[i];
        open *= wetAt(map, p);
        float up = bedHeight(p, side), found = open * smoothstep(0.22, 0.60, (up - last) / min(STEPS[i] - at, 15.0)) * max(up - h, 0.0);
        if (i < 6) lip = mix(lip, max(lip, up), open);
        if (found > high) { high = found; cliff = 0.5 * (up + last); place = vec2(at, STEPS[i]); }
        last = up;
        at = STEPS[i];
    }
    if (high > 0.0) {                   // distance exacte de cette chute, par dichotomie : sans elle, l'écume s'arrêterait par paliers
        for (int i = 0; i < 5; ++i) {
            float middle = 0.5 * (place.x + place.y);
            if (bedHeight(vUv - ahead * middle, side) < cliff) place.x = middle; else place.y = middle;
        }
        s.churn = (1.0 - exp(-high / 4.0)) * exp(-place.x / (6.0 + 1.3 * high)) * (1.0 - smoothstep(70.0, 135.0, place.x));
    }
    s.drop = lip - h;
    s.below = max(h - bedHeight(vUv + ahead * 22.0, side), 0.0);
    s.speed += 2.0 * s.churn * (1.0 - s.fall);
    return s;
}

// Motif étiré dans le sens du courant. Le motif du sol se répète tous les 64 m : pour qu'une rotation ne crée pas de raccord, seules des directions
// entières conviennent. Les deux plus proches du courant sont mélangées, ce qui évite aussi la torsion d'un repère qui tournerait avec lui.
void lattice(vec2 d, out vec2 a, out vec2 b, out float share) {
    const vec2 WAY[9] = vec2[9](vec2(1, 0), vec2(4, 1), vec2(2, 1), vec2(4, 3), vec2(1, 1), vec2(3, 4), vec2(1, 2), vec2(1, 4), vec2(0, 1));
    const float ANGLE[9] = float[9](0.0, 0.244979, 0.463648, 0.643501, 0.785398, 0.927295, 1.107149, 1.325818, 1.570797);
    float angle = atan(d.y, d.x);
    if (angle < 0.0) angle += 2.0 * PI;
    int quarter = min(int(angle / (0.5 * PI)), 3);
    angle = clamp(angle - float(quarter) * 0.5 * PI, 0.0, 0.5 * PI);
    int i = 0;
    while (i < 7 && angle >= ANGLE[i + 1]) ++i;
    a = WAY[i];
    b = WAY[i + 1];
    share = smoothstep(0.15, 0.85, (angle - ANGLE[i]) / (ANGLE[i + 1] - ANGLE[i]));
    for (int k = 0; k < quarter; ++k) { a = vec2(-a.y, a.x); b = vec2(-b.y, b.x); }
}
// q : place dans le motif ; way : direction entière ; turns : ondulations par motif, le long puis en travers. Rend la valeur et sa pente vers l'aval.
vec2 streak(vec2 q, vec2 way, vec2 turns, float shift) {
    vec2 k = max(round(turns / length(way)), 1.0);
    return rippleNoise(vec2(dot(q, way) * k.x, dot(q, vec2(-way.y, way.x)) * k.y) + shift, k).xy;
}
vec2 streaks(vec2 q, vec2 a, vec2 b, float share, vec2 turns, float shift) {
    vec2 v = mix(streak(q, a, turns, shift), streak(q, b, turns, shift + 0.37), share);
    return vec2(0.5 + (v.x - 0.5) / sqrt(share * share + (1.0 - share) * (1.0 - share)), v.y);   // même contraste partout
}

// Nappe d'une chute, de 0 à 1 : filets serrés en travers, longs dans le sens de la chute. La seconde coordonnée est l'altitude, et non la place sur le
// sol : vue de dessus, une paroi n'a presque pas d'étendue, et un motif posé à plat y serait étiré.
float curtain(vec2 q, vec2 a, vec2 b, float share, float height, vec2 pixel) {
    const vec4 ACROSS = vec4(12.0, 38.0, 110.0, 290.0), LENGTH = vec4(26.0, 13.0, 6.0, 2.6), FORCE = vec4(0.26, 0.30, 0.26, 0.18);
    float sum = 0.5;
    for (int i = 0; i < 4; ++i) {
        float keep = (1.0 - smoothstep(0.3, 0.9, pixel.x * ACROSS[i])) * (1.0 - smoothstep(0.3, 0.9, pixel.y / LENGTH[i]));
        if (keep <= 0.0) continue;
        vec2 ka = vec2(max(round(ACROSS[i] / length(a)), 1.0), 4096.0), kb = vec2(max(round(ACROSS[i] / length(b)), 1.0), 4096.0);
        float y = height / LENGTH[i] + float(i) * 7.3;
        float va = rippleNoise(vec2(dot(q, vec2(-a.y, a.x)) * ka.x, y), ka).x, vb = rippleNoise(vec2(dot(q, vec2(-b.y, b.x)) * kb.x, y + 0.5), kb).x;
        sum += (mix(va, vb, share) - 0.5) / sqrt(share * share + (1.0 - share) * (1.0 - share)) * FORCE[i] * keep * 1.7;
    }
    return clamp(sum, 0.0, 1.0);
}

vec3 shadeInland(vec3 ground, float shore, Stream stream, float h, vec3 up, vec3 east, vec3 north, vec3 view, vec3 direct, vec3 sky, float mu) {
    float speed = stream.speed, river = smoothstep(0.03, 0.10, speed), patch_ = RIPPLE_PATCH * max(length(up.xy), 0.05);
    vec2 q = uWaveOrigin[7].xy + vUv * uWaveOrigin[7].z;
    float width = max(length(dFdx(q)), length(dFdy(q))), tall = max(fwidth(h), 1e-3);
    // Rapides : là où la ligne d'eau descend vite.
    float rapid = river * smoothstep(0.010, 0.060, stream.slope) * smoothstep(0.3, 2.5, shore) * (1.0 - stream.fall);
    float churn = river * stream.churn * (1.0 - stream.fall), rough = max(rapid, churn);

    // 1. Le motif suit le courant. Il se déformerait sans fin : deux copies décalées d'une demi-période s'effacent tour à tour, avant que cela se voie.
    // Le départ varie d'un endroit à l'autre, sinon toute la rivière battrait en même temps.
    const float CYCLE = 2.0;
    vec2 drift = vec2(stream.dir.x, -stream.dir.y) * min(speed, 7.0) * river / patch_, wind = vec2(cos(uWindAngle), -sin(uWindAngle)) * 0.35 / patch_ * uTime;
    float beat = uTime / CYCLE + 0.6 * rippleNoise(q, 1.0).x + 0.4 * rippleNoise(q * 2.0 + 0.3, 2.0).x;   // varie lentement : plus serré, il étirerait le motif en lignes
    float first = fract(beat), second = fract(beat + 0.5), blend = abs(1.0 - 2.0 * first);
    vec2 qa = q - drift * (first - 0.5) * CYCLE, qb = q - drift * (second - 0.5) * CYCLE + 0.43;
    vec3 a = ripples(qa - wind * (1.0 - river), width), b = ripples(qb - wind * (1.0 - river), width);
    vec3 r = mix(a, b, blend);
    // Un lac est ridé au large, lisse à l'abri de la rive, avec des plages de vent.
    float gust = clamp(1.0 + 1.6 * gusts(uWaveOrigin[6].xy + vUv * uWaveOrigin[6].z), 0.2, 1.8), breeze = clamp(0.25 + 0.35 * uWaveHeight, 0.15, 1.0);
    float strength = mix(0.045 * breeze * gust * mix(0.35, 1.0, smoothstep(2.0, 22.0, shore)), 0.030 + 0.036 * min(speed, 3.0) + 0.12 * rough, river);
    // Ondes stationnaires des rapides : leurs crêtes barrent le courant et restent sur place pendant que l'eau passe. Leur longueur vaut 2 pi V² / g.
    vec2 la = vec2(1.0, 0.0), lb = vec2(0.0, 1.0);
    float share = 0.0, crest = 0.0;
    if (river > 0.0) lattice(vec2(stream.dir.x, -stream.dir.y), la, lb, share);
    // Plages : même une rivière calme porte des taches lisses et ridées, que le courant emporte et qui le rendent visible. Irrégulières et peu allongées :
    // des bandes longues et parallèles feraient des lignes artificielles.
    float vein = 0.0, seen = river * (1.0 - smoothstep(0.25, 0.8, width * 16.0));
    if (seen > 0.0) {
        vec2 bend = vec2(rippleNoise(q * 5.0 + 0.7, 5.0).x, rippleNoise(q * 5.0 + 0.2, 5.0).x) * 0.10;
        float va = rippleNoise((qa + bend) * 7.0, 7.0).x * 0.6 + rippleNoise((qa - bend) * 17.0, 17.0).x * 0.4, vb = rippleNoise((qb + bend) * 7.0, 7.0).x * 0.6 + rippleNoise((qb - bend) * 17.0, 17.0).x * 0.4;
        vein = (mix(va, vb, blend) - 0.5) * seen * (1.0 - rough);
        strength *= clamp(1.0 + 2.4 * vein, 0.35, 2.0);
    }
    vec2 slope = r.xy * strength;
    if (rapid > 0.0) {
        float longer = smoothstep(2.2, 4.5, speed);
        for (int i = 0; i < 2; ++i) {
            vec2 turns = i == 0 ? vec2(24.0, 9.0) : vec2(11.0, 4.0);
            float keep = (1.0 - smoothstep(0.25, 0.8, width * turns.x)) * (i == 0 ? 1.0 - 0.7 * longer : longer);
            if (keep <= 0.0) continue;
            vec2 w = streaks(q + drift * 0.02 * sin(uTime * 1.3 + 6.0 * beat), la, lb, share, turns, float(i) * 0.61);
            slope += stream.dir * w.y * 0.17 * rapid * keep;
            crest += (w.x - 0.5) * keep;
        }
    }
    float sigma2 = 0.0006 + r.z * strength * strength * 2.0 + 0.02 * rough, sigma = sqrt(0.5 * sigma2);
    // La surface penche comme le lit : à peine dans un rapide, tout à fait dans une chute.
    vec2 lean = stream.dir * -stream.slope * (1.0 - stream.fall) + stream.grade * stream.fall;
    vec3 plane = normalize(up - (east * lean.x + north * lean.y) * uExaggeration);
    vec3 n = normalize(plane - east * slope.x - north * slope.y);
    n = normalize(n + view * max(0.0, 0.02 - dot(n, view)));
    float cosV = clamp(dot(n, view), 0.02, 1.0);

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
    if (hz > 0.05 && mu > -0.02 && stream.fall < 1.0) {
        vec2 s = -vec2(dot(hv, east), dot(hv, north)) / hz - slope;
        float v = 0.5 * sigma2 + 0.0004, p = exp(-0.5 * dot(s, s) / v) / (2.0 * PI * v), f = 0.02 + 0.98 * pow(1.0 - max(dot(view, hv), 0.0), 5.0);
        glitter = direct * min(p * f / (4.0 * hz * hz * hz * hz * max(cosV, 0.08 + sigma)), 5.0) * (1.0 - stream.fall);
    }

    // 4. L'eau douce est chargée : on n'y voit guère à plus de deux ou trois mètres. Sa teinte vient en partie de la photo, donc du lieu.
    float depth = mix(20.0 * (1.0 - exp(-shore / 30.0)), 3.5 * (1.0 - exp(-shore / 6.0)), river);
    vec3 through = exp(-mix(vec3(0.42, 0.16, 0.18), vec3(0.95, 0.60, 0.80), river) * depth * 2.0 * clamp(30.0 / uClarity, 0.5, 2.5));
    vec3 own = mix(vec3(0.010, 0.030, 0.038), vec3(0.030, 0.042, 0.026), river), tone = mix(own, min(ground, vec3(0.16)) * 0.7, 0.5);
    tone += vec3(0.030, 0.085, 0.075) * max(churn, 0.45 * rapid);      // les bulles entraînées sous la surface renvoient une lumière verte
    tone *= 1.0 + 0.25 * vein;
    vec3 bed = mix(ground, vec3(0.20, 0.165, 0.11), 0.45) * 0.75;
    vec3 colour = (tone * (1.0 - through) + bed * through) * light / PI * (1.0 - fresnel) + reflected + glitter;

    // 5. Écume : crêtes des rapides, puis traînées étirées par le courant ; nappes brassées au pied des chutes, qui se défont vers l'aval.
    float foam = 0.0;
    vec3 white = vec3(0.70) * (direct * max(dot(n, uSunDir), 0.0) + sky) / PI;
    if (rough > 0.0) {
        float fine = 1.0 - smoothstep(0.25, 0.9, width * 96.0), broad = 1.0 - smoothstep(0.3, 0.9, width * 30.0), lace = 0.5;
        if (broad > 0.0) {
            // Filets dans un rapide ; paquets arrondis et de toutes tailles dans un bassin, où l'eau tourbillonne au lieu de filer.
            float boil = churn / max(rough, 1e-3);
            vec2 eddy = (vec2(rippleNoise(q * 9.0 + 0.1, 9.0).x, rippleNoise(q * 9.0 + 0.6, 9.0).x) - 0.5) * 0.09 * boil;
            float la_ = mix(streaks(qa, la, lb, share, vec2(9.0, 24.0), 0.0).x, 0.55 * rippleNoise((qa + eddy) * 9.0, 9.0).x + 0.45 * rippleNoise((qa - eddy) * 21.0, 21.0).x, boil) * 0.6 + rippleNoise((qa + eddy) * 46.0, 46.0).x * 0.4;
            float lb_ = mix(streaks(qb, la, lb, share, vec2(9.0, 24.0), 0.0).x, 0.55 * rippleNoise((qb + eddy) * 9.0, 9.0).x + 0.45 * rippleNoise((qb - eddy) * 21.0, 21.0).x, boil) * 0.6 + rippleNoise((qb + eddy) * 46.0, 46.0).x * 0.4;
            lace += (mix(la_, lb_, blend) - 0.5) * broad;
            if (fine > 0.0) lace += (mix(rippleNoise(qa * 96.0, 96.0).x + 0.5 * rippleNoise(qa * 230.0, 230.0).x, rippleNoise(qb * 96.0, 96.0).x + 0.5 * rippleNoise(qb * 230.0, 230.0).x, blend) - 0.75) * 0.60 * fine;
        }
        float amount = max(0.52 * rapid * smoothstep(1.5, 4.5, speed) + 0.55 * rapid * crest, 1.15 * churn);
        foam = clamp(smoothstep(0.88 - 0.78 * amount, 1.12 - 0.66 * amount, lace + 0.16) * smoothstep(0.02, 0.30, amount) * uFoam, 0.0, 0.94);
        white *= 0.80 + 0.45 * lace;
    }
    colour = mix(colour, white, foam);

    // 6. Chute. L'eau quitte le bord lisse et verte, puis se déchire en tombant. Un filet se trouvait, t secondes plus tôt, v t - g t² / 2 plus haut : le motif
    // accélère et s'allonge comme l'eau réelle, sans jamais se replier. Deux copies se relaient, comme plus haut.
    if (stream.fall > 0.0) {
        const float TIME = 1.6;
        float v = min(sqrt(speed * speed + 2.0 * GRAVITY * max(stream.drop, 0.3)), 28.0), turn = uTime / TIME + 0.8 * rippleNoise(q * 5.0, 5.0).x;
        float sheet[2];
        vec2 pixel = vec2(width, tall);
        for (int i = 0; i < 2; ++i) {
            float t = min(fract(turn + 0.5 * float(i)) * TIME, v / GRAVITY);
            sheet[i] = curtain(q + 0.43 * float(i), la, lb, share, h + v * t - 0.5 * GRAVITY * t * t, pixel);
        }
        float even = abs(1.0 - 2.0 * fract(turn)), veil = 0.5 + (mix(sheet[0], sheet[1], even) - 0.5) / sqrt(even * even + (1.0 - even) * (1.0 - even));
        float torn = 1.0 - exp(-max(stream.drop, 0.0) / 3.5), spray = smoothstep(9.0, 0.0, stream.below) * smoothstep(6.0, 25.0, stream.drop);
        float cover = clamp(mix(0.10, 0.90, torn) + (veil - 0.5) * mix(0.9, 1.1, torn), 0.0, 1.0) * mix(1.0, min(uFoam, 1.0), 0.5);
        // L'écume diffuse la lumière dans sa masse : elle reste claire même de biais. Le creux entre deux filets est plus sombre.
        float lit = max((dot(plane, uSunDir) + 0.3) / 1.3, 0.0), dome = 0.55 + 0.45 * dot(plane, up);
        vec3 received = direct * lit + sky * dome;
        vec3 glass = (vec3(0.020, 0.105, 0.080) + 0.25 * tone) * received / PI * 1.5 + reflected * 0.6;
        vec3 body = vec3(0.74, 0.77, 0.78) * mix(0.50, 1.12, smoothstep(0.15, 0.80, veil)) * received / PI;
        vec3 mist = vec3(0.78) * (direct * (0.25 + 0.4 * max(mu, 0.0)) + sky) / PI;
        colour = mix(colour, mix(mix(glass, body, cover), mist, 0.65 * spray), stream.fall);
        foam = mix(foam, max(cover, spray), stream.fall);
        n = normalize(mix(n, plane, stream.fall));
    }
    gFace = n;
    gMirror = fresnel * (1.0 - foam) * (1.0 - 0.8 * bank) * (1.0 - stream.fall);   // la berge approchée ci-dessus y est déjà
    return colour;
}
