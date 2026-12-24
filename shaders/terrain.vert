#version 460 core
layout(location = 0) in vec3 aPos;      // relative au centre de la tuile
layout(location = 1) in vec3 aUp;       // normale à l'ellipsoïde
layout(location = 2) in vec2 aUv;
layout(location = 3) in float aSkirt;

uniform mat4 uViewProj;                 // rotation + projection, sans translation
uniform vec3 uTileOffset;               // centre de la tuile - caméra, calculé en double
uniform sampler2D uHeightTex;
uniform vec4 uHeightUv;
uniform float uExaggeration;
uniform float uSkirt;

out vec3 vRel;
out vec3 vUp;
out vec2 vUv;

void main() {
    float h = textureLod(uHeightTex, aUv * uHeightUv.xy + uHeightUv.zw, 0.0).r;
    vec3 p = aPos + aUp * (max(h, 0.0) * uExaggeration - aSkirt * uSkirt);
    vRel = p + uTileOffset;
    vUp = aUp;
    vUv = aUv;
    gl_Position = uViewProj * vec4(vRel, 1.0);
}
