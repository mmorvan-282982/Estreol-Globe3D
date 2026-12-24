# GlobeFusion

Globe terrestre 3D en C++17, Qt 6 et OpenGL 4.6, qui recombine relief et imagerie en temps réel.

## Compiler sous Windows

Prérequis :

- Visual Studio 2022, charge de travail « Développement Desktop en C++ » (CMake et Ninja inclus)
- Qt 6.5 ou plus récent, kit MSVC 2022 64 bits (licence LGPLv3 ou commerciale)
- CUDA Toolkit 12.8 ou plus récent pour une RTX 50 (facultatif)

Dans une invite « x64 Native Tools Command Prompt for VS 2022 », en adaptant le chemin de Qt :

```bat
set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --preset release
cmake --build --preset release
out\build\release\core_tests.exe
out\build\release\GlobeFusion.exe --offline
out\build\release\GlobeFusion.exe
```

Dans VS Code, adaptez `CMAKE_PREFIX_PATH` dans `.vscode/settings.json` si Qt est installé ailleurs.

- VS Code utilise le preset `debug` par défaut pour le débogage. En ligne de commande, lancez
  `cmake --preset debug` puis `cmake --build --preset debug` ; l'exécutable sera dans `out\build\debug`.
- GDAL 3 ou plus récent est facultatif : s'il est trouvé par CMake, il ajoute JPEG 2000, VRT, HGT et
  toutes les projections. Il lui faut sa base `proj.db` à l'exécution (variable `PROJ_DATA`).
- `--offline` affiche une planète procédurale : utile pour valider le GPU avant le réseau.
- `cmake --preset sans-cuda` construit sans CUDA (dossier `out\build\sans-cuda`).
- Autre carte NVIDIA : `cmake --preset release -DCMAKE_CUDA_ARCHITECTURES=89` (RTX 40), `86` (RTX 30).

## Commandes

| Action | Effet |
|---|---|
| Glisser gauche | déplacer |
| Glisser droit | orienter et incliner |
| Molette, + et - | zoomer |
| N / Espace | nord en haut / vue verticale |
| P / D | replier ou déplier le panneau d'outils / des données |
| F9 | démarrer ou arrêter la capture vidéo |
| F5 | recharger les shaders de `shaders/` à côté de l'exécutable |

## Panneau d'outils

Panneau semi-transparent posé sur la vue 3D ; son opacité est réglable et mémorisée.

