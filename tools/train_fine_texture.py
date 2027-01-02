#!/usr/bin/env python3
"""Entraîne le réseau de shaders/finetexture.glsl.

Le réseau reçoit les 4 × 4 texels voisins d'un point et sa place entre eux ; il rend l'écart à ajouter à la lecture linéaire de la carte graphique. Il est entraîné sur des images dont la version fine est connue :
on les réduit 2, 3 ou 4 fois, puis on lui demande de retrouver l'original. Les images nommées par --test ne servent qu'à la mesure finale.

Usage : python3 tools/train_fine_texture.py --out shaders/finetexture.glsl --train snapshots/a.png ... --test snapshots/b.png ...
Demande numpy et Pillow. Le tirage est fixe : même entrée, même résultat.
"""
import argparse
import numpy as np
from PIL import Image

HIDDEN = 24
rng = np.random.default_rng(7)


def load(path):
    """Clarté d'une capture, sans l'interface : racine carrée de la lumière linéaire, l'échelle du shader."""
    a = np.asarray(Image.open(path).convert("RGB"), np.float32) / 255
    a = a[90:-110, 620:-10]
    return np.sqrt((a ** 2.2) @ np.array([0.30, 0.55, 0.15], np.float32))


def shrink(img, k):
    h, w = (s // k * k for s in img.shape)
    return img[:h, :w].reshape(h // k, k, w // k, k).mean((1, 3))


def samples(images, count):
    """Voisinages réduits, place du point, clarté vraie."""
    patches, places, truth = [], [], []
    for _ in range(12):
        img, k = images[rng.integers(len(images))], int(rng.choice([2, 3, 4]))
        low, n = shrink(img, k), count // 12
        y, x = rng.integers(1, low.shape[0] - 2, n), rng.integers(1, low.shape[1] - 2, n)
        sy, sx = rng.integers(k // 2, k // 2 + k, n), rng.integers(k // 2, k // 2 + k, n)   # pixels fins situés entre les centres des texels (x, y) et (x + 1, y + 1)
        truth.append(img[np.minimum(y * k + sy, img.shape[0] - 1), np.minimum(x * k + sx, img.shape[1] - 1)])
        places.append(np.stack([(sx + 0.5) / k - 0.5, (sy + 0.5) / k - 0.5], 1))
        patches.append(np.stack([low[y + j, x + i] for j in range(-1, 3) for i in range(-1, 3)], 1))
    return np.concatenate(patches), np.concatenate(places).astype(np.float32), np.concatenate(truth)


def fold(patch, place):
    """Ramène le point dans le premier quart de la maille, par symétrie : quatre fois moins de cas à apprendre."""
    p, f = patch.reshape(-1, 4, 4).copy(), place.copy()
    a = f[:, 0] > 0.5
    p[a] = p[a][:, :, ::-1]
    f[a, 0] = 1 - f[a, 0]
    b = f[:, 1] > 0.5
    p[b] = p[b][:, ::-1, :]
    f[b, 1] = 1 - f[b, 1]
    return p.reshape(-1, 16), f


def linear(p, f):
    x, y = f[:, 0], f[:, 1]
    return (p[:, 5] * (1 - x) + p[:, 6] * x) * (1 - y) + (p[:, 9] * (1 - x) + p[:, 10] * x) * y


def prepare(patch, place):
    p, f = fold(patch, place)
    base = linear(p, f)
    mean = p[:, [5, 6, 9, 10]].mean(1)
    spread = np.sqrt(((p - mean[:, None]) ** 2).mean(1)) + 0.004
    return np.concatenate([(p - mean[:, None]) / spread[:, None], f * 4 - 1], 1).astype(np.float32), base, spread


def forward(w, x):
    h1 = np.maximum(x @ w[0] + w[1], 0)
    h2 = np.maximum(h1 @ w[2] + w[3], 0)
    return h1, h2, h2 @ w[4] + w[5]


def train(images, steps):
    sizes = [(18, HIDDEN), (HIDDEN, HIDDEN), (HIDDEN, 1)]
    w = []
    for a, b in sizes:
        w += [(rng.standard_normal((a, b)) * np.sqrt(2 / a)).astype(np.float32), np.zeros(b, np.float32)]
    w[4] *= 0.1
    m, v = [np.zeros_like(k) for k in w], [np.zeros_like(k) for k in w]
    for t in range(1, steps + 1):
        patch, place, truth = samples(images, 6144)
        x, base, spread = prepare(patch, place)
        goal = ((truth - base) / spread)[:, None]
        h1, h2, out = forward(w, x)
        e = out - goal
        g = e / np.sqrt(e * e + 0.05) / len(x)          # Charbonnier : moins flou que l'écart quadratique
        g2 = (g @ w[4].T) * (h2 > 0)
        g1 = (g2 @ w[2].T) * (h1 > 0)
        grads = [x.T @ g1, g1.sum(0), h1.T @ g2, g2.sum(0), h2.T @ g, g.sum(0)]
        rate = 3e-3 * 0.5 * (1 + np.cos(np.pi * t / steps)) + 1e-5
        for i, d in enumerate(grads):
            m[i] = 0.9 * m[i] + 0.1 * d
            v[i] = 0.999 * v[i] + 0.001 * d * d
            w[i] -= rate * (m[i] / (1 - 0.9 ** t)) / (np.sqrt(v[i] / (1 - 0.999 ** t)) + 1e-8)
    return w


def cubic(p, f):
    def k(t):
        return np.stack([t * (-0.5 + t * (1 - 0.5 * t)), 1 + t * t * (-2.5 + 1.5 * t), t * (0.5 + t * (2 - 1.5 * t)), t * t * (-0.5 + 0.5 * t)], 1)
    return np.einsum("nj,nji,ni->n", k(f[:, 1]), p.reshape(-1, 4, 4), k(f[:, 0]))


def measure(w, images, name):
    patch, place, truth = samples(images, 240000)
    x, base, spread = prepare(patch, place)
    fine = base + np.clip(forward(w, x)[2][:, 0], -1.5, 1.5) * spread
    db = lambda a: -10 * np.log10(np.mean((a - truth) ** 2))
    print(f"{name} : lecture linéaire {db(base):.2f} dB, bicubique {db(cubic(patch, place)):.2f} dB, réseau {db(fine):.2f} dB")
    return db(base), db(cubic(patch, place)), db(fine)


def write(w, path, note):
    q = [np.round(k, 3) for k in w]
    num = lambda v: f"{float(v) + 0.0:.3f}".rstrip("0").rstrip(".") if "." in f"{float(v):.3f}" else str(v)
    lit = lambda v: (lambda s: s if "." in s else s + ".0")(num(v))
    def block(name, mat, bias, inputs, outs):
        # Poids rangés en mat4 : la carte multiplie quatre entrées par quatre sorties à la fois.
        rows = []
        for o in range(0, outs, 4):
            s = []
            for i in range(0, inputs, 4):
                cols = []
                for c in range(4):
                    cols += [lit(mat[i + c, o + r]) if i + c < inputs and o + r < outs else "0.0" for r in range(4)]
                s.append("mat4(" + ", ".join(cols) + ")")
            rows += s
        return f"const mat4 {name}[{len(rows)}] = mat4[](\n    " + ",\n    ".join(rows) + ");\n" + f"const vec4 {name}_B[{outs // 4}] = vec4[](" + ", ".join("vec4(" + ", ".join(lit(bias[o + r]) for r in range(4)) + ")" for o in range(0, outs, 4)) + ");\n"
    n = HIDDEN // 4
    text = f"""// PHOTOS AFFINÉES PAR RÉSEAU DE NEURONES, partie de terrain.frag. FICHIER PRODUIT par tools/train_fine_texture.py : ne pas modifier à la main.
//
// Rôle    : quand un texel de la photo couvre plusieurs pixels, la lecture linéaire étale les contours. Ce réseau de {sum(k.size for k in w)} nombres, évalué pour chaque pixel dans l'esprit des « neural shaders » de
//           NVIDIA RTX Kit, estime l'écart à ajouter d'après les 4 × 4 texels voisins. Il n'utilise que du GLSL ordinaire : toute carte convient.
// Limite  : il redresse des contours ; il n'ajoute aucune information. Le résultat reste une estimation, à ne pas utiliser pour mesurer.
// Mesure  : {note}
"""
    text += block("FINE_1", q[0], q[1], 18, HIDDEN) + block("FINE_2", q[2], q[3], HIDDEN, HIDDEN)
    text += f"const vec4 FINE_3[{n}] = vec4[](" + ", ".join("vec4(" + ", ".join(lit(q[4][o + r, 0]) for r in range(4)) + ")" for o in range(0, HIDDEN, 4)) + f");\nconst float FINE_3_B = {lit(q[5][0])};\n"
    text += f"""
float fineLuma(vec3 c) {{ return sqrt(max(dot(c, vec3(0.30, 0.55, 0.15)), 0.0)); }}

// Photo lue en at, plus nette quand elle est agrandie ; « plain » est la lecture ordinaire au même endroit, « width » la taille d'un pixel de l'écran en texels.
vec3 fineTexture(sampler2DArray pool, vec3 at, vec3 plain, float width) {{
    float share = 1.0 - smoothstep(0.45, 0.85, width);      // sans effet dès qu'un pixel couvre presque un texel
    if (share <= 0.0) return plain;
    ivec2 size = textureSize(pool, 0).xy;
    vec2 p = at.xy * vec2(size) - 0.5, f = fract(p);
    ivec2 i = ivec2(floor(p)), way = ivec2(f.x > 0.5 ? -1 : 1, f.y > 0.5 ? -1 : 1);
    i += ivec2(f.x > 0.5 ? 1 : 0, f.y > 0.5 ? 1 : 0);       // par symétrie, le point est ramené dans le premier quart de la maille
    f = min(f, 1.0 - f);
    vec4 row[4];
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) row[y][x] = fineLuma(texelFetch(pool, ivec3(clamp(i + way * ivec2(x - 1, y - 1), ivec2(0), size - 1), int(at.z + 0.5)), 0).rgb);
    float mean = 0.25 * (row[1].y + row[1].z + row[2].y + row[2].z), spread = 0.0;
    for (int y = 0; y < 4; ++y) {{ row[y] -= mean; spread += dot(row[y], row[y]); }}
    spread = sqrt(spread / 16.0) + 0.004;
    vec4 a[{n}], b[{n}], place = vec4(f * 4.0 - 1.0, 0.0, 0.0);
    for (int k = 0; k < {n}; ++k) {{
        vec4 s = FINE_1[k * 5 + 4] * place + FINE_1_B[k];
        for (int j = 0; j < 4; ++j) s += FINE_1[k * 5 + j] * (row[j] / spread);
        a[k] = max(s, 0.0);
    }}
    float delta = FINE_3_B;
    for (int k = 0; k < {n}; ++k) {{
        vec4 s = FINE_2_B[k];
        for (int j = 0; j < {n}; ++j) s += FINE_2[k * {n} + j] * a[j];
        b[k] = max(s, 0.0);
        delta += dot(FINE_3[k], b[k]);
    }}
    float before = fineLuma(plain), after = max(before + clamp(delta, -1.5, 1.5) * spread * share, 0.0);
    return plain * clamp(after * after / max(before * before, 1e-5), 0.4, 2.5);     // la teinte reste celle de la photo
}}
"""
    open(path, "w", encoding="utf8").write(text)
    return q


if __name__ == "__main__":
    a = argparse.ArgumentParser()
    a.add_argument("--train", nargs="+", required=True)
    a.add_argument("--test", nargs="+", required=True)
    a.add_argument("--out", required=True)
    a.add_argument("--steps", type=int, default=6000)
    o = a.parse_args()
    seen, unseen = [load(p) for p in o.train], [load(p) for p in o.test]
    w = train(seen, o.steps)
    measure(w, seen, "images apprises")
    q = [np.round(k, 3) for k in w]
    l, c, f = measure(q, unseen, "images jamais vues")
    write(w, o.out, f"sur des images jamais vues, {f:.1f} dB contre {l:.1f} dB pour la lecture linéaire et {c:.1f} dB pour une lecture bicubique.")
