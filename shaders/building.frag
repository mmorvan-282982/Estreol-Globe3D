#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// BÂTIMENTS, couleur des pixels
//
// Rôle    : colore toits et murs avec le même Soleil, le même ciel et les mêmes ombres que le terrain.
// Entrée  : les valeurs de building.vert, les photos aériennes en mémoire et les cartes d'ombre.
// Sortie  : une luminance, comme terrain.frag. L'exposition et l'atmosphère viennent ensuite, dans composite.frag.
//
// Les toits prennent la photo aérienne si elle est disponible. Les murs prennent une photo prise
// depuis la rue quand StreetPhoto.cpp en a trouvé une ; sinon, ils gardent une teinte arbitraire.
layout(location = 0) in vec3 vRel;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in float vHeight;
layout(location = 3) in float vAltitude;
layout(location = 4) in vec2 vPhoto;
layout(location = 5) flat in float vIndex;
layout(location = 6) in vec2 vWall;
layout(location = 7) flat in float vFacade;
layout(location = 0) out vec4 oColor;

#include "building_draw.glsl"
BIND(0, 1) uniform sampler2D uTransmittance;       // lumière du Soleil restante après l'atmosphère, précalculée
BIND(0, 3) uniform sampler2DArray uPool[24];       // tuiles d'images, rangées par taille : les mêmes que pour le terrain
BIND(0, 7) uniform sampler2DArray uFacadeTex; // photos de façades, prises depuis la rue

// Table des photos : pour chaque case du niveau 19 (environ 50 m en France), la tuile d'image à lire. Elle couvre 256 × 256
// cases et se répète ; « key » contient donc une marque qui permet de reconnaître une case d'un autre endroit.
struct Photo { uint tile; uint key; vec2 offset; };
BLOCK(0, 6, std430) readonly buffer Photos { Photo photos[]; };

#include "atmosphere.glsl"
#include "shadow.glsl"

// Couleur de la photo aérienne à l'aplomb du pixel ; alpha vaut 0 s'il n'y en a pas.
vec4 roofPhoto() {
    // Variation d'un pixel à l'autre, prise avant tout branchement : elle choisit le niveau de détail de la photo.
    float finer = exp2(uMipBias);
    vec2 gx = dFdx(vPhoto) * finer, gy = dFdy(vPhoto) * finer;
    ivec2 cell = ivec2(uPhotoBase) + ivec2(floor(vPhoto));
    Photo p = photos[(cell.y & 255) * 256 + (cell.x & 255)];
    uint mark = uint((cell.x >> 8) & 255) << 16 | uint((cell.y >> 8) & 255) << 24;
    if (p.tile == 0u || (p.key & 0xffff0000u) != mark) return vec4(0.0);
    // Une photo plus grossière couvre plusieurs cases : on n'en lit que la part voulue.
    float scale = exp2(-float(p.key & 255u));
    vec3 at = vec3(p.offset + fract(vPhoto) * scale, float(p.tile >> 8));
    int pool = int(p.tile & 255u) - 1;
    vec4 c = vec4(0.0);
    // Un shader ne peut pas choisir librement une texture pour chaque pixel : la boucle les propose une à une.
    for (int i = 0; i < 24; ++i)
        if (i == pool) c = textureGrad(uPool[i], at, gx * scale, gy * scale);
    return vec4(c.rgb, c.a * float((p.key >> 8) & 255u) / 255.0);
}

void main() {
    // 1. Toit ou mur, selon l'orientation de la face.
    vec3 n = normalize(vNormal);
    // Un toit mesuré par LiDAR est signalé par -1 : même très pentu, il reste un toit.
    float roof = vFacade < -0.5 ? 1.0 : smoothstep(0.5, 0.9, dot(n, uUp));

    // 2. Teinte de base, un peu différente d'un bâtiment à l'autre pour distinguer les volumes accolés.
    float tint = fract(sin(vIndex * 12.9898) * 43758.5453);
    vec3 albedo = mix(vec3(0.42, 0.39, 0.34), mix(vec3(0.27, 0.26, 0.26), vec3(0.38, 0.26, 0.20), tint), roof) * (0.88 + 0.24 * fract(tint * 7.31));

    // 3. Photo aérienne sur les toits.
    if (uRoofPhoto == 1) {
        vec4 photo = roofPhoto();
        albedo = mix(albedo, photo.rgb, photo.a * roof);
    }

    // 3 bis. Photo de rue sur les murs. L'exposition d'une photo est inconnue : sa clarté moyenne a déjà été ramenée à celle d'un
    // mur courant, ce qui garde les couleurs et le dessin sans faire briller la façade.
    vec4 facade = texture(uFacadeTex, vec3(vWall.x, 1.0 - vWall.y, max(vFacade - 1.0, 0.0)), uMipBias);
    if (uFacades == 1 && vFacade > 0.5) albedo = mix(albedo, facade.rgb, facade.a * (1.0 - roof));

    // 4. Lumière directe du Soleil, filtrée par l'atmosphère et coupée par les ombres portées.
    float mu = dot(uUp, uSunDir);       // sinus de la hauteur du Soleil
    vec3 sun = sunTransmittance(uTransmittance, R_GROUND + max(vAltitude, 0.0) * 0.001, mu) * sunVisibility(n);

    // 5. Lumière bleue du ciel. Un mur en voit la moitié, et moins encore près du sol.
    float skyLevel = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), skyLevel) * skyLevel * 0.55;
    float skyView = mix(1.0, mix(0.5 * mix(0.55, 1.0, smoothstep(0.0, 9.0, vHeight)), 1.0, roof), uSkyOcclusion);

    // 6. Un peu de lumière renvoyée par le sol vers les murs, puis somme des trois.
    vec3 bounce = sun * max(mu, 0.0) * 0.10 * (1.0 - roof);
    vec3 irradiance = sun * max(dot(n, uSunDir), 0.0) + sky * skyView + bounce;
    oColor = vec4(albedo * irradiance / PI, 1.0);
}
