// ESPACE ÉCRAN, partie commune à light.frag, haze.frag, reflect.frag et composite.frag
//
// Rôle    : retrouve la position et l'orientation d'un point visible à partir de l'image déjà dessinée.
// Repère  : celui de la caméra, x à droite, y en haut, z vers l'avant (m).

// Codage d'une direction sur deux nombres, par projection sur un octaèdre déplié.
vec2 packNormal(vec3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
}
vec3 unpackNormal(vec2 e) {
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return normalize(n);
}
// D'une direction du monde à celle de la caméra, et l'inverse.
vec3 toCamera(vec3 d) { return vec3(dot(d, uRight) / uTan.x, dot(d, uCamUp) / uTan.y, dot(d, uForward)); }
vec3 toWorld(vec3 d) { return uRight * (d.x / uTan.x) + uCamUp * (d.y / uTan.y) + uForward * d.z; }

// Position d'un point de l'écran (uv de 0 à 1) dont la profondeur inversée est connue.
vec3 placeAt(vec2 uv, float depth) {
    float far = uNear / max(depth, 1e-9);
    return vec3(vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0) * uTan * far, far);   // la première ligne d'une image est en haut
}
// Et l'inverse : place à l'écran d'un point du repère de la caméra.
vec2 onScreen(vec3 p) { return p.xy / (p.z * uTan) * vec2(0.5, -0.5) + 0.5; }
// Rang du pixel dans un motif de 4 × 4, de 0 à 15. composite.frag moyenne ce motif : le bruit disparaît.
float pattern(ivec2 px) { return float((px.x & 3) * 4 + (px.y & 3)); }
