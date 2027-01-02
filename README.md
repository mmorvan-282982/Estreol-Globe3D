# Estreol Globe 3D

**Français** · [English](README.en.md)

Globe terrestre 3D en C++17, Qt 6 et Vulkan 1.3, qui recombine relief et imagerie en temps réel.

![Vue actuelle de Paris rendue par Estreol Globe 3D](docs/estreol-globe3d-current.png)

*Capture de la vue actuelle de l’application : Paris, bâtiments 3D, végétation et couches cartographiques.*

## Compiler sous Windows

Prérequis :

- Visual Studio 2022, charge de travail « Développement Desktop en C++ » (CMake et Ninja inclus)
- Qt 6.5 ou plus récent, kit MSVC 2022 64 bits (licence LGPLv3 ou commerciale), avec Qt Quick et Qt Linguist (`lrelease`), livrés avec ce kit
- SDK Vulkan 1.3 ou plus récent (https://vulkan.lunarg.com) : en-têtes et compilateur de shaders `glslc`
- CUDA Toolkit 12.8 ou plus récent pour une RTX 50 (facultatif)

Dans une invite « x64 Native Tools Command Prompt for VS 2022 », en adaptant le chemin de Qt :

```bat
set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --preset release
cmake --build --preset release
build\core_tests.exe
build\EstreolGlobe3D.exe
```

- GDAL 3 ou plus récent est facultatif : s'il est trouvé par CMake, il ajoute JPEG 2000, VRT, HGT et
  toutes les projections. Il lui faut sa base `proj.db` à l'exécution (variable `PROJ_DATA`).
- VS Code : ouvrir le dossier, puis F5. `windows-optimise` et `windows-debug` compilent dans `out/build/`. Les chemins de Qt et de CUDA sont à un seul
  endroit, `windows-base` dans `CMakePresets.json`.
- `cmake --preset sans-cuda` construit sans CUDA (dossier `build-cpu`).
- `cmake --preset release -DGF_STREAMLINE_DIR=C:/sdk/streamline` ajoute DLSS, voir « DLSS ».
- `ctest --test-dir build` lance les tests ; ceux du rendu demandent une carte Vulkan 1.3, mais pas de fenêtre.
- Autre carte NVIDIA : `cmake --preset release -DCMAKE_CUDA_ARCHITECTURES=89` (RTX 40), `86` (RTX 30).

## Commandes

| Action | Effet |
|---|---|
| Glisser gauche | déplacer |
| Glisser droit | orienter la caméra sur place, jusqu'à l'horizon et au ciel |
| Glisser central | tourner autour du point visé |
| Molette, + et - | avancer ou reculer dans la direction du regard |
| Ctrl+F | rechercher un lieu |
| N / Espace | nord en haut / vue verticale |
| P / D | ouvrir ou fermer le panneau Lumière / Données |
| Ctrl+Q | quitter |
| F9 | démarrer ou arrêter la capture vidéo |
| F5 | recompiler (si `glslc` est dans le PATH) et recharger les shaders de `shaders/` à côté de l'exécutable |

## Panneaux de réglages

La barre de gauche ouvre un panneau translucide à la fois, posé sur la vue ; recliquer sur son icône, ou sur la croix, le ferme. L'opacité se règle dans *Paramètres*. Chaque section se
replie en cliquant sur son titre. Le panneau ouvert est mémorisé.

- **Lumière** : glisser le soleil sur le cadran (l'angle donne l'orientation, la distance au centre l'inclinaison),
  ou utiliser les curseurs. La lumière est définie au-dessus du point visé. « Tourne avec la caméra » compte
  l'orientation depuis le haut de l'écran ; « Soleil réel » suit une date et une heure UTC réglables.
- **Ombrage** : ombres portées (intensité, flou), pentes, creux, exposition.
- **Qualité d'image** : une case par effet, plus la force de la netteté. Tous sont cochés au départ et mémorisés.
  - *Lissage des contours* : supprime l'effet d'escalier.
  - *Ombres de contact* : assombrit le pied des murs, les cours et les rues étroites ; s'efface entre 2 et 5 km de distance environ.
  - *Photo aérienne sur les toits* : reprend l'image affichée au sol, si elle est au moins de niveau 15. Les murs gardent une
    teinte arbitraire.
  - *Photos de rue sur les bâtiments* : voir « Photos de rue ».
  - *Netteté* : renforce le détail déjà présent, sur toute l'image.
- **Végétation** : force du vent, part des arbres dessinés, distance d'affichage de l'herbe et des champs.
- **Moteur graphique**, dans le panneau *Qualité* : taille de rendu et DLSS, voir ci-dessous.
- **Capture vidéo** : dossier, format, cadence. Le dossier et les choix sont mémorisés.

## Moteur graphique : Vulkan

Moteur Vulkan 1.3 natif : aucune couche de traduction, OpenGL n'est plus utilisé. Il faut un pilote récent, NVIDIA, AMD ou Intel. Sans
Vulkan 1.3, un message l'indique et la vue 3D reste vide.

- La vue est une fenêtre native placée dans la fenêtre QML. QML ne peut pas dessiner par-dessus : les barres et les panneaux sont de petites fenêtres
  translucides qui la suivent (`Overlay.qml`).
- Sous Linux, l'application est prévue pour X11 (`QT_QPA_PLATFORM=xcb`) : Wayland interdit de placer ces fenêtres.
- `GF_VULKAN_CONTROLE=1` (variable d'environnement) active la couche de contrôle de Khronos, fournie par le SDK. Les messages vont sur stderr.

### Taille de rendu

| Choix | Effet |
|---|---|
| Automatique | DLAA si DLSS est disponible, sinon « Sans cumul » |
| Sans cumul d'images | chaque image est indépendante, contours lissés après coup |
| Pleine taille, Qualité, Équilibré, Performance | la scène est calculée à 100, 67, 58 ou 50 % de la taille, puis agrandie en cumulant les images |

L'agrandissement est fait par DLSS s'il est disponible, sinon par `temporal.frag`, qui marche sur toute carte.

### DLSS

1. Télécharger le SDK NVIDIA Streamline (https://github.com/NVIDIA-RTX/Streamline, versions publiées) et en accepter la licence.
2. Construire avec `-DGF_STREAMLINE_DIR=<dossier>`. Les bibliothèques sont copiées dans `streamline/`, à côté de l'exécutable.
3. L'état réel s'affiche dans le panneau « Qualité », section « Moteur graphique ». Sans ce dossier, le programme marche sans DLSS.

**DLSS 5 / DLSS-NR, rendu neuronal.** Le rendu neuronal Streamline est optionnel et nécessite un SDK qui fournit `sl_dlss_nr.h`, le plugin
`sl.dlss_nr` et ses composants d'exécution. Construisez avec `-DGF_STREAMLINE_DIR=<dossier>` ; si cet en-tête ou le plugin manque, DLSS
Super Resolution reste disponible et la case DLSS-NR est désactivée. Le moteur fournit l'image couleur, la profondeur et les vecteurs de
mouvement, et applique le rendu neuronal après l'agrandissement à la résolution de la fenêtre.

Le rendu neuronal peut modifier ou inventer de la lumière et des détails. Il ne convient pas pour interpréter une image ou faire des mesures.

### Rendu avancé (NVIDIA RTX)

Panneau *Paramètres*, carte « Rendu avancé (NVIDIA RTX) ». Les trois options sont cochées au départ et mémorisées (`rayons`, `textures_ia`, `phares`).

![Rue, avant et après les rayons](docs/rayons-avant-apres.jpg)

- **Éclairage par lancer de rayons** : ombres du soleil exactes, lumière renvoyée par les façades et le sol, reflets des bâtiments hors de l'écran. Il faut une carte et un pilote qui offrent `VK_KHR_ray_query`
  et `VK_KHR_acceleration_structure` (GeForce RTX, et cartes AMD ou Intel équivalentes). Sinon la case est grisée et les cartes d'ombre servent comme avant. `GF_RAYONS=0` (variable d'environnement) l'interdit, pour comparer ou isoler une panne.
  Les arbres et les treillis ne sont pas dans la scène des rayons : leurs ombres viennent toujours des cartes d'ombre. Voir `src/render/GlobeRays.cpp`, `shaders/rays.glsl`, `shaders/raylight.glsl`.
- **Textures affinées par IA** : quand on est plus près que la finesse de la photo aérienne, un petit réseau (`shaders/finetexture.glsl`) redresse les contours au lieu de les étaler. Mesure sur des captures qu'il n'a jamais vues :
  33,6 dB, contre 32,4 dB en lecture linéaire et 32,9 dB en bicubique. Le gain est donc visible sur les bords, mais modeste. Il n'ajoute aucune information : ne pas l'utiliser pour mesurer. Pour l'entraîner sur d'autres images : `tools/train_fine_texture.py`.
- **Faisceaux des phares** : voir « Ports et phares ».

Le principe s'inspire de RTX Kit (rayons, *neural shaders*), mais **aucune bibliothèque NVIDIA n'est ajoutée** : tout repose sur des extensions Vulkan standard et du GLSL ordinaire. DLSS reste une option séparée, voir ci-dessus.

## Panneau des données

Les panneaux sont empilés à gauche de la vue. Un seul peut être ouvert à la fois : en ouvrir un replie les autres ; cliquer sur celui qui est
ouvert les replie tous. Un contenu trop haut défile.

- **Meilleure résolution automatique** (cochée par défaut) : à chaque endroit, la photo du sol la plus fine parmi les couches cochées passe
  devant, quel que soit l'ordre de la liste. Les autres ne sont téléchargées que si elle a des zones vides, manque ici ou n'est pas encore
  arrivée. Les cartes, l'eau et les lumières restent au-dessus, dans l'ordre choisi. La barre d'état donne la photo montrée au point visé et sa
  finesse réelle. Décochée, seul l'ordre de la liste compte.
- **Case à cocher** : affiche ou masque la couche. Une couche masquée ne télécharge rien.
- **Ordre** : glisser une ligne, ou utiliser Monter et Descendre. La première ligne est dessinée en dernier, donc au-dessus.
- **Transparence** : sélectionner une ligne, puis régler le curseur de 0 à 100 %.
- **⚠ serveur injoignable** : affiché après quatre échecs de suite.

Les reliefs ont leur propre liste à cocher, un seul à la fois ; si son serveur ne répond pas, un autre le remplace. Les étoiles et l'atmosphère
n'ont qu'une case à cocher. Les choix de rendu et de couches sont conservés dans la configuration ; le catalogue sert de valeur de départ.

Exagération, teintes d'altitude, pentes et courbes de niveau sont réunies dans le panneau *Relief*.
La palette d'altitude (relief classique, Viridis, niveaux de gris ou Inferno) s'applique avec l'intensité des teintes ; minimum et maximum règlent
son contraste. *Caler sur la vue actuelle* estime la plage à partir des reliefs déjà chargés sous l'image.

### Bâtiments 3D, végétation et relief fin

Ces couches n'ont de sens que de près : elles ne sont ni téléchargées ni affichées au-delà de leur zoom d'activation, rappelé
sous leur nom. Les distances sont des ordres de grandeur, pour une vue de 900 pixels de haut.

| Couche | S'active à | Au départ |
|---|---|---|
| Photos aériennes IGN (France) | 20 km environ (zoom 13) | cochée |
| Bâtiments 3D IGN, BD TOPO (France) | 5 km environ (zoom 15) | cochée |
| Bâtiments 3D OpenStreetMap, par OpenFreeMap (monde) | 5 km environ (zoom 15) | cochée |
| Végétation IGN : BD TOPO, BD Forêt, hauteurs LiDAR HD (France) | 5 km environ (zoom 15) | cochée |
| Végétation OpenStreetMap, par OpenFreeMap (monde) | 5 km environ (zoom 15) | cochée |
| Relief fin LiDAR HD, sol nu (France) | 5 km environ (zoom 15) | cochée |
| Relief de surface LiDAR HD, avec arbres et toits (France) | 5 km environ (zoom 15) | décochée |

**États-Unis, Japon, Europe.** Toutes ces couches sont cochées au départ, sauf le relief de surface néerlandais :

| Pays | Photo proche | Relief fin | Végétation et cultures |
|---|---|---|---|
| États-Unis (hors Alaska et Hawaï) | NAIP, 60 cm | 3DEP, sol nu | photos NAIP en couleurs et infrarouge |
| Japon | GSI | GSI à 5 m, puis 1 m là où il existe | photos GSI |
| Pays-Bas | PDOK | AHN à 50 cm, sol nu et surface | LiDAR AHN, photos, infrarouge, parcelles déclarées (BRP) ; toits réels d'après le LiDAR |
| Suisse, Autriche, Espagne | swisstopo, basemap.at, PNOA | relief mondial | photos |

- La carte (bois, champs, bâtiments) y vient d'OpenStreetMap. Hors de France et des Pays-Bas, la hauteur des arbres est déduite de leur largeur.
- **Adresses et réglages de ces services : repris de leurs pages officielles, mais jamais essayés en ligne lors du développement.** Une couche en panne est signalée
  dans la liste, et la couche mondiale prend le relais.
- Le codage des altitudes japonaises (`gsiHeights`) a été écrit de mémoire : à vérifier sur un lieu d'altitude connue.
- L'Angleterre publie son LiDAR dans une projection que le moteur ne demande pas en ligne : non retenue. Le registre des cultures américain (CDL) non plus, faute d'accès vérifié.

- **Toits réels** (France) : le LiDAR HD donne la forme de chaque toit. Le nuage bruité est lissé en pans nets : les plans sont retrouvés, alignés sur les murs,
  puis coupés le long des faîtages et des décrochements ; les pignons montent jusqu'au toit. Une coupole ou une voûte reçoit une surface courbe. Cheminées et
  branches sont écartées (`src/data/LidarRoof.cpp`).
- Sans LiDAR ni photo de rue, ou si des arbres cachent le toit, un bâtiment reste un volume simple à toit plat. L'aspect des murs est décrit dans « Façades ».
  Une hauteur absente est estimée d'après les étages (3 m chacun), sinon fixée à 5 m.
- OpenStreetMap ne sert que là où l'IGN n'a aucun bâtiment, par carré d'environ 800 m.
- À courte portée, le carreau visé peut aussi être interrogé auprès d'Overpass : si un repère nommé y est trouvé, ses `building:part` OSM géoréférencés et munis d'une hauteur ou d'un nombre d'étages explicites affinent le volume. Sans ces données, le maillage de base reste affiché ; la forme du toit d'un monument est lue ou déduite, voir « Façades ». Les plans et scans ouverts sans géoréférencement et format 3D vérifiables ne sont pas importés.
- Relief de surface : les bâtiments de la carte y sont remplacés par leurs volumes, voir « Végétation ».
- Le relief fin est fondu dans le relief mondial en ligne. Là où le LiDAR HD n'est pas disponible, le relief mondial reste.

### Façades

![Avant et après, dans une rue inventée](docs/facades-avant-apres.jpg)

*Images calculées par le moteur sur des bâtiments inventés. Autres régions : `docs/facades-regions.jpg`.*

Chaque mur prend la meilleure source disponible :

1. **Vraie photo**, à moins de 900 m, si le mur a été bien vu. Les rues viennent de Panoramax. Pour les lieux connus, Wikimedia Commons cherche plus largement et utilise, quand elles existent, les données structurées du point de vue et de son orientation ; le contour des toits est quand même recalé sur la carte avant de redresser la façade. Les photos trop incertaines sont écartées. La couleur d'un bâtiment
   photographié est étendue à ses autres murs.
2. **Texture en relief**, partout ailleurs : 32 familles, dont 14 pour les monuments, voir plus bas (pierre de taille à balcons, brique, colombages, enduit à volets, béton, verre, bardage, édifice religieux, bardeaux de bois,
   maison japonaise...). Le choix suit l'usage, les matériaux et la date de la BD TOPO en France, la couleur relevée dans OpenStreetMap, puis la région, l'emprise et la hauteur
   (`src/core/Facades.cpp`). Travées et étages s'ajustent à chaque mur ; un mur mitoyen reste sans fenêtre.

**Monuments.** Quatorze familles ont leur relief propre, profond de 1,2 m au lieu de 0,45, et un couronnement au dernier étage : gothique, arcades romaines, pagode, colonnade antique, arcs persans et
ottomans, forteresse, treillis de fer, palais impérial, palais classique, ruine, pyramide, grès sculpté khmer ou indien, basilique, marbres de Toscane. L'architecture vient, dans l'ordre, des attributs OSM (`building:architecture`, `religion`, `historic:civilization`, `castle_type`, `start_date`...), puis d'une liste
d'environ cent cinquante lieux célèbres reconnus à leur position (`knownLandmark` dans `src/core/Facades.cpp`), qui marche avec toutes les sources et hors ligne. Les parties OSM d'un monument, qui ne portent
souvent qu'une hauteur, héritent de son aspect. Sur un mur courbe, les travées se suivent sans coupure d'un point du contour à l'autre.

**Formes des monuments.** Un monument n'est plus une boîte : toits de tuiles débordants aux angles relevés et étages en retrait pour une pagode ou un palais impérial, combles d'ardoise pour un palais,
murs épais sans toit et pignons pour des ruines, pyramides lisses, à degrés ou de verre, coupoles, bulbes, tours khmères, fronton d'un temple, profil courbe et ajouré d'une tour de fer. Si la carte donne
`roof:shape`, `roof:height` ou `roof:colour`, ils l'emportent ; sinon la forme vient de l'architecture, et ce que veut dire « palais », « château » ou « temple » dépend de l'aire culturelle (`heritageOf`).
Un toit mesuré par LiDAR est gardé, sauf pour une ruine ou une pyramide. Le tout s'applique à tout monument reconnu, pas à une liste de lieux.

Une grande église reçoit une coupole complète à sa croisée, trouvée comme le point le plus loin des murs : tambour percé de baies, calotte à nervures, lanterne et croix. Saint-Pierre de Rome, Florence,
Saint-Paul de Londres et le Capitole ont leurs cotes propres (`domeSites`) ; leur coupole remplace les volumes ronds de la carte, et la nef redescend à sa hauteur.

![Basiliques](docs/monuments-basiliques.jpg)

![Formes des monuments](docs/monuments-formes.jpg)

![Monuments, avant et après](docs/monuments-avant-apres.jpg)

*Volumes inventés ; textures, travées et shader du moteur, affichés dans un navigateur avec un éclairage simplifié. Autres familles : `docs/monuments.jpg`.*

**Monuments et ponts ajourés.** Une carte décrit un volume plein : la tour Eiffel devenait une pyramide, l'Arc de triomphe un immeuble, et un pont n'existait pas. Quinze ouvrages sont maintenant construits en mètres
d'après leurs cotes (`src/data/OpenModels.cpp`) et remplacent les volumes de la carte : tour Eiffel, tour de Tokyo, arcs de l'Étoile et du Carrousel, Grande Arche, porte de Brandebourg, Gateway Arch, Golden Gate, ponts de
Brooklyn et du 25-Avril, Tower Bridge, Harbour Bridge de Sydney, viaduc de Millau, pont du Gard, pont Alexandre-III. Quinze biens du patrimoine mondial suivent la même règle, voir plus bas. S'y ajoutent, sans liste : tout bâtiment rectangulaire que la BD TOPO ou OSM nomme « arc de triomphe », percé d'un passage
voûté ; tout amphithéâtre d'un seul tenant, creusé de gradins ; toute tour de fer d'un seul contour, à jour.

- **Transparence** : le vide n'est pas une texture translucide, qu'il faudrait trier. `shaders/lattice.glsl` calcule la part de chaque pixel couverte par une barre et écarte les autres (`discard`), donc ce qui est derrière se voit
  toujours correctement. Une barre plus fine qu'un pixel est tirée au sort selon cette part : de loin, un treillis s'éclaircit au lieu de se boucher ou de disparaître. Un cumul temporel (DLSS ou natif) lisse le grain qui reste.
- **Ombres** : `building_shadow.frag` applique la même découpe aux cartes d'ombre ; la lumière passe entre les barres.
- **Matières** : métal peint sans photo aérienne plaquée dessus, pierre appareillée en mètres qui se raccorde d'une face à l'autre et sous les voûtes, vitrages.
- **De loin** : ces ouvrages restent dessinés quand leurs voisins ne le sont plus (réglage « Grands monuments et ponts visibles de loin »), et un pont est présent même si la tuile de bâtiments est vide ou absente, en mer.
- **Place** : `data/monuments.json`, lu au démarrage, donne la latitude, la longitude et le cap de chacun (degrés, du nord vers l'est ; direction du pont, ou du passage sous un arc). S'il en manque, les valeurs du programme servent.

Cotes : Wikipédia (Arc de Triomphe, tour Eiffel, Tower Bridge, pont de Brooklyn), Structurae (Millau, Sydney, pont du Gard, Golden Gate), goldengate.org. Le reste est estimé, et signalé « de mémoire, à vérifier » dans le code : arc du Carrousel,
Grande Arche, tour de Tokyo, pont du 25-Avril, hauteurs du pont Alexandre-III, caps des ponts et des portes. Un cap faux de 1° décale de 11 m le bout d'un pont long de 1 300 m : à recaler sur la photo aérienne.
Les sculptures de l'Étoile et les quadriges sont des volumes simplifiés. Les huit fermes du pont Alexandre-III en remplacent quinze, et les arches du pont du Gard sont égales.

![Monuments et ponts ajourés, avant et après](docs/monuments-ajoures.jpg)

*Géométrie et shaders du projet (`building.vert`, `building.frag`, `building_shadow.frag`), exécutés par un pilote OpenGL logiciel hors de l'application, sans atmosphère ni passes finales. Emprises d'origine simplifiées.*

**Grande Muraille.** Le tronçon de Mutianyu est construit sur 2 250 m, avec 23 tours dont la triple tour de Zhengguantai, un double rang de créneaux et un chemin de ronde en marches. Chaque morceau suit le relief.
Les deux bouts et la longueur viennent de sources publiques ; **le tracé entre les deux est estimé**. Pour le caler sur la photo aérienne, ajouter dans `data/monuments.json`, à l'entrée « Grande Muraille de Mutianyu »,
`"trace": [[lat, lon], [lat, lon], …]` : les tours se répartissent le long de ce tracé.

![Grande Muraille](docs/grande-muraille.jpg)

**Ports et phares.** (`src/data/HarbourModels.cpp`)

- **Quais** : un appontement (`man_made=pier` dans OSM, classe `pier` d'OpenMapTiles) devient un tablier de bois sur pieux, avec bittes et échelles ; un quai, une jetée ou un bassin devient un ouvrage de pierre avec défenses.
  Les noms lus dans la BD TOPO (`construction_lineaire`, `construction_surfacique` ; « Quai », « Jetée », « Ponton ») ont été écrits de mémoire : à vérifier avec l'édition utilisée. Un quai absent de la carte n'est pas inventé.
- **Phares** : 32 phares célèbres (Créac'h, Cordouan, Île Vierge, Eckmühl, Ar-Men, Hatteras, Gênes…), et tout `man_made=lighthouse` d'OSM quand Overpass répond. La lampe s'allume quand le soleil est couché ; son faisceau tourne, éclaire la brume, le sol et les murs. Au plus huit feux à la fois.
  Les rythmes, certaines hauteurs et les silhouettes sont de mémoire, à vérifier. **Ne pas utiliser pour la navigation.**

![Port et phare](docs/ports-phares.jpg)

*Images du moteur sur des terrains d'essai inventés, calculées par un pilote Vulkan logiciel.*

**Patrimoine mondial de l'UNESCO.** Un contour et une hauteur ne décrivent ni une statue, ni un cercle de pierres levées, ni une coque. Vingt biens sont donc construits en mètres (`src/data/HeritageModels.cpp`) :
Taj Mahal, opéra de Sydney, statue de la Liberté, Christ rédempteur de Rio, pyramide de Kukulcán, moai d'Ahu Tongariki, Stonehenge, pont du Forth, tour de Pise, Parthénon, vieux pont de Mostar, temple du Ciel, torii
d'Itsukushima, Angkor Vat, Borobudur, Mont-Saint-Michel, Potala, grande pyramide de Gizeh, Trésor de Pétra et tronçon de la Grande Muraille à Mutianyu. Ils ont les mêmes propriétés que les ouvrages ajourés : présents même si la carte ne connaît aucun bâtiment à cet endroit (Stonehenge, moai, torii en mer), visibles de loin, ombres exactes,
place et cap à corriger dans `data/monuments.json`. Les nouvelles formes ajoutent des assises à la pyramide, une façade sculptée au Trésor et des tours, créneaux et un tracé courbe à la Muraille ; leurs dimensions et positions restent des approximations à recaler.
Une cinquantaine d'autres biens (Bourges, Alhambra, Karnak, Konarak, Hué, Tikal...) reçoivent l'architecture qui leur convient par leur position. Les modèles uniques sont ajoutés par lots ; ce lot ne remplace aucun modèle personnalisé existant, mais remplace les volumes génériques de la carte dans son emprise.

![Patrimoine mondial](docs/patrimoine-mondial.jpg)

*Géométrie du projet, dessinée hors de l'application par un programme de contrôle : éclairage, sol et joints de pierre simplifiés, sans les textures ni les shaders du moteur.*

- **Cotes** : Wikipédia et Structurae (Taj Mahal, Sydney, Kukulcán, Forth, Mostar, Borobudur, Parthénon, Pise, Christ, pyramide de Gizeh, Trésor de Pétra), National Park Service (Liberté), English Heritage (Stonehenge), ville de Pékin (temple du Ciel), office de
  tourisme de Miyajima (torii). Le détail et ce qui est estimé sont écrits en tête de chaque fonction.
- **À vérifier sur la photo aérienne** : les caps, sauf Kukulcán ; la position d'Ahu Tongariki, écrite de mémoire ; celle du pont du Forth, incertaine d'une centaine de mètres dans l'axe ; le tracé du tronçon de Mutianyu ; les positions de la cinquantaine d'autres biens, écrites de mémoire.
- **Simplifié** : sculptures en volumes, place des coques de Sydney, taille de chaque moai, pierres bleues et pierres couchées de Stonehenge, lacunes du Parthénon.
- La Liste compte plus de mille biens. Les autres gardent les règles générales ; les sites naturels et les centres historiques n'ont pas de forme propre.

- Les positions de la liste ont été écrites de mémoire : à vérifier. Une forme déduite est plausible, pas relevée : coupole centrale, étages d'une pagode ou hauteur de murs en ruine peuvent différer de la réalité. Terrasses de Machu Picchu : ce sont celles du relief et de la photo aérienne.

**Suréchantillonnage et lissage.** Les textures sont peintes à 768 points de côté, leur relief est lissé, puis elles sont réduites à 256. Les photos sont redressées avec 4 à 16 points par
pixel, puis débruitées sans toucher aux arêtes. À l'écran, chaque pixel de façade est la moyenne de quatre points, où le regard et l'ombre traversent le relief : fenêtres en retrait,
volets, balcons et corniches ont une vraie profondeur, sans scintiller. Les vitres reflètent le ciel ; la nuit, une partie est éclairée.

- **Une texture est un aspect plausible, pas la vraie façade.** Les règles régionales viennent de connaissances générales.
- Les matériaux de la BD TOPO sont lus comme les codes des fichiers fonciers (1 pierre, 3 béton, 4 briques...). Les noms des attributs et les valeurs d'usage ont été écrits de mémoire : à
  vérifier avec l'édition servie.
- Photos de Commons : il faut une licence libre, une focale et un azimut au moins approché, donc beaucoup de photos sont inutilisables. Commons ne floute pas les passants : les 2,4 m du bas des
  murs ne sont jamais repris. Auteur, titre et licence de chaque photo utilisée s'affichent avec les mentions.
- Le relief est dans la texture : la silhouette du bâtiment reste plane. Case à décocher dans le panneau « Qualité d'image » si l'affichage ralentit.

### Végétation

![Six paysages et leurs essences](docs/vegetation.jpg)

*Images calculées par le moteur sur un relief et des parcelles d'essai, aux coordonnées indiquées ; ce ne sont pas les vrais paysages de ces lieux.*

Des arbres en volume poussent là où la carte signale un bois, une haie, une lande, un verger ou une vigne et, partout où la détection ci-dessous en trouve un.
Les essences dépendent du lieu, selon l'indice le plus précis disponible :

1. **Essence relevée** (France) : la BD Forêt de l'IGN donne l'essence dominante des peuplements (hêtre, pin maritime, douglas...). Environ 7 % d'arbres
   d'accompagnement s'y ajoutent.
2. **Type de végétation** : feuillus, conifères, mixte, haie, verger...
3. **Région et altitude** : 17 régions du monde et 52 essences. Par exemple pin maritime dans les Landes, hêtre, sapin et épicéa dans les Vosges, mélèze
   et pin à crochets en haute montagne, pin d'Alep et garrigue en Provence, acacia parasol dans la savane.

**Détection** (là où une photo fine ou un LiDAR est disponible). Quatre indices votent pour chaque point, tous les 80 cm environ (`src/data/Greenery.cpp`) :

- la couleur : photo infrarouge (France, Pays-Bas, États-Unis), où une feuille se détache nettement, et photo en couleurs naturelles ;
- la hauteur au-dessus du sol, d'après le LiDAR (France, Pays-Bas) ;
- la forme : un feuillage est irrégulier, un toit est fait de plans ;
- la carte : bois, bâtiments.

Un indice manquant ne vote pas. Sans aucune hauteur, les arbres sont cherchés sur la photo seule : taches vertes plus sombres et plus grenues qu'un pré, en écartant leur ombre. Chaque arbre est ensuite délimité : il est planté à sa vraie place, avec sa hauteur, sa largeur et la nuance relevée sur la
photo. L'infrarouge aide aussi à séparer feuillus et conifères. Arbres de rue, de jardin et bosquets absents de la carte apparaissent donc.

**Remplacement de la donnée.** Là où un arbre est détecté, il remplace la donnée brute :

- sur la photo aérienne, son image à plat laisse place à un sous-bois, à la couleur du sol voisin ; au loin, quand les arbres dessinés s'éclaircissent,
  la photo revient peu à peu ;
- dans le relief de surface LiDAR, sa bosse est ramenée au sol. Les bâtiments de la carte y sont remplacés de même par leurs volumes. Ce que le moteur ne
  dessine pas (hangar absent de la carte, pont, pylône) reste dans le relief.

Décocher la végétation ou les bâtiments rend la donnée d'origine.

![Avant et après, sur un quartier inventé](docs/detection-avant-apres.jpg)

Sur ce quartier inventé (`vegetation_tests`), hors des bois, 98 % des arbres sont retrouvés et plus de 99 % des arbres plantés sont vrais. Sur une variante plus difficile (arbres contre un mur, au bord
d'une tuile, houppiers mêlés, zone sans LiDAR), 91 % sont retrouvés et 99 % sont vrais ; sur la photo seule, 89 % et 88 %. De vraies données
donneront moins : photos et LiDAR de dates différentes, arbres sans feuilles, houppiers mêlés.

**Hauteurs.** Là où le modèle de hauteur LiDAR HD de l'IGN existe, chaque arbre prend sa hauteur mesurée, une coupe ou une clairière reste vide, et les
arbres isolés, en ville ou au bord d'un chemin, apparaissent à leur place. Ailleurs, la hauteur est une taille courante de l'essence.

**Mouvement.** Les troncs plient sous des rafales qui traversent la forêt, les branches se balancent, les feuilles frémissent. La force se règle dans le
panneau *Végétation* ; la direction se règle dans le panneau *Eau*. À 0, l'image n'est plus recalculée en continu.

**LOD en grappes (facultatif).** La section séparée *LOD végétal avancé* regroupe les arbres et cultures les plus éloignés par cellules stables de 24 m,
seulement lorsqu'ils occupent au plus 16 pixels. Cela réduit le nombre d'instances sans toucher aux formes proches. Cette implémentation Vulkan est
originale et facultative ; elle n'intègre ni Falcor ni le SDK propriétaire RTX Mega Geometry. Le rendu actuel reste le réglage par défaut.

La barre d'état nomme l'essence de l'arbre visé.

**À savoir**

- Sans mesure LiDAR, la position de chaque arbre dans un bois est tirée au sort, toujours la même : ce n'est pas un relevé.
- Sur la photo seule, une haie basse ou un massif sombre peut passer pour un arbre, et une hauteur n'est qu'une estimation. Sans photo fine, seule la carte est utilisée.
- Une tuile de 800 m demande environ 4 Mo de hauteurs et deux photos de 1024 pixels, gardées dans le cache disque.
- Régions, étages d'altitude et proportions sont des règles simplifiées (`src/core/Flora.cpp`), à faire valider par un forestier pour un usage technique.
- Les saisons ne sont pas représentées : le feuillage des arbres est celui de l'été.
- Au loin, seule une partie des arbres est dessinée ; au-delà de 110 000 dans la vue, la densité baisse d'elle-même.
- Relief de surface : si le sol nu ou la détection manquent, il garde ses arbres et les volumes y sont masqués.
- Formes et feuillages sont calculés au démarrage : aucun modèle ni aucune image à installer.

### Herbe et champs

![Avant et après, sur des parcelles inventées](docs/champs-avant-apres.jpg)

*Images calculées par le moteur sur des parcelles d'essai. Autres cultures : `docs/cultures.jpg`.*

De près, l'herbe et les cultures sont dessinées en volume et bougent au vent. La tuile est découpée en parcelles (`src/data/Fields.cpp`), puis chaque parcelle reçoit
une culture, selon l'indice le plus sûr :

1. **Parcelle déclarée** : registre parcellaire graphique (France) ou BRP (Pays-Bas).
2. **Estimation** (`src/core/Crops.cpp`) : la couleur de la parcelle élimine l'impossible, la région choisit ensuite. Jaune vif : colza ; violet en Provence : lavande ; vert
   sombre dans le Midwest : maïs ou soja ; au Japon : riz. Une rizière n'est estimée que si la carte indique un champ (`farmland`) et si le lieu est dans un bassin
   rizicole (`riceGrows`) ; ces bassins sont tracés à grands traits, à vérifier avec une carte rizicole.

La teinte vient de la photo. Une terre nue reste nue, une moisson faite devient un chaume, une culture n'est en fleur que si la photo le montre. La barre d'état donne la
culture de la parcelle visée, avec « déclarée » ou « estimée ». La distance d'affichage se règle dans le panneau *Végétation* ; au-delà, la photo suffit.

Le blé et le riz mûr ont des épis et des panicules en volume et une lisière franche ; le riz en herbe pousse dans une rizière inondée, qui reflète le ciel ; le maïs a des feuilles arquées, des épis et des panicules mâles.
Les pelouses sont un gazon serré, tondu en bandes ; les prairies sont plus hautes et fleuries.

- **Une culture estimée est une hypothèse, pas un relevé.** Les règles viennent de connaissances générales, à faire valider par un agronome pour un usage technique.
- Les correspondances des codes de cultures (français et néerlandais) ont été écrites de mémoire : à vérifier avec les nomenclatures de l'édition utilisée.
- La photo et la déclaration peuvent dater d'années différentes.
- Sans photo fine, la culture n'est tirée que d'après la région, et sa teinte peut différer de l'image du sol.

### Photos de rue

À moins de 900 m, Estreol Globe 3D cherche des photos libres autour du point visé sur **Panoramax** (https://panoramax.fr) et **Wikimedia Commons** (façades seulement, voir « Façades »), sans clé, et s'en sert pour améliorer les bâtiments. Commons cherche jusqu'à 500 m autour du carré courant et privilégie les photos dont les données structurées indiquent le point de vue et sa direction :

- **Taille** : le bord du toit se découpe sur le ciel. Son angle et la distance du mur donnent la hauteur.
- **Forme** : un profil en triangle sur un mur étroit donne un toit à deux pans, avec la hauteur du faîte.
- **Texture** : la photo la mieux placée est redressée et posée sur le mur.

![Avant et après, sur une rue inventée](docs/photos-de-rue-avant-apres.jpg)

Fiabilité :

- La position et l'orientation de chaque photo sont recalées en comparant le contour des toits aux coins des bâtiments de la carte. Une photo qui ne
  s'accorde pas nettement ne donne pas de façade et pèse moins dans la hauteur.
- La hauteur retenue est une moyenne pondérée par les incertitudes, hauteur de la carte comprise. Ce qui est trop éloigné est écarté.
- Le calcul a été vérifié sur des rues inventées (`street_tests`) : l'erreur moyenne y passe de 10 à 16 m à moins de 0,5 m pour une hauteur
  inconnue. **Sur de vraies photos, elle sera plus forte** : arbres, pentes, voitures et objectifs déformants ne sont pas simulés. Ne pas s'en servir
  comme mesure.

Vie privée et licences : les coordonnées d'un carré d'environ 200 m sont envoyées au service. Panoramax floute visages et plaques avant de publier.
Seules les licences ouvertes sont acceptées (Etalab, CC BY, CC BY-SA, CC0, domaine public) ; chaque auteur utilisé est cité dans le journal déplié. Pour CC BY-SA, une
image dérivée doit être partagée sous la même licence. La recherche se coupe dans le panneau *Qualité d'image*.

### Correspondance avec `worldwind.layers.xml`

`data/worldwind.json`, chargé par défaut, reprend la liste de NASA WorldWind Java. Visibles au départ : Blue
Marble (NASA GIBS), Sentinel-2 et le relief Terrain Tiles. Les couches servies par les serveurs WorldWind de la NASA
restent disponibles mais décochées : leur arrêt a été annoncé en 2019 et leur disponibilité n'est pas garantie.

| WorldWind | Estreol Globe 3D |
|---|---|
| Stars, SkyGradient | étoiles et atmosphère calculées par les shaders |
| BMNGOneImage, BMNGWMSLayer2 | Blue Marble de NASA GIBS ; version d'origine sur le serveur WMS de WorldWind |
| LandsatI3WMSLayer2 | i-cubed Landsat, serveur WMS de WorldWind |
| USGSNAIPPlusLayer | USGS Imagery Only, service officiel actuel |
| BingImagery | remplacé par Sentinel-2 : Bing demande une clé et un contrat Microsoft |
| USGSTNMTopo, USGSTNMTopoLarge, USGSTopo 250K / 100K / 24K | USGS Topo, une seule couche multi-échelle |
| CountryBoundariesLayer | Reference Features de NASA GIBS (frontières et routes) |
| OpenStreetMap | serveur officiel d'OpenStreetMap, dont la politique d'usage s'applique |
| EarthAtNightLayer | NASA GIBS City Lights 2012, visible du côté sombre |
| NASAWFSPlaceNameLayer, WorldMap, Scalebar, Compass | non repris : noms de lieux, mini-carte, échelle et boussole |

### Téléchargements

Le journal translucide, replié par défaut en bas de la vue, montre le résumé et l'avancement. Le déplier affiche le détail
des téléchargements, les causes des erreurs et les attributions des sources visibles ; son opacité se règle avec le curseur
du journal. Six requêtes au plus par serveur : un serveur en panne ne bloque pas les autres. L'accès HTTPS demande le module
« tls » de Qt, copié par windeployqt.

### Google Earth

Non intégré. L'imagerie satellite et la 3D de Google ne sont accessibles que par l'API Map Tiles, avec une clé, et Google
les refuse aux comptes de facturation de l'Espace économique européen (depuis le 8 juillet 2025). Le cache hors ligne est
aussi interdit. Alternative libre pour la France : « Photos aériennes IGN ».

### Nombre de couches

Jusqu'à 100 images, toutes affichables ensemble. Les tuiles sont rangées dans 24 textures en tableau au plus, soit environ
1,1 Go de mémoire graphique au maximum. Au-delà de 12 couches affichées, celles qui sont cachées par une image opaque ne
sont pas téléchargées, et la finesse baisse si le reste ne tient pas dans le cache.

### Recherche d'un lieu

Le champ en haut de la fenêtre accepte un nom, une adresse, des coordonnées GPS (degrés décimaux ou degrés, minutes,
secondes) ou un lien Google Maps qui en contient. Les noms sont envoyés à Nominatim, le service d'OpenStreetMap : une requête
par seconde au plus, sans recherche pendant la frappe. Ne pas y saisir d'information confidentielle.

Les résultats de Google ne peuvent pas être affichés ici : ses conditions l'interdisent hors d'une carte Google. Le bouton
« Google Maps » ouvre donc la recherche dans le navigateur ; les coordonnées copiées se collent dans le champ.

### Eau

La couche « Mers et océans » (`"type": "water"`) est dessinée à l'altitude 0, partout où le relief local est négatif.
Comme les autres couches, elle a une case, un rang et une transparence dans le panneau Données. Les vagues, le vent,
l'écume et la limpidité se règlent dans le panneau *Eau*.

- Houle : spectre de Pierson-Moskowitz et transformée de Fourier sur le GPU, trois motifs de 256 × 256, chaque image.
- Reflets du ciel et du Soleil selon la rugosité, absorption selon la profondeur, écume selon le vent.
- « Même rendu à tout zoom » : au-dessus de 1200 m d'altitude, les vagues grandissent avec l'altitude pour garder la même
  taille à l'écran. Leur taille n'est alors plus réelle. Décocher la case rend la taille réelle, invisible de loin.
- La surface reste géométriquement plane : les vagues sont calculées par pixel et n'ondulent pas l'horizon.
- Les terres situées sous le niveau de la mer (polders, mer Morte) sont donc aussi recouvertes.

### Fleuves, rivières et chutes

La carte donne le tracé du cours d'eau ; son écoulement vient du **gradient d'altitude**, calculé pour chaque pixel dans `shaders/river.glsl` :

- Vitesse : formule de Manning-Strickler sur la pente mesurée le long de 80 m, plus lente près des rives. Une rivière plate garde la vitesse courante de sa classe.
- Rapides : écume étirée par le courant et ondes stationnaires, là où la ligne d'eau descend de plus de 1 à 6 %.
- Chutes : dès une pente de 16 à 48 %, l'eau suit la ligne de plus grande pente et accélère selon la chute libre. Une paroi sèche au bord de l'eau n'est pas une chute.
- Au pied d'une chute, l'écume dépend de la hauteur tombée et s'efface vers l'aval.

`FrameData` (C++) et `common.glsl` doivent garder les mêmes positions : `GlobeRenderer.h` le vérifie à la compilation. De loin, les images viennent de deux
serveurs, Sentinel-2 (EOX) et Blue Marble (NASA). Si aucun ne répond, la terre prend une couleur approchée, d'après l'altitude et la latitude.

Les images, les cartes d'eau, de routes et de sous-bois partagent jusqu'à 32 réserves de textures, dont près de la moitié est gardée pour les photos. Au loin, l'eau vient d'une
carte plus grossière et les routes de la seule photo.

Limites : la finesse dépend du relief chargé ; un relief lissé adoucit la chute. L'écume du bassin peut s'interrompre au bord d'une tuile de relief.
Il n'y a pas de nuage d'embruns en volume. Ce n'est pas une simulation hydraulique.

### Langue

L'interface existe en anglais (par défaut), français et espagnol. Le choix se fait dans le panneau *Paramètres* ; il est enregistré sous `interface/langue` et
s'applique aussitôt, sans redémarrer.

Les textes du code sont en français ; les traductions sont dans `translations/estreol_en.ts` et `estreol_es.ts` (Qt Linguist). Après un changement de texte :
`cmake --build <dossier> --target update_translations`, compléter les entrées nouvelles dans Qt Linguist, puis recompiler. Les noms venus des fichiers de données
sont relevés dans `translations/catalog_names.h`. Pour une autre langue, ajouter un fichier `.ts` dans `CMakeLists.txt`, son `.qm` dans `estreol.qrc` et une ligne dans `src/app/Language.cpp`.

Les fichiers QML et les traductions sont intégrés à l'exécutable par `estreol.qrc`. Un nouveau fichier QML s'ajoute là et dans `src/qml/qmldir` ; CMake signale un oubli.
Les `.ts` sont compilés en `.qm` dans `translations/` à chaque compilation : Qt ne lit que ces derniers, à ne pas modifier ni archiver.

### Cache

Le panneau *Paramètres* règle deux caches. Les choix sont enregistrés.

- **Disque** (10 Go par défaut) : images et relief déjà téléchargés. Plus grand, les lieux déjà vus reviennent sans réseau. Le réduire efface les plus anciens.
- **Mémoire graphique** (2 Go par défaut) : images prêtes à l'affichage. Plus grande, moins d'images floues à l'horizon et moins de rechargements. Elle ne
  dépasse jamais 60 % de celle de la carte ; le relief, les bâtiments et le rendu s'y ajoutent.

### Configuration enregistrée

À la fermeture, `EstreolGlobe3D.ini` est écrit à côté de l'exécutable : ordre, cases et transparence des couches, relief,
réglages du rendu, de la lumière et de l'eau, vue, fichiers locaux ajoutés, catalogue, fenêtre et panneaux. Il est relu au
démarrage et l'emporte sur `worldwind.xml`. Si ce dossier est protégé en écriture, le fichier va dans le dossier de
configuration de l'utilisateur. Les anciennes configurations `GlobeFusion.ini` sont reprises automatiquement. `--reset` l'efface ;
`--catalog` ignore l'état enregistré des couches.
Le fichier contient des chemins locaux : à vérifier avant de le partager.

### Réglages lus dans `worldwind.xml`

`data/worldwind.xml` est lu au démarrage (ou `--worldwind fichier`).

| Propriété | Effet |
|---|---|
| InitialLatitude, InitialLongitude, InitialAltitude | vue de départ ; sans longitude, elle vient du fuseau horaire |
| VerticalExaggeration | exagération du relief |
| URLReadTimeout | délai d'attente du réseau, 20 s au moins |
| UrlProxyHost, UrlProxyPort | serveur mandataire HTTP |
| LayerList | informatif : les couches viennent de `worldwind.json` |
| EarthElevationModelConfigFile | informatif : `EarthElevationModelAsBil16.xml` est obsolète, son remplaçant est utilisé |

Les noms de classes Java et les tailles de cache ou de files d'attente sont ignorés.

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
| `src/data` | fichiers locaux : lecture, projections, mosaïques multi-résolution ; tuiles vectorielles de bâtiments et de végétation, plantation ; analyse des photos de rue | Qt Core, GDAL (facultatif) |
| `src/compute` | fusion des reliefs, pentes, vue du ciel, en C et en CUDA | Qt Core, CUDA (facultatif) |
| `src/capture` | écriture des fichiers AVI | Qt Core |
| `src/render` | moteur : `Vk` (socle Vulkan), `Upscaler` (DLSS), `GlobeRenderer` (rendu) | Qt Core, Vulkan, Streamline (facultatif) |
| `src/app` | vue 3D, réseau, décodage, réglages ; `Backend` les présente à l'interface | Qt Gui, Network, Qml |
| `src/qml` | interface : fenêtre, panneaux et contrôles | Qt Quick, `Backend` |
| `shaders` | fusion, éclairage, houle, eau, atmosphère | |

Chaîne de traitement : téléchargement (Qt) -> décodage (pool de threads) -> relief (CUDA ou C)
-> textures GPU -> fusion par pixel dans `terrain.frag` -> atmosphère, tonemapping et trajets dans `composite.frag`
-> DLSS ou `temporal.frag`, sinon lissage dans `smooth.frag` -> netteté dans `sharpen.frag` -> écran.

`common.glsl`, `terrain_draw.glsl` et `building_draw.glsl` décrivent les données envoyées aux shaders, dans le même ordre que les structures de
`GlobeRenderer.h` : modifier les deux ensemble.

Chaque shader commence par un en-tête qui dit son rôle, ses entrées, sa sortie et son principe.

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

L'interface QML est commentée de la même façon : un bloc pour chaque fichier, propriété, signal et fonction. Doxygen ne lit pas le QML ; le filtre
`tools/qml_doxygen.py` le lui présente comme des classes C++. Il demande Python 3 dans le PATH, sans autre module.

## Ajouter une source

Modifier `data/worldwind.json`, ou ouvrir un autre catalogue depuis le panneau Données. Tuiles XYZ ou
WMTS REST en EPSG:3857 (Web Mercator).

| Champ | Valeurs |
|---|---|
| `type` | `imagery` (100 au plus), `elevation` (20 au plus, un seul affiché), `detail` (relief fin), `buildings`, `vegetation` ou `water` |
| `url` | avec `{z}`, `{x}`, `{y}`, ou `{bbox}` (WMS), ou `{west}`, `{south}`, `{east}`, `{north}` (WCS), en mètres EPSG:3857 |
| `encoding` | relief : `terrarium`, `terrain-rgb` ou `bil16` (altitudes brutes, serveurs WorldWind) |
| `blend` | `normal`, `multiply`, `screen`, `night` |
| `minLevel`, `maxLevel` | niveaux de zoom servis |
| `photo` | image du sol, candidate au choix automatique de la meilleure résolution |
| `resolution` | taille réelle d'un pixel (m), si le serveur agrandit ses images aux derniers niveaux |
| `heightMin`, `heightMax` | n'afficher la couche que dans cette tranche d'altitude (m) |
| `whiteIsTransparent` | rend transparent le blanc pur relié au bord des tuiles (remplissage hors zone) |
| `surface` | `detail` : vrai si le relief contient les bâtiments et la végétation |
| `vectorLayer`, `natureField`, `detailField`, `buildingLayer` | `vegetation` : couche des zones, attributs principal et secondaire, couche des bâtiments à contourner |
| `heightFormat` | format de toutes les hauteurs de la couche : `raw32` (défaut, flottants 32 bits sans en-tête), `tiff` ou `gsi-png` (Japon) |
| `canopyUrl` | `vegetation`, facultatif : hauteurs mesurées, 1024 × 1024 en `raw32`, taille libre en `tiff` |
| `canopyGroundUrl` | `vegetation`, facultatif : altitudes du sol, si `canopyUrl` donne celles de la surface |
| `cropsUrl` | `vegetation`, facultatif : parcelles agricoles en GeoJSON (EPSG:3857), avec `code_cultu` et `code_group`, ou `gewas` |
| `colorZoom` | `vegetation` : 1 à 3 si `colorUrl` sert des tuiles `{z}/{x}/{y}` ; celles de ce nombre de niveaux plus fin sont assemblées |
| `lidarSurface` | `buildings` : vrai si `lidarUrl` donne l'altitude de la surface ; `groundUrl` en est retranché |
| `infraredUrl`, `colorUrl` | `vegetation`, facultatif : photos infrarouge (proche infrarouge, rouge, vert) et en couleurs, avec `{bbox}` |
| `lidarUrl`, `groundUrl` | `buildings`, facultatif : hauteurs au-dessus du sol (1024 × 1024) et altitudes du sol (256 × 256), avec `{bbox}` ; `groundUrl` sert aussi aux `detail` de surface |
| `usageField`, `natureField`, `wallField`, `roofField`, `yearField`, `colorField` | `buildings`, facultatif : usage, nature, codes des matériaux, date et couleur `#rrvvbb`, pour l'aspect des façades |
| `standsUrl` | `vegetation`, facultatif : peuplements en GeoJSON (EPSG:3857), avec un attribut `essence` ou `tfv` |
| `tileJson` | `buildings`, `vegetation` : document qui donne l'adresse des tuiles, à la place de `url` |
| `tileLevel` | `buildings`, `vegetation` : niveau des tuiles à télécharger, de 13 à 15 |
| `vectorLayer`, `heightField`, `minHeightField`, `floorsField`, `hiddenField` | `buildings` : couche et attributs de la tuile vectorielle (MVT) |
| `landmarkSearch` | `buildings` : vrai pour chercher ponctuellement sur Overpass des parties OSM détaillées autour du point visé (internet requis) |

Une couche `detail` répond par tuiles de 256 × 256, au format `heightFormat`.

## Données locales

Panneau *Données*, « Ajouter une image » ou « Ajouter un relief » (plusieurs fichiers à la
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

- Lancer de rayons, textures affinées, quais et phares (2.1.0) : essayés avec un pilote Vulkan logiciel seulement, pas encore sur une carte NVIDIA ; vitesse non mesurée.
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
- Bâtiments : débords de toit, lucarnes de moins de 5 m² et cheminées ne sont pas modélisés ; façade vraie seulement avec une photo, plausible sinon ; un grand bâtiment coupé entre deux tuiles peut montrer un léger décalage.
- Photo sur les toits : la prise de vue n'est pas toujours verticale, donc l'image d'un bâtiment élevé peut être décalée de
  quelques mètres et montrer un bout de rue ou de façade.
- Bâtiments : ils apparaissent et disparaissent par carrés, sans fondu.
- Végétation : les rangs d'une vigne ou d'un verger coupés par le bord d'une tuile peuvent se décaler ; l'écorce et le feuillage sont dessinés, pas photographiés.

## Licences

Code : MIT (à confirmer par le porteur du projet). Les données gardent leur propre licence ; les
attributions obligatoires figurent dans les détails du journal déplié :

- Relief WorldWind (SRTM30, ASTER GDEM v2, USGS NED) : service WMS de la NASA, conditions à vérifier avant diffusion
- Terrain Tiles : https://github.com/tilezen/joerd/blob/master/docs/attribution.md
- NASA GIBS : https://www.earthdata.nasa.gov/gibs
- NVIDIA Streamline et DLSS, non fournis avec Estreol Globe 3D : licences propres à NVIDIA, à lire avant toute diffusion
- Photos de rue : Panoramax, licence et auteur propres à chaque photo
- Photos de lieux connus : Wikimedia Commons, licence et auteur propres à chaque photo, souvent CC BY-SA : à respecter pour toute image diffusée
- IGN (BD ORTHO, BD TOPO, LiDAR HD) : Licence Ouverte Etalab 2.0
- Pays-Bas : AHN et BRP (CC0), photos PDOK, conditions à vérifier avant diffusion
- Suisse : © swisstopo ; Autriche : basemap.at, CC BY 4.0 ; Espagne : PNOA, CC BY 4.0 scne.es
- États-Unis : USGS 3DEP, USDA NAIP ; Japon : GSI, mention de la source obligatoire, conditions à vérifier avant diffusion
- Végétation et cultures : BD TOPO, BD Forêt, RPG et MNH LiDAR HD de l'IGN (Licence Ouverte Etalab 2.0) ; ailleurs OpenFreeMap, © OpenMapTiles, © les contributeurs d'OpenStreetMap (ODbL)
- Bâtiments du monde : OpenFreeMap, © OpenMapTiles, données © les contributeurs d'OpenStreetMap (ODbL)
- Sentinel-2 cloudless 2016, EOX : CC BY 4.0. Les millésimes 2018 et suivants sont en CC BY-NC-SA,
  donc sans usage commercial.