- **Lumière** : glisser le soleil sur le cadran (l'angle donne l'orientation, la distance au centre l'inclinaison),
  ou utiliser les curseurs. La lumière est définie au-dessus du point visé. « Tourne avec la caméra » compte
  l'orientation depuis le haut de l'écran ; « Soleil réel » revient à la date et à l'heure UTC.
- **Ombrage** : ombres portées (intensité, flou), pentes, creux, exposition.
- **Capture vidéo** : dossier, format, cadence. Le dossier et les choix sont mémorisés.

## Panneau des données

Même aspect que le panneau d'outils, juste au-dessus de lui à gauche de la vue. Replier l'un des deux donne sa place à
l'autre ; un contenu trop haut défile.

- **Case à cocher** : affiche ou masque la couche. Une couche masquée ne télécharge rien.
- **Ordre** : glisser une ligne, ou utiliser Monter et Descendre. La première ligne est dessinée en dernier, donc au-dessus.
- **Transparence** : sélectionner une ligne, puis régler le curseur de 0 à 100 %.
- **⚠ serveur injoignable** : affiché après quatre échecs de suite.

Le relief, les étoiles et l'atmosphère n'ont qu'une case à cocher. Les réglages du panneau ne sont pas encore
conservés d'un lancement à l'autre ; ceux du catalogue servent au départ.

### Correspondance avec `worldwind.layers.xml`

`data/worldwind.json`, chargé par défaut, reprend la liste de NASA WorldWind Java. Visibles au départ : les deux
couches que WorldWind charge à l'ouverture (Blue Marble et Landsat).

| WorldWind | GlobeFusion |
|---|---|
| Stars, SkyGradient | étoiles et atmosphère calculées par les shaders |
| BMNGOneImage, BMNGWMSLayer2 | Blue Marble mai 2004, serveur WMS de WorldWind |
| LandsatI3WMSLayer2 | i-cubed Landsat, serveur WMS de WorldWind |
| USGSNAIPPlusLayer | USGS Imagery Only, service officiel actuel |
| BingImagery | remplacé par Sentinel-2 : Bing demande une clé et un contrat Microsoft |
| USGSTNMTopo, USGSTNMTopoLarge, USGSTopo 250K / 100K / 24K | USGS Topo, une seule couche multi-échelle |
| CountryBoundariesLayer | Reference Features de NASA GIBS (frontières et routes) |
| OpenStreetMap | serveur officiel d'OpenStreetMap, dont la politique d'usage s'applique |
| EarthAtNightLayer | NASA GIBS City Lights 2012, visible du côté sombre |
| NASAWFSPlaceNameLayer, WorldMap, Scalebar, Compass | non repris : noms de lieux, mini-carte, échelle et boussole |

Champs utiles du catalogue : `visible`, `bounds` (ouest, sud, est, nord en degrés), `blackIsTransparent`, et `{bbox}` dans
une adresse WMS en EPSG:3857 (WMS 1.3.0, axes est puis nord).

## Capture vidéo

L'image 3D est enregistrée seule, sans panneau ni menus, à la taille de la vue au démarrage.

| Format | Prérequis | Remarque |
|---|---|---|
| AVI Motion-JPEG | aucun | fichiers volumineux ; nouveau fichier environ tous les 1,9 Go |
| MP4 H.264 | `ffmpeg` dans le PATH | encodage sur le processeur |
| MP4 H.264, carte NVIDIA | `ffmpeg` compilé avec NVENC | décharge le processeur |

La vidéo suit l'horloge : si l'affichage ralentit, une image dure plus longtemps, sans décalage.
L'enregistrement s'arrête s'il reste moins de 500 Mo sur le disque.

## Architecture

| Dossier | Rôle | Dépend de |
|---|---|---|
| `src/core` | WGS84, tuiles Mercator, caméra, quadtree, Soleil | Qt Core |
| `src/data` | fichiers locaux : lecture, projections, mosaïques multi-résolution | Qt Core, GDAL (facultatif) |
| `src/compute` | fusion des reliefs, pentes, vue du ciel, en C et en CUDA | Qt Core, CUDA (facultatif) |
| `src/capture` | écriture des fichiers AVI | Qt Core |
| `src/render` | moteur OpenGL 4.6 | Qt Core, OpenGL |
| `src/app` | fenêtre, réseau, décodage, réglages | Qt 6 |
| `shaders` | fusion, éclairage, océan, atmosphère | |

Chaîne de traitement : téléchargement (Qt) -> décodage (pool de threads) -> relief (CUDA ou C)
-> textures GPU -> fusion par pixel dans `terrain.frag` -> atmosphère et tonemapping dans `composite.frag`.

`relief_kernel.h` est compilé à la fois par le C et par CUDA : une seule formule à maintenir,
et `core_tests` compare les deux résultats.

### Conventions

Le C++ utilise Qt pour les conteneurs, chaînes, fichiers, threads, verrous et pointeurs partagés. Restent en `std` :

- `std::move`, `std::as_const` (langage) et `std::function`, que Qt utilise dans sa propre API ;
- `std::sort`, `std::nth_element`, etc. : Qt a retiré ses algorithmes au profit de ceux-ci ;
- `sinh`, `atanh`, `remainder`, `floor` en flottant..., absents de QtMath, et `memcpy`.

`relief_cpu.c`, `relief_kernel.h` et `relief_cuda.cu` restent sans Qt : ils passent par le compilateur C et par nvcc.

### Documentation du code

Tous les fichiers C, C++ et CUDA sont commentés au format Doxygen. Lancer `doxygen` à la racine, puis ouvrir
`docs/doxygen/html/index.html`. L'en-tête décrit l'usage de chaque fonction ;
le bloc placé au-dessus de sa définition explique en plus son fonctionnement (`@details`).

## Ajouter une source

Modifier `data/worldwind.json`, ou ouvrir un autre catalogue depuis le menu Fichier. Tuiles XYZ ou
WMTS REST en EPSG:3857 (Web Mercator).

| Champ | Valeurs |
|---|---|
| `type` | `imagery` (12 au plus) ou `elevation` (1) |
| `url` | avec `{z}`, `{x}`, `{y}` |
| `encoding` | relief : `terrarium` ou `terrain-rgb` |
| `blend` | `normal`, `multiply`, `screen`, `night` |
| `minLevel`, `maxLevel` | niveaux de zoom servis |
| `heightMin`, `heightMax` | n'afficher la couche que dans cette tranche d'altitude (m) |

## Données locales

Menu Fichier, « Ajouter une imagerie locale » ou « Ajouter un relief local » (plusieurs fichiers à la
fois), ou durablement dans un catalogue : voir `data/exemple-local.json`.

- **Multi-résolution** : les fichiers de même résolution forment une mosaïque sans couture ; les
  résolutions différentes se superposent, la plus fine au-dessus, avec un bord fondu.
- **Lecteur intégré** : GeoTIFF et BigTIFF (sans compression, LZW, Deflate ; 8 à 64 bits ; tuiles ou bandes ;
  aperçus internes) et grilles ASC. Projections : lat/lon, Web Mercator, UTM (WGS84 et ETRS89), Lambert-93, CC42 à CC50.
- **Images 16 bits** : contraste étiré automatiquement entre les centiles 2 et 98.

| Champ | Rôle |
|---|---|
| `files` | fichiers, dossiers ou motifs, relatifs au catalogue |
| `epsg` | projection, si le fichier ne l'indique pas (cas des ASC) |
| `nodata` | valeur « pas de donnée », si elle n'est pas déclarée |
| `feather` | largeur du fondu, en pixels du fichier (32 pour le relief, 8 pour l'imagerie) |
| `heightOffset` | ajouté aux altitudes (m), par exemple pour passer d'une hauteur ellipsoïdale à une altitude |

Conseils : pour une grande orthophoto, créer des aperçus (`gdaladdo -r average fichier.tif 2 4 8 16`), sinon le
premier affichage relit tout le fichier. `gf_rasterinfo fichier.tif` indique ce que le lecteur comprend.

## Limites connues

- TIFF compressés en JPEG, ZSTD ou LERC : passer par GDAL ou les convertir.
- Au plus 7 résolutions de relief local superposées par tuile ; une seule source mondiale de relief.
- WGS84, ETRS89 et RGF93 sont confondus : affichage seulement, pas de mesure topographique.
- Aucune conversion automatique entre références d'altitude (ellipsoïde, NGF, EGM) : voir `heightOffset`.
- Un fichier à cheval sur l'antiméridien (180°) n'est pas géré.
- Les échanges CUDA passent par la mémoire centrale, pas encore par le partage direct de textures.
- Les terres sous le niveau de la mer sont affichées à l'altitude 0.
- La vue du ciel est calculée tuile par tuile : légères jointures possibles en relief fort.
- Ombres portées : trois cascades autour du point visé, effacées progressivement au-delà de 800 km de distance.
- La diffusion multiple de l'atmosphère est approchée.
- La capture n'enregistre pas de son.

## Licences

Code : MIT (à confirmer par le porteur du projet). Les données gardent leur propre licence ; les
attributions affichées en bas de la fenêtre sont obligatoires :

- Terrain Tiles : https://github.com/tilezen/joerd/blob/master/docs/attribution.md
- NASA GIBS : https://www.earthdata.nasa.gov/gibs
- Sentinel-2 cloudless 2016, EOX : CC BY 4.0. Les millésimes 2018 et suivants sont en CC BY-NC-SA,
  donc sans usage commercial.
