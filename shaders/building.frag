#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef GF_RAYS                           // variante compilée avec -DGF_RAYS, pour les cartes qui lancent des rayons
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#endif
#include "common.glsl"
// BÂTIMENTS, couleur des pixels
//
// Rôle    : colore toits et murs avec le même Soleil, le même ciel et les mêmes ombres que le terrain.
// Entrée  : les valeurs de building.vert, les photos aériennes en mémoire et les cartes d'ombre.
// Sortie  : une luminance, comme terrain.frag. L'exposition et l'atmosphère viennent ensuite, dans composite.frag.
//
// Les toits prennent la photo aérienne si elle est disponible. Les murs prennent une photo prise
// depuis la rue quand StreetPhoto.cpp en a trouvé une ; sinon, la texture en relief de leur famille, peinte par
// FacadeModels.cpp : enduit, brique, pierre de taille...
layout(location = 0) in vec3 vRel;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in float vHeight;
layout(location = 3) in float vAltitude;
layout(location = 4) in vec2 vPhoto;
layout(location = 5) flat in float vIndex;
layout(location = 6) in vec2 vWall;
layout(location = 7) flat in float vFacade;
layout(location = 8) in vec2 vCell;
layout(location = 9) flat in uvec4 vLook;
layout(location = 10) flat in vec4 vTint;
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oMatter;                       // couleur propre (racine carrée) et part réfléchie
layout(location = 2) out vec2 oNormal;

#include "building_draw.glsl"
BIND(0, 1) uniform sampler2D uTransmittance;       // lumière du Soleil restante après l'atmosphère, précalculée
BIND(0, 3) uniform sampler2DArray uPool[32];       // tuiles d'images, rangées par taille : les mêmes que pour le terrain
BIND(0, 7) uniform sampler2DArray uFacadeTex; // photos de façades, prises depuis la rue
BIND(0, 8) uniform sampler2DArray uWallColor;  // travées peintes : couleur, relief
BIND(0, 9) uniform sampler2DArray uWallShape;  // pentes, vitrage, part teintée

// Table des photos : pour chaque case du niveau 19 (environ 50 m en France), la tuile d'image à lire. Elle couvre 256 × 256
// cases et se répète ; « key » contient donc une marque qui permet de reconnaître une case d'un autre endroit.
struct Photo { uint tile; uint key; vec2 offset; };
BLOCK(0, 6, std430) readonly buffer Photos { Photo photos[]; };

#include "atmosphere.glsl"
#include "shadow.glsl"
#include "screen.glsl"
#include "lattice.glsl"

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
    for (int i = 0; i < 32; ++i)
        if (i == pool) c = textureGrad(uPool[i], at, gx * scale, gy * scale);
    return vec4(c.rgb, c.a * float((p.key >> 8) & 255u) / 255.0);
}

// ---- Façades en relief ----
const float FRONT = 0.60;   // comme kFacadeFront
const int FIRST_LANDMARK = 18, STYLES = 32;   // comme kFirstLandmark et FacadeStyle::Count
float DEPTH = 0.45;   // comme FacadeModel::depth ; les monuments ont un relief plus profond, réglé au début de main()

float pick(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yzx + 33.33); return fract((p.x + p.y) * p.z); }

