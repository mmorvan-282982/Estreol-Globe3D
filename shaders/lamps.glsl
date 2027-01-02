// PHARES, partie de composite.frag
//
// Rôle    : dessine les faisceaux tournants dans l'air, l'éclat de la lampe, et la lumière qui balaie le sol.
// Entrée  : jusqu'à huit feux, placés et orientés par le moteur à chaque image.
// Principe : un faisceau est un cône très étroit. La lumière qu'il renvoie vers l'œil le long d'un regard a une formule exacte ou presque : il suffit du point
//            où les deux droites se croisent au plus près. Aucune marche n'est nécessaire.

// Angle horizontal entre une direction et le faisceau k d'un feu.
float beamAngle(int lamp, int k) {
    int flashes = max(int(uLampBeams[lamp].x), 1);
    return uLampBeams[lamp].w + 6.2831853 * float(k / flashes) / max(uLampBeams[lamp].z, 1.0) + float(k % flashes) * uLampBeams[lamp].y;
}
const float BEAM = 0.011;               // demi-ouverture horizontale (rad), élargie pour rester visible
const float THROUGH = 9000.0;           // distance au bout de laquelle le faisceau s'éteint (m)

// dir : direction du regard ; far : distance de la surface vue (m), très grande pour le ciel ; p : surface, own : sa couleur propre, n : son orientation.
vec3 lampLight(vec3 dir, float far, bool ground, vec3 own, vec3 n, sampler2D depthMap) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < uLampCount; ++i) {
        vec3 at = uLampPlace[i].xyz, glow = uLampLight[i].rgb;
        vec3 up = normalize(uCamKm * 1000.0 + at), east = normalize(vec3(-up.y, up.x, 0.0) + vec3(0.0, 1e-7, 0.0)), north = cross(up, east);
        int beams = min(int(uLampBeams[i].x) * int(uLampBeams[i].z), 8);
        float aimed = 0.0;
        for (int k = 0; k < beams; ++k) {
            float a = beamAngle(i, k);
            vec3 axis = north * cos(a) + east * sin(a);
            // 1. Faisceau dans l'air. s : distance le long du regard, t : le long du faisceau, au point où ils se frôlent.
            float c = dot(dir, axis), d = dot(at, dir), e = dot(at, axis), q = max(1.0 - c * c, 1e-5);
            float t = clamp((d * c - e) / q, 0.0, THROUGH * 3.0), s = clamp(t * c + d, 0.0, far);
            t = clamp(s * c - e, 0.0, THROUGH * 3.0);
            float r = 1.0 + BEAM * t, gap = length(dir * s - at - axis * t);
            float phase = 0.35 + 1.6 * pow(max(c, 0.0), 6.0) + 0.5 * pow(max(-c, 0.0), 4.0);      // la brume renvoie surtout vers l'avant
            sum += glow * uLampPlace[i].w * phase * exp(-gap * gap / (r * r) - t / THROUGH) / (r * max(sqrt(q), 0.03)) * 0.010;
            // 2. Éclat : le faisceau passe sur l'œil.
            vec3 eye = -at;
            float off = acos(clamp(dot(normalize(eye - up * dot(eye, up)), axis), -1.0, 1.0));
            aimed += exp(-off * off / (2.6 * BEAM * BEAM));
            // 3. Sol balayé.
            if (ground) {
                vec3 to = dir * far - at;
                float w = length(to);
                float side = acos(clamp(dot(normalize(to - up * dot(to, up)), axis), -1.0, 1.0)), high = dot(to, up) / w;
                sum += own * glow * max(dot(n, -to / w), 0.0) * exp(-side * side / (2.0 * BEAM * BEAM) - high * high * 60.0 - w / THROUGH) * 260.0 / (400.0 + w * w * 0.02);
            }
        }
        // Lampe elle-même, si rien ne la cache : un point, et un halo qui grandit quand le faisceau passe.
        float away = length(at);
        vec3 seen = at / away;
        float front = dot(seen, uForward);
        if (front > 0.02) {
            vec2 uv = vec2(dot(seen, uRight) / (uTan.x * uTan.x), dot(seen, uCamUp) / (uTan.y * uTan.y)) / front * vec2(0.5, -0.5) + 0.5;
            float there = all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0))) ? uNear / max(textureLod(depthMap, uv, 0.0).r, 1e-9) : 1e9;
            float open = there > away * front * 0.97 - 6.0 ? 1.0 : 0.0, a = acos(clamp(dot(dir, seen), -1.0, 1.0)), core = max(1.6 / away, 0.0009);
            sum += glow * open * (0.5 * exp(-a * a / (core * core)) + aimed * (4.0 * exp(-a * a / (core * core * 9.0)) + 0.06 * exp(-a * 26.0))) * exp(-away / 30000.0);
        }
    }
    return sum;
}
