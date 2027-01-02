// LANCER DE RAYONS (Vulkan ray query), partie commune aux variantes GF_RAYS de terrain, building, tree, light et reflect
//
// Rôle    : interroge la géométrie réelle des bâtiments et du relief proches, au lieu de ce que montre l'écran ou une carte d'ombre.
// Données : une structure d'accélération par cellule de bâtiments et par tuile de relief, réunies à chaque image par GlobeRays.cpp. Origine : la caméra.
// Limite  : ni les arbres ni les treillis n'y figurent ; les cartes d'ombre et les calculs à l'écran s'en chargent.
BIND(0, 10) uniform accelerationStructureEXT uWorld;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Faces { uint f[]; };   // par triangle : orientation, puis teinte
struct Solid { uvec2 faces; uint kind, unused; vec4 tint; };      // même ordre que RaySolid dans GlobeRenderer.h
BLOCK(0, 11, std430) readonly buffer Solids { Solid solids[]; };

const uint HOUSES = 1u, GROUND = 2u;    // masques des deux familles

// Tirage par pixel, réparti comme un bruit bleu ; il change d'une image à l'autre quand elles sont cumulées.
float rayGrain(vec2 px) { return fract(52.9829189 * fract(dot(px + 5.588238 * float(uRayFrame & 63), vec2(0.06711056, 0.00583715)))); }

bool blocked(vec3 from, vec3 dir, float far, uint mask) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, uWorld, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, mask, from, 0.0, dir, far);
    rayQueryProceedEXT(q);
    return rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

struct Hit { float t; vec3 normal, albedo; };
bool meet(vec3 from, vec3 dir, float far, uint mask, out Hit o) {
    o = Hit(far, -dir, vec3(0.0));
    rayQueryEXT q;
    rayQueryInitializeEXT(q, uWorld, gl_RayFlagsOpaqueEXT, mask, from, 0.0, dir, far);
    rayQueryProceedEXT(q);
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    o.t = rayQueryGetIntersectionTEXT(q, true);
    Solid s = solids[rayQueryGetIntersectionInstanceCustomIndexEXT(q, true)];
    o.normal = normalize(uCamKm);
    o.albedo = s.tint.rgb;
    if (s.kind == HOUSES) {
        int k = rayQueryGetIntersectionPrimitiveIndexEXT(q, true) * 2;
        Faces f = Faces(s.faces);
        o.normal = normalize(unpackSnorm4x8(f.f[k]).xyz);
        vec3 c = unpackUnorm4x8(f.f[k + 1]).rgb;
        o.albedo = c * c * 0.75;        // teinte sRGB, ramenée à peu près en lumière linéaire
    }
    if (dot(o.normal, dir) > 0.0) o.normal = -o.normal;
    return true;
}

// Deux axes perpendiculaires à une direction.
void axesOf(vec3 n, out vec3 a, out vec3 b) {
    a = normalize(abs(n.z) < 0.9 ? cross(n, vec3(0.0, 0.0, 1.0)) : cross(n, vec3(1.0, 0.0, 0.0)));
    b = cross(n, a);
}
// Point de départ décollé de sa surface ; l'écart grandit avec la distance, comme l'erreur de la profondeur.
vec3 liftOff(vec3 p, vec3 n) { return p + n * (0.03 + 0.0012 * length(p)); }

// Part du Soleil qui atteint un point, entre les bâtiments. Le disque du Soleil a un diamètre de 0,53° : l'ombre est nette au pied d'un mur et floue au loin.
float raySun(vec3 p, vec3 n) {
    if (dot(n, uSunDir) <= 0.0) return 1.0;      // déjà dans sa propre ombre
    vec3 a, b, from = liftOff(p, n);
    axesOf(uSunDir, a, b);
    int count = length(p) < 500.0 ? 4 : 1;
    float turn = 6.2831853 * rayGrain(gl_FragCoord.xy), lit = 0.0, wide = 0.0047 * clamp(uShadowSoftness / 1.5, 0.0, 6.0);
    for (int i = 0; i < count; ++i) {
        float t = float(i) * 2.39996 + turn, r = sqrt((float(i) + 0.5) / float(count)) * wide;
        lit += blocked(from, normalize(uSunDir + (a * cos(t) + b * sin(t)) * r), 4000.0, HOUSES) ? 0.0 : 1.0;
    }
    return lit / float(count);
}