// Couche de texture d'un point de la façade : rez-de-chaussée, porte ou vitrine, étage, mur plein.
float layerAt(vec2 cell) {
    int storey = int(floor(cell.y)), bay = int(floor(cell.x)), storeys = int(vLook.y), bays = max(int(vLook.z), 1), flags = int(vLook.w), part = 2;
    if ((flags & 1) != 0 || storey >= storeys) part = 3;
    else if (storey <= 0) part = (flags & 2) != 0 || ((flags & 4) != 0 && bay == int(vTint.a * 255.0 + 0.5) % bays) ? 1 : 0;
    // Une maison n'a pas une fenêtre à chaque travée.
    int style = int(vLook.x) - 1;
    if ((flags & 16) != 0) return float(STYLES * 6 - 2 * FIRST_LANDMARK + style - FIRST_LANDMARK);   // tambour de coupole
    if ((flags & 8) != 0) return float(STYLES * 5 - FIRST_LANDMARK + style - FIRST_LANDMARK);   // couverture : après les couronnements
    // Le dernier étage d'un monument est son couronnement : galerie, attique, mâchicoulis. Ces couches suivent toutes les autres.
    if (style >= FIRST_LANDMARK && part == 2 && storey == storeys - 1) return float(STYLES * 4 + style - FIRST_LANDMARK);
    if (part != 1 && storeys <= 3 && bays > 1 && (style < 5 || style == 13 || style == 15) && pick(vec3(bay, vIndex, vTint.a * 91.0)) < 0.18) part = 3;
    return float(style * 4 + part);
}
// Garde-corps en fer forgé d'un étage, dans son propre plan : part cachée par le fer, de 0 à 1. « pixel » est la taille du pixel (m).
float railing(vec2 cell, float pixel) {
    float y = fract(cell.y) * 3.2 - 0.12, x = fract(cell.x * 18.0);
    if (y < 0.0 || y > 0.90 || layerAt(cell) != 22.0) return 0.0;
    float soft = pixel * 0.5 + 0.002, bar = abs(x - 0.5) * 0.128, ring = abs(length(vec2((x - 0.5) * 0.128, y - 0.45)) - 0.046);
    float iron = min(min(bar + step(abs(y - 0.45), 0.05), ring), min(abs(y - 0.88), min(abs(y - 0.03), abs(y - 0.72))) - 0.006);
    return (1.0 - smoothstep(0.009 - soft, 0.009 + soft, iron)) * mix(1.0, 0.45, smoothstep(0.03, 0.10, pixel));
}
// Bruit doux en deux dimensions, pour la patine.
float smudge(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(pick(vec3(i, 7.0)), pick(vec3(i + vec2(1.0, 0.0), 7.0)), f.x), mix(pick(vec3(i + vec2(0.0, 1.0), 7.0)), pick(vec3(i + vec2(1.0, 1.0), 7.0)), f.x), f.y);
}
struct Skin { vec3 color; vec2 slope; float glass, lit; };

// Un échantillon de façade. Le regard traverse le relief jusqu'à la surface, puis un second trajet, vers le Soleil, cherche ce qui lui fait de l'ombre.
Skin readWall(vec2 cell, vec3 eye, vec3 light, vec2 perMeter, vec2 gx, vec2 gy, float near, float shift) {
    vec2 at = cell;
    float level = FRONT;
    if (near > 0.0) {
        vec2 run = -eye.xy / max(eye.z, 0.22) * DEPTH * perMeter * near;   // déplacement pour toute l'épaisseur
        int STEPS = vLook.x > uint(FIRST_LANDMARK) ? 30 : 18;
        // Les quatre échantillons d'un pixel partent décalés d'un quart de pas : leur moyenne lisse les marches du trajet.
        float ray = 1.0 - shift / float(STEPS), before = 1.0, last = 1.0;
        vec2 p = cell - run * (ray - FRONT);
        for (int i = 0; i < STEPS; ++i) {
            float h = textureGrad(uWallColor, vec3(p.x, -p.y, layerAt(p)), gx, gy).a;
            if (h >= ray) {   // surface atteinte entre deux pas : interpolation
                float over = h - ray, under = last - before;
                float back = over / max(over + under, 1e-4);
                p -= run / float(STEPS) * back;
                ray += back / float(STEPS);
                break;
            }
            before = h;
            last = ray;
            ray -= 1.0 / float(STEPS);
            p += run / float(STEPS);
        }
        at = p;
        level = ray;
    }
    float layer = layerAt(at), iron = railing(cell + eye.xy / max(eye.z, 0.22) * 0.17 * perMeter * near, length(gx / perMeter) + length(gy / perMeter));
    vec4 c = textureGrad(uWallColor, vec3(at.x, -at.y, layer), gx, gy), s = textureGrad(uWallShape, vec3(at.x, -at.y, layer), gx, gy);
    Skin o;
    o.color = c.rgb * 1.2 * mix(vec3(1.0), vTint.rgb, s.a);
    o.slope = s.rg * 2.0 - 1.0;
    o.slope -= clamp(o.slope, -0.012, 0.012);   // en dessous, ce n'est que l'arrondi du codage sur 8 bits
    o.glass = s.b;
    o.lit = 1.0;
    if (near > 0.0 && light.z > 0.02) {
        vec2 run = light.xy / max(light.z, 0.15) * DEPTH * perMeter;
        float shade = 0.0;
        for (int i = 1; i <= 6; ++i) {
            float up = (float(i) - 0.75 * shift) / 6.0 * (1.0 - level);
            vec2 p = at + run * up;   // le bord de l'ombre est adouci de même
            shade = max(shade, textureGrad(uWallColor, vec3(p.x, -p.y, layerAt(p)), gx, gy).a - level - up);
        }
        o.lit = 1.0 - smoothstep(0.02, 0.10, shade) * near;
    }
    // Le fer passe devant tout le reste ; son ombre tombe sur le mur, plus loin.
    if (near > 0.0 && light.z > 0.02) o.lit *= 1.0 - 0.75 * near * railing(at + light.xy / max(light.z, 0.15) * (0.17 + (FRONT - level) * DEPTH) * perMeter, 0.02);
    o.color = mix(o.color, vec3(0.03, 0.032, 0.035), iron);
    o.glass *= 1.0 - iron;
    o.lit = mix(o.lit, 1.0, iron);
    return o;
}

void main() {
    // 0. Treillis : le vide entre deux barres n'écrit rien, ni couleur ni profondeur. On voit donc la suite derrière, sans tri ni mélange.
    bool open = (vLook.w & OPEN_FACADE) != 0u, plain = open || (vLook.w & PLAIN_FACADE) != 0u;
    if (latticeGap(vCell, vLook, screenGrain(gl_FragCoord.xy, uTemporal == 1 ? fract(uJitter.x * 3.7 + uJitter.y * 5.3) : 0.0))) discard;

    // 1. Toit ou mur, selon l'orientation de la face.
    vec3 n = normalize(vNormal);
    if (plain && dot(n, vRel) > 0.0) n = -n;   // une barre se voit des deux côtés
    vec3 flat_ = n;
    // Un toit mesuré par LiDAR est signalé par -1 : même très pentu, il reste un toit.
    float roof = vFacade < -0.5 ? 1.0 : smoothstep(0.5, 0.9, dot(n, uUp));

    float skyward = max(roof, smoothstep(0.0, 0.9, dot(n, uUp)));   // ce qui voit le ciel, même couvert d'une matière peinte
    if (vLook.x > 0u && vLook.w >= 8u) roof = 0.0;
    if (vLook.x > uint(FIRST_LANDMARK)) roof = 0.0;   // une pente de pyramide garde sa pierre

    // 2. Teinte de base, un peu différente d'un bâtiment à l'autre pour distinguer les volumes accolés.
    float tint = fract(sin(vIndex * 12.9898) * 43758.5453);
    vec3 albedo = vTint.rgb * (0.88 + 0.24 * fract(tint * 7.31)) * mix(0.72, 0.82, roof);

    // 2 bis. Façade en relief. Chaque pixel est la moyenne de quatre points, lus deux fois plus finement que lui : le relief gagne en netteté sans crénelage
    // ni scintillement. De loin, un seul point suffit et le relief s'efface.
    float glass = 0.0, lit = 1.0, window = 0.0;
    vec3 ray = normalize(vRel), side = normalize(cross(uUp, n) + vec3(1e-6)), rise = cross(n, side);   // « rise » monte le long de la face : la verticale sur un mur
    vec2 gx = dFdx(vCell), gy = dFdy(vCell);
    vec3 mx = dFdx(vRel), my = dFdy(vRel);
    bool monument = vLook.x > uint(FIRST_LANDMARK);
    if (monument) DEPTH = 1.2;
    if (plain) {
        // Peinture mate : une légère usure, qui suit la hauteur. Les barres d'un treillis sont un peu plus sombres que les grosses pièces.
        albedo = vTint.rgb * (0.90 + 0.16 * smudge(vec2(vHeight * 0.35, vCell.x * 0.7))) * (open ? 0.70 : 0.76);
    } else if (vLook.x > 0u && roof < 0.5 && uWallTextures == 1) {
        // Travées et étages par mètre, tirés des variations d'un pixel à l'autre.
        vec2 perMeter = vec2(length(vec2(gx.x, gy.x)) / max(length(vec2(dot(mx, side), dot(my, side))), 1e-5), length(vec2(gx.y, gy.y)) / max(length(vec2(dot(mx, rise), dot(my, rise))), 1e-5));
        perMeter = clamp(perMeter, vec2(0.02), vec2(1.0));
        float width = max(length(gx / perMeter), length(gy / perMeter));   // taille du pixel sur le mur (m)
        float near = 1.0 - smoothstep(0.06, 0.16, monument ? width * 0.4 : width);   // un relief profond se voit de plus loin
        vec3 eye = vec3(dot(-ray, side), dot(-ray, rise), dot(-ray, n)), light = vec3(dot(uSunDir, side), dot(uSunDir, rise), dot(uSunDir, n));
        const vec2 GRID[4] = vec2[](vec2(-0.125, -0.375), vec2(0.375, -0.125), vec2(0.125, 0.375), vec2(-0.375, 0.125));
        int count = width < 0.5 ? 4 : 1;
        float finer = exp2(uMipBias) * (count == 4 ? 0.5 : 1.0);
        vec3 color = vec3(0.0);
        vec2 slope = vec2(0.0);
        lit = 0.0;
        for (int i = 0; i < count; ++i) {
            vec2 at = vCell + (count == 4 ? gx * GRID[i].x + gy * GRID[i].y : vec2(0.0));
            Skin k = readWall(at, eye, light, perMeter, vec2(gx.x, -gx.y) * finer, vec2(gy.x, -gy.y) * finer, near, float(i) * 0.25);
            color += k.color; slope += k.slope; glass += k.glass; lit += k.lit;
        }
        float part = 1.0 / float(count);
        albedo = color * part * 0.72 * (0.94 + 0.12 * fract(tint * 7.31));
        if (monument) {
            // Patine : grandes nuances, coulures de pluie et pied plus sombre. Elle suit le mur en mètres, sans se répéter d'une travée à l'autre.
            vec2 at = vCell * vec2(5.0, 8.0);   // environ des mètres
            float age = 0.55 * smudge(at * vec2(0.11, 0.07)) + 0.30 * smudge(at * vec2(0.9, 0.10)) + 0.15 * smudge(at * 0.7);
            albedo *= mix(1.0, 0.72 + 0.50 * age, (vLook.x == 21u || vLook.x == 26u) || (vLook.x == 29u && vLook.w >= 8u) ? 0.35 : 1.0) * mix(0.84, 1.0, smoothstep(0.0, 3.0, vHeight));
        }
        glass *= part;
        lit *= part;
        n = normalize(n + (side * slope.x + rise * slope.y) * part * 1.1);
        window = pick(vec3(floor(vCell), vIndex + vTint.a * 57.0));
    }

    // 3. Photo aérienne sur les toits.
    if (uRoofPhoto == 1) {
        vec4 photo = roofPhoto();
        albedo = mix(albedo, photo.rgb, photo.a * roof);
    }

    // 3 bis. Photo de rue sur les murs. L'exposition d'une photo est inconnue : sa clarté moyenne a déjà été ramenée à celle d'un
    // mur courant, ce qui garde les couleurs et le dessin sans faire briller la façade.
    vec4 facade = texture(uFacadeTex, vec3(vWall.x, 1.0 - vWall.y, max(vFacade - 1.0, 0.0)), uMipBias);
    if (uFacades == 1 && vFacade > 0.5) {
        float real = facade.a * (1.0 - roof);
        albedo = mix(albedo, facade.rgb, real);
        glass *= 1.0 - real;
        lit = mix(lit, 1.0, real);
        n = normalize(mix(n, normalize(vNormal), real));
    }

    albedo *= 1.0 - 0.25 * uWetness;   // murs et toits foncent sous la pluie

    // 4. Lumière directe du Soleil, filtrée par l'atmosphère et coupée par les ombres portées.
    float mu = dot(uUp, uSunDir);       // sinus de la hauteur du Soleil
    vec3 sun = sunTransmittance(uTransmittance, R_GROUND + max(vAltitude, 0.0) * 0.001, mu) * sunVisibility(flat_) * lit;

    // 5. Lumière bleue du ciel. Un mur en voit la moitié, et moins encore près du sol.
    float skyLevel = smoothstep(-0.12, 0.35, mu);
    vec3 sky = mix(vec3(0.05, 0.07, 0.14), vec3(0.16, 0.26, 0.45), skyLevel) * skyLevel * 0.55 + vec3(0.0010, 0.0014, 0.0024) * (1.0 - skyLevel);
    float skyView = mix(1.0, mix(0.5 * mix(0.55, 1.0, smoothstep(0.0, 9.0, vHeight)), 1.0, skyward), uSkyOcclusion);

    vec3 air = mix(sky, vec3(dot(sky, vec3(0.30, 0.55, 0.15))) * vec3(1.28, 1.25, 1.33), 0.55 * uIndirect);   // après un ou deux rebonds, elle est moins bleue

    // 6. Un peu de lumière renvoyée par le sol vers les murs, puis somme des trois.
    vec3 bounce = sun * max(mu, 0.0) * 0.10 * (1.0 - skyward);
    vec3 irradiance = sun * max(dot(n, uSunDir), 0.0) + air * skyView + bounce;
    // Éclairage public supposé : chaud, au pied des murs. Sa place réelle est inconnue ; light.frag le renvoie ensuite vers la rue.
    float dark = 1.0 - smoothstep(-0.12, 0.02, mu);
    if (dark > 0.0) irradiance += vec3(1.0, 0.60, 0.28) * dark * uNightLights * (1.0 - skyward) * 0.34 * exp(-abs(vHeight - 3.5) / 3.2) * (0.35 + 0.65 * pow(0.5 + 0.5 * cos(vCell.x * 1.57), 2.0));
    vec3 result = albedo * irradiance / PI;

    // 7. Vitres : elles reflètent le ciel, surtout en vue rasante, et le Soleil. Chacune est posée un peu de travers. La nuit, une partie est éclairée.
    float mirror = 0.0;
    vec3 turned = n;
    if (glass > 0.01) {
        vec3 face = normalize(n + 0.02 * (side * (window - 0.5) + uUp * (fract(window * 7.0) - 0.5))), r = reflect(ray, face);
        float fresnel = 0.05 + 0.95 * pow(1.0 - clamp(dot(-ray, face), 0.0, 1.0), 5.0), up = dot(r, uUp);
        vec3 seen = mix(vec3(0.10, 0.10, 0.09) * (sun * max(mu, 0.0) + sky), sky * mix(vec3(2.6, 2.3, 1.9), vec3(1.3), smoothstep(0.0, 0.7, up)), smoothstep(-0.02, 0.40, up)) / PI;   // près de l'horizon, une vitre montre surtout la rue
        result += glass * (seen * min(fresnel * 2.2, 1.0) + sun * pow(max(dot(r, uSunDir), 0.0), 900.0) * 6.0 * fresnel);
        float night = 1.0 - smoothstep(-0.12, 0.02, mu);
        // Une pièce éclairée : plus claire vers le plafond, chaude ou froide selon la lampe.
        float room = fract(window * 13.0), high = fract(vCell.y);
        result += glass * night * step(window, 0.36) * mix(vec3(1.0, 0.62, 0.30), vec3(0.95, 0.88, 0.72), step(0.7, room)) * (0.35 + 0.65 * room) * (0.6 + 0.6 * high) * mix(0.010, 0.085, uNightLights);
        mirror = glass * min(fresnel * 2.2, 1.0) * 0.8;
        turned = face;
    }
    oMatter = vec4(sqrt(clamp(albedo * (1.0 - glass * 0.8), 0.0, 1.0)), mirror);
    oNormal = packNormal(turned);
    oColor = vec4(result, 1.0);
}
