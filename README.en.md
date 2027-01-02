# Estreol Globe 3D

[Français](README.md) · **English**

A 3D globe built with C++17, Qt 6 and Vulkan 1.3, combining terrain and imagery in real time.

![Current Estreol Globe 3D view of Paris](docs/estreol-globe3d-current.png)

*Screenshot of the application's current rendered view over Paris, with 3D buildings, vegetation and map layers.*

## Build on Windows

Requirements:

- Visual Studio 2022 with the Desktop development with C++ workload (including CMake and Ninja)
- Qt 6.5 or later, 64-bit MSVC 2022 kit (LGPLv3 or commercial license), including Qt Quick and Qt Linguist (`lrelease`)
- Vulkan SDK 1.3 or later (https://vulkan.lunarg.com): headers and the `glslc` shader compiler
- CUDA Toolkit 12.8 or later for RTX 50 GPUs (optional)

From an “x64 Native Tools Command Prompt for VS 2022”, adjusting the Qt path:

```bat
set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --preset release
cmake --build --preset release
build\core_tests.exe
build\EstreolGlobe3D.exe
```

- GDAL 3 or later is optional. If found by CMake, it adds JPEG 2000, VRT, HGT and other projections. Its `proj.db` database must be available at runtime (set `PROJ_DATA`).
- `cmake --preset sans-cuda` builds without CUDA (in `build-cpu`).
- `cmake --preset release -DGF_STREAMLINE_DIR=C:/sdk/streamline` enables DLSS; see “DLSS”.
- `ctest --test-dir build` runs the tests. Rendering tests require a Vulkan 1.3-capable device but do not open a window.
- For other NVIDIA GPUs: `cmake --preset release -DCMAKE_CUDA_ARCHITECTURES=89` (RTX 40) or `86` (RTX 30).

## Controls

| Action | Effect |
|---|---|
| Left-drag | Move |
| Right-drag | Rotate the camera in place, up to the horizon and sky |
| Middle-drag | Orbit around the target |
| Wheel, + and - | Move forward or backward along the viewing direction |
| Ctrl+F | Search for a place |
| N / Space | North up / top-down view |
| P / D | Open or close the Light / Data panel |
| Ctrl+Q | Quit |
| F9 | Start or stop video capture |
| F5 | Recompile (if `glslc` is on PATH) and reload shaders from `shaders/` next to the executable |

## Settings panels

The left bar opens one translucent panel at a time over the view; click its icon again, or the cross, to close it. Opacity is adjusted in *Settings*. Click a section title to
collapse it. The open panel is remembered.

- **Lighting**: drag the Sun around the dial (angle sets direction, distance from the center sets elevation), or use the sliders. Lighting is defined above the target. “Rotate with camera” measures direction from the top of the screen; “Real Sun” follows an adjustable UTC date and time.
- **Shading**: cast shadows (strength and softness), slopes, cavities and exposure.
- **Image quality**: one checkbox per effect, plus sharpening strength. All are enabled by default and remembered.
  - *Antialiasing*: reduces jagged edges.
  - *Contact shadows*: darkens wall bases, courtyards and narrow streets; fades out at roughly 2–5 km.
  - *Aerial imagery on roofs*: uses the ground image when it is at least zoom level 15. Walls keep an approximate tint.
  - *Large monuments and bridges visible from afar*: the Eiffel Tower, Golden Gate, 13 other open structures and 15 UNESCO World Heritage sites (Taj Mahal, Sydney Opera House, Stonehenge, Angkor Wat, Borobudur...) are built from their published dimensions, with some parts estimated, with see-through lattices and matching shadows. Positions and bearings can be corrected in `data/monuments.json`; several bearings are estimates.
  - *Street photos on buildings*: see “Street photos”.
  - *Sharpening*: enhances existing detail across the image.
- **Vegetation**: wind strength, proportion of trees drawn, and grass and crop draw distances.
- **Graphics engine**, in the *Quality* panel: render scale and DLSS; see below.
- **Video capture**: output folder, format and frame rate. The folder and options are remembered.

## Graphics engine: Vulkan

Native Vulkan 1.3 rendering, with no translation layer; OpenGL is no longer used. A recent NVIDIA, AMD or Intel driver is required. Without Vulkan 1.3, a message is shown and the 3D view remains blank.

- The view is a native window placed inside the QML window. QML cannot draw over it, so the bars and panels are small translucent windows that follow it (`Overlay.qml`).
- On Linux, the app is designed for X11 (`QT_QPA_PLATFORM=xcb`); Wayland prevents these windows from being positioned.
- Set `GF_VULKAN_CONTROLE=1` to enable the Khronos validation layer supplied with the SDK. Messages go to stderr.

### Render scale

| Setting | Effect |
|---|---|
| Automatic | DLAA if DLSS is available; otherwise “No temporal accumulation” |
| No temporal accumulation | Each frame is independent; edges are smoothed afterward |
| Native, Quality, Balanced, Performance | Render at 100%, 67%, 58% or 50% of the output size, then upscale with temporal accumulation |

Upscaling uses DLSS when available; otherwise `temporal.frag` works on any GPU.

### DLSS

1. Download the NVIDIA Streamline SDK (https://github.com/NVIDIA-RTX/Streamline, released versions) and accept its license.
2. Build with `-DGF_STREAMLINE_DIR=<folder>`. Libraries are copied to `streamline/` next to the executable.
3. The Quality panel, under “Graphics engine”, shows the actual status. Without the SDK, the application works without DLSS.

**DLSS 5 / DLSS-NR neural rendering.** Streamline neural rendering is optional and requires an SDK distribution that provides `sl_dlss_nr.h`, the `sl.dlss_nr` plugin and its runtime components. Build with `-DGF_STREAMLINE_DIR=<folder>`; if the header or plugin is missing, DLSS Super Resolution remains available and the DLSS-NR checkbox stays disabled. The renderer supplies color, depth and motion vectors, then applies neural rendering after upscaling to window resolution.

Neural rendering can alter or invent lighting and detail. Do not use it to interpret imagery or make measurements.

### Advanced rendering (NVIDIA RTX)

*Settings* panel, "Advanced rendering (NVIDIA RTX)" card. All three options are on by default and saved (`rayons`, `textures_ia`, `phares`).

- **Ray-traced lighting**: exact sun shadows, light bounced by walls and ground, off-screen reflections of buildings. Needs `VK_KHR_ray_query` and `VK_KHR_acceleration_structure` (GeForce RTX, and equivalent AMD or Intel cards).
  Otherwise the option is greyed out and shadow maps are used as before. Set `GF_RAYONS=0` to forbid it. Trees and lattices are not in the ray scene: they keep their shadow maps.
- **Neural photo refinement**: when closer than the aerial photo's resolution, a small network (`shaders/finetexture.glsl`) straightens edges. On captures it never saw: 33.6 dB, against 32.4 dB (linear) and 32.9 dB (bicubic).
  A visible but modest gain; it adds no information, so do not measure on it. Retrain with `tools/train_fine_texture.py`.
- **Lighthouse beams**: see below.

Inspired by RTX Kit, but **no NVIDIA library is added**: only standard Vulkan extensions and plain GLSL. DLSS remains a separate option.

**Great Wall.** The Mutianyu section is built over 2,250 m with 23 towers and follows the terrain. Both ends and the length come from public sources; **the path in between is estimated**. To align it, add
`"trace": [[lat, lon], …]` to its entry in `data/monuments.json`.

**Harbours and lighthouses** (`src/data/HarbourModels.cpp`). Mapped piers become timber decks on piles; quays and jetties become stone walls with fenders. BD TOPO names were written from memory: to be checked. 32 famous lighthouses, plus any OSM
`man_made=lighthouse` when Overpass answers, light up after sunset with a rotating beam (eight at most). Rhythms, some heights and shapes are from memory. **Not for navigation.**

These features were tried on a software Vulkan driver only, not yet on an NVIDIA card; speed is unmeasured.

## Data panel

Opens from the first icon in the left bar. Click a layer name for its details, transparency and order.

- **Automatic best resolution** (enabled by default): at each location, the finest ground image among checked layers takes precedence regardless of list order. Other images are downloaded only to fill gaps, when the preferred layer is unavailable there, or while it is still loading. Maps, water and lights remain above imagery in their chosen order. The status bar reports the image shown at the target and its actual resolution. When disabled, only list order matters.
- **Checkbox**: show or hide a layer. Hidden layers are not downloaded.
- **Order**: drag a row or use Move up and Move down. The first row is drawn last, on top.
- **Opacity**: select a row and set the slider from 0 to 100%.
- **⚠ Server unreachable**: shown after four consecutive failures.

Elevation layers have their own checkboxes, with only one active at a time; if its server fails, another layer replaces it. Stars and atmosphere each have a checkbox. Panel settings are not yet preserved between launches; catalog defaults are used.

### 3D buildings, vegetation and fine terrain

These layers are useful only nearby: they are neither downloaded nor displayed beyond their activation zoom, shown under their names. Distances are approximate for a 900-pixel-high view.

| Layer | Activates at | Default |
|---|---|---|
| IGN aerial imagery (France) | About 20 km (zoom 13) | On |
| IGN 3D buildings, BD TOPO (France) | About 5 km (zoom 15) | On |
| OpenStreetMap 3D buildings, through OpenFreeMap (worldwide) | About 5 km (zoom 15) | On |
| IGN vegetation: BD TOPO, BD Forêt and LiDAR HD heights (France) | About 5 km (zoom 15) | On |
| OpenStreetMap vegetation, through OpenFreeMap (worldwide) | About 5 km (zoom 15) | On |
| Fine LiDAR HD bare-earth terrain (France) | About 5 km (zoom 15) | On |
| LiDAR HD surface model with trees and roofs (France) | About 5 km (zoom 15) | Off |

**United States, Japan and Europe.** All these layers are on by default, except the Dutch surface model:

| Country/region | Close-up imagery | Fine terrain | Vegetation and crops |
|---|---|---|---|
| United States (excluding Alaska and Hawaii) | NAIP, 60 cm | 3DEP bare earth | NAIP color and infrared imagery |
| Japan | GSI | GSI at 5 m, then 1 m where available | GSI imagery |
| Netherlands | PDOK | AHN at 50 cm, bare earth and surface | AHN LiDAR, imagery, infrared, declared parcels (BRP); actual roofs derived from LiDAR |
| Switzerland, Austria, Spain | swisstopo, basemap.at, PNOA | Global terrain | Imagery |

- The land-cover map (woods, fields, buildings) comes from OpenStreetMap. Outside France and the Netherlands, tree height is inferred from width.
- **Service URLs and settings were taken from official sources but were never tested online during development.** Failed layers are marked, and the worldwide layer takes over.
- Japanese elevation encoding (`gsiHeights`) was written from memory and should be checked against a known elevation.
- England's LiDAR uses a projection the engine does not request online, so it is not included. The US crop registry (CDL) is also omitted because access has not been verified.

- **Actual roofs** (France): IGN LiDAR HD provides each roof shape. Noisy point clouds are smoothed into clean roof planes; planes are found, aligned with walls, then split along ridges and setbacks. Gables extend to the roof, domes and vaults get curved surfaces, and chimneys and branches are discarded (`src/data/LidarRoof.cpp`).
- Without LiDAR or a street photo, or when trees hide a roof, a building remains a simple flat-roofed volume. Wall appearance is described under “Facades”. Missing height is estimated from floors (3 m each), or defaults to 5 m.
- OpenStreetMap is used only where IGN has no building data, in tiles of roughly 800 m.
- At close range, the tile under the camera target can also be queried through Overpass. If it contains a named landmark, georeferenced OSM `building:part` outlines with explicit heights or floor counts refine its volume. Otherwise the base mesh remains; landmark roof shapes are read from OSM or inferred from the architecture. Open plans and scans without verified georeferencing and a usable 3D format are not imported.
- In the surface model, mapped buildings are replaced by their volumes; see “Vegetation”.
- Fine terrain is blended into online global terrain. Where LiDAR HD is unavailable, global terrain remains.

### Facades

![Before and after, on an invented street](docs/facades-avant-apres.jpg)

*Images rendered by the engine on invented buildings. Other regions: `docs/facades-regions.jpg`.*

Each wall uses the best available source:

1. **Real photo**, within 900 m, when the wall is clearly visible. Street imagery comes from Panoramax. For well-known places, Wikimedia Commons searches a wider area and uses structured camera viewpoint and direction metadata when available; rooflines are still matched to the map before rectifying a facade. Uncertain matches are rejected. A photographed building's color is extended to its other walls.
2. **Relief texture**, everywhere else: 32 families, 14 of them for landmarks (with matching roof shapes: eaves, domes, spires, mansards, pyramids, roofless ruins): Imperial, classical palace, ruin, pyramid, Khmer, basilica and Tuscan marble cathedral with full domes, Gothic, Roman arcades, pagoda, classical colonnade, Persian and Ottoman arches, fortress, iron lattice; chosen from OSM tags, then from a built-in list of famous sites written from memory, to be verified (dressed stone with balconies, brick, half-timbering, shuttered render, concrete, glass, cladding, religious buildings, wooden shingles, Japanese houses, and more). Selection uses use, materials and BD TOPO construction date in France, OpenStreetMap color, then region, footprint and height (`src/core/Facades.cpp`). Window bays and floors fit each wall; a shared wall has no windows.

**Supersampling and smoothing.** Textures are painted at 768 pixels square, their relief is smoothed, then they are reduced to 256. Photos are rectified at 4–16 samples per pixel and denoised without blurring edges. On screen, each facade pixel averages four samples, with view rays and shadows passing through the relief: recessed windows, shutters, balconies and cornices have real depth without shimmering. Windows reflect the sky; some are lit at night.

- **A texture is a plausible appearance, not the real facade.** Regional rules are based on general knowledge.
- BD TOPO materials are interpreted using land-registry codes (1 stone, 3 concrete, 4 brick, etc.). Attribute names and usage values were written from memory and should be checked against the served edition.
- Commons photos must have an open license and at least an approximate focal length and azimuth, so many are unusable. Commons does not blur passers-by: the bottom 2.4 m of walls is never used. Each photo's author, title and license appear in the credits.
- Relief is encoded in the texture; the building silhouette stays flat. Disable this option in the Image quality panel if rendering slows down.

### Vegetation

![Six landscapes and their tree species](docs/vegetation.jpg)

*Images rendered by the engine on test terrain and parcels at the indicated coordinates; they are not real depictions of those locations.*

Volumetric trees grow where the map shows a wood, hedge, heath, orchard or vineyard, and wherever the detection below finds individual trees. Species depend on location, using the most precise available evidence:

1. **Recorded species** (France): IGN BD Forêt gives the dominant species in forest stands (beech, maritime pine, Douglas fir, etc.). About 7% companion trees are added.
2. **Vegetation type**: deciduous, coniferous, mixed, hedge, orchard, etc.
3. **Region and elevation**: 17 world regions and 52 species. Examples include maritime pine in the Landes, beech, fir and spruce in the Vosges, larch and mountain pine at high elevations, Aleppo pine and scrub in Provence, and umbrella acacia in savanna.

**Detection** (where fine imagery or LiDAR is available). Four signals vote for each point, sampled about every 80 cm (`src/data/Greenery.cpp`):

- color: infrared imagery (France, Netherlands, United States), where leaves stand out, and natural-color imagery;
- height above ground from LiDAR (France, Netherlands);
- shape: foliage is irregular, while roofs have planar faces;
- map features: woods and buildings.

A missing signal does not vote. Without any height data, trees are detected from imagery alone: darker, coarser green patches than a meadow, excluding shadows. Each tree is then delineated and planted at its actual position with height, width and the color measured from the image. Infrared also helps distinguish deciduous trees from conifers. Street trees, garden trees and groves missing from the map can therefore appear.

**Replacing source data.** Where a tree is detected, it replaces the raw source:

- in aerial imagery, its flat image gives way to an understory in the neighboring ground color; farther away, the photo gradually returns as rendered trees thin out;
- in the LiDAR surface model, its canopy bump is lowered to the ground. Mapped buildings are likewise replaced by their volumes. Unrendered objects (an unmapped hangar, bridge or pylon) remain in the elevation data.

Disabling vegetation or buildings restores the original data.

![Before and after, on an invented neighborhood](docs/detection-avant-apres.jpg)

On this invented neighborhood (`vegetation_tests`), outside woods, 98% of trees are detected and more than 99% of planted trees are real. On a harder variant (trees against walls, tile edges, overlapping crowns and areas without LiDAR), recall is 91% and precision 99%; using imagery alone, 89% and 88%. Real-world results will be lower: imagery and LiDAR dates differ, trees may be leafless and crowns may overlap.

**Heights.** Where IGN LiDAR HD height models are available, each tree uses its measured height, and clearings remain empty; isolated trees in cities or along paths are placed individually. Elsewhere, height is a typical value for the species.

**Motion.** Trunks bend in gusts crossing a forest, branches sway and leaves flutter. Wind strength is set in the *Vegetation* panel; direction is set in the *Water* panel. At zero, the image is no longer continuously recomputed.

The status bar names the tree species under the cursor.

**Limitations**

- Without LiDAR measurements, tree positions within a wood are generated pseudo-randomly but remain stable; they are not a survey.
- With imagery alone, a low hedge or dark shrub can be mistaken for a tree, and height is only estimated. Without fine imagery, only the map is used.
- An 800 m tile needs about 4 MB of height data and two 1024-pixel images, cached on disk.
- Regions, elevation bands and species proportions are simplified rules (`src/core/Flora.cpp`); a forester should validate them before technical use.
- Seasons are not represented: trees always have summer foliage.
- At a distance, only some trees are drawn. Above 110,000 trees in view, density decreases automatically.
- In the surface model, if bare-earth terrain or detection is missing, its trees remain and volumes are hidden.
- Shapes and foliage are calculated at startup; no model or image assets need to be installed.

### Grass and crops

![Before and after, on invented fields](docs/champs-avant-apres.jpg)

*Images rendered by the engine on test parcels. Other crops: `docs/cultures.jpg`.*

Nearby, grass and crops are drawn in 3D and move in the wind. A tile is divided into parcels (`src/data/Fields.cpp`), then each parcel is assigned a crop using the strongest evidence:

1. **Declared parcel**: the graphical parcel registry (France) or BRP (Netherlands).
2. **Estimate** (`src/core/Crops.cpp`): parcel color rules out implausible crops, then region determines the likely choice. Bright yellow suggests rapeseed; purple in Provence suggests lavender; dark green in the Midwest suggests maize or soy; in Japan, rice. A rice paddy is estimated only where the map shows a field (`farmland`) inside a rice-growing basin (`riceGrows`); these basins are rough outlines and should be checked against a rice map.

Color comes from imagery. Bare soil stays bare, harvested fields become stubble, and a crop flowers only when the image shows it. The status bar reports the crop under the cursor as “declared” or “estimated”. Draw distance is set in the *Vegetation* panel; beyond it, imagery is sufficient.

- **An estimated crop is a hypothesis, not a survey.** Rules are based on general knowledge and should be checked by an agronomist before technical use.
- Crop-code mappings (French and Dutch) were written from memory and should be checked against the data edition's code lists.
- Imagery and parcel declarations may be from different years.
- Without fine imagery, crop choice is based only on region, and its color may differ from the ground image.

### Street photos

Within 900 m, Estreol Globe 3D searches for open photos near the target on **Panoramax** (https://panoramax.fr) and **Wikimedia Commons** (facades only; see “Facades”), without an API key, and uses them to improve buildings. Commons searches up to 500 m around the current cell and prioritizes photos with structured camera-position and direction data:

- **Height**: the roof edge is found against the sky. Its angle and the distance to the wall give the building height.
- **Shape**: a triangular profile on a narrow wall indicates a gabled roof and its ridge height.
- **Texture**: the best-positioned photo is rectified and placed on the wall.

![Before and after, on an invented street](docs/photos-de-rue-avant-apres.jpg)

Reliability:

- Each photo's position and orientation are adjusted by comparing roof outlines with building corners on the map. A photo that does not match clearly supplies no facade and has less influence on height.
- Height is a weighted average based on uncertainty, including mapped height. Excessively distant evidence is discarded.
- The method was checked on invented streets (`street_tests`): average error falls from 10–16 m to under 0.5 m for an unknown height. **Errors will be larger on real photos**: trees, slopes, cars and distorted lenses are not simulated. Do not use this as a measurement.

Privacy and licensing: coordinates for an area of about 200 m are sent to the service. Panoramax blurs faces and license plates before publishing. Only open licenses are accepted (Etalab, CC BY, CC BY-SA, CC0, public domain); every used author is credited in the expanded Journal. CC BY-SA requires derived images to use the same license. Street-photo lookup can be disabled in Tools → Image quality.

### Mapping from `worldwind.layers.xml`

`data/worldwind.json`, loaded by default, is based on the NASA WorldWind Java layer list. Blue Marble (NASA GIBS), Sentinel-2 and Terrain Tiles are enabled by default. Layers served by NASA's WorldWind servers remain available but are unchecked: their shutdown was announced in 2019 and their availability is not guaranteed.

| WorldWind | Estreol Globe 3D |
|---|---|
| Stars, SkyGradient | Stars and atmosphere computed by shaders |
| BMNGOneImage, BMNGWMSLayer2 | NASA GIBS Blue Marble; original version on the WorldWind WMS server |
| LandsatI3WMSLayer2 | i-cubed Landsat, WorldWind WMS server |
| USGSNAIPPlusLayer | Current official USGS Imagery Only service |
| BingImagery | Replaced by Sentinel-2: Bing requires a key and Microsoft agreement |
| USGSTNMTopo, USGSTNMTopoLarge, USGSTopo 250K / 100K / 24K | USGS Topo, one multi-scale layer |
| CountryBoundariesLayer | NASA GIBS Reference Features (borders and roads) |
| OpenStreetMap | Official OpenStreetMap server; its usage policy applies |
| EarthAtNightLayer | NASA GIBS City Lights 2012, visible on the dark side |
| NASAWFSPlaceNameLayer, WorldMap, Scalebar, Compass | Not included: place names, overview map, scale bar and compass |

### Downloads

The translucent Journal, collapsed by default at the bottom of the view, shows transfer progress. Expanding it shows download details, errors and attributions for visible sources; its opacity is adjusted with the Journal slider. At most six requests run per server; one failed server does not block others. HTTPS requires Qt's “tls” plugin, deployed by `windeployqt`.

### Google Earth

Not integrated. Google's satellite imagery and 3D are available only through the Map Tiles API, with a key, and Google blocks accounts billed in the European Economic Area (since July 8, 2025). Offline caching is also prohibited. A free alternative for France is “IGN aerial imagery”.

### Layer count

Up to 100 imagery layers can be displayed together. Tiles use at most 24 array textures, or about 1.1 GB of graphics memory. Above 12 visible layers, layers hidden by an opaque image are not downloaded, and resolution decreases if the remaining layers do not fit in the cache.

### Place search

The field at the top accepts a place name, address, GPS coordinates (decimal degrees or degrees/minutes/seconds), or a Google Maps link containing coordinates. Names are sent to Nominatim, the OpenStreetMap service: at most one request per second, with no search-as-you-type. Do not enter confidential information.

Google search results cannot be displayed here because its terms prohibit it outside a Google map. The “Google Maps” button therefore opens the search in a browser; copied coordinates can be pasted into the search field.

### Water

The “Seas and oceans” layer (`"type": "water"`) is drawn at elevation 0 wherever local terrain is below sea level. Like other layers, it has a checkbox, order and opacity in the Data panel. Waves, wind, foam and clarity are controlled in Tools → Water.

- Swell: Pierson–Moskowitz spectrum and GPU Fourier transform, with three 256 × 256 patterns per frame.
- Sky and Sun reflections depend on roughness; absorption depends on depth; foam depends on wind.
- “Same appearance at every zoom”: above 1200 m altitude, waves grow with altitude to keep the same apparent screen size. Their size is no longer physically accurate. Disable this for real wave size, which is invisible from far away.
- The surface remains geometrically flat: waves are computed per pixel and do not ripple the horizon.
- Land below sea level (polders, the Dead Sea) is also covered.

### Language

The interface is available in English (default), French and Spanish. Choose it in the *Settings* panel; the change is immediate and saved as `interface/langue`.

Source strings are in French; translations are in `translations/estreol_en.ts` and `estreol_es.ts` (Qt Linguist). After changing a string, run
`cmake --build <folder> --target update_translations`, complete the new entries in Qt Linguist, then rebuild.

QML files and translations are embedded in the executable through `estreol.qrc`. Add a new QML file there and in `src/qml/qmldir`; CMake reports any omission.
Each build compiles the `.ts` files into `.qm` files in `translations/`, the only format Qt reads; do not edit or commit them.

### Saved configuration

On exit, `EstreolGlobe3D.ini` is written next to the executable. It stores layer order, checkboxes and opacity, terrain, rendering, lighting and water settings, view, added local files, catalog, window and panels. It is read at startup and takes precedence over `worldwind.xml`. If that folder is read-only, the file goes to the user's configuration folder. Existing `GlobeFusion.ini` files are migrated automatically. `--reset` deletes it; `--catalog` ignores saved layer state. The file contains local paths; check it before sharing.

### Settings read from `worldwind.xml`

`data/worldwind.xml` is read at startup (or use `--worldwind file`).

| Property | Effect |
|---|---|
| InitialLatitude, InitialLongitude, InitialAltitude | Initial view; without longitude, it is derived from the time zone |
| VerticalExaggeration | Terrain exaggeration |
| URLReadTimeout | Network timeout, at least 20 s |
| UrlProxyHost, UrlProxyPort | HTTP proxy |
| LayerList | Informational: layers come from `worldwind.json` |
| EarthElevationModelConfigFile | Informational: `EarthElevationModelAsBil16.xml` is obsolete and replaced |

Java class names and cache or queue sizes are ignored.

Useful catalog fields: `visible`, `bounds` (west, south, east, north in degrees), `blackIsTransparent`, and `{bbox}` in a WMS URL using EPSG:3857 (WMS 1.3.0, easting then northing).

## Video capture

Only the 3D image is recorded, without panels or menus, at the view size used when recording starts.

| Format | Requirement | Note |
|---|---|---|
| AVI Motion-JPEG | None | Large files; a new file starts around every 1.9 GB |
| MP4 H.264 | `ffmpeg` on PATH | CPU encoding |
| MP4 H.264, NVIDIA GPU | `ffmpeg` built with NVENC | Offloads encoding from the CPU |

Recording follows the clock: when rendering slows down, a frame lasts longer instead of causing a timing jump. Recording stops when less than 500 MB remains on disk.

## Architecture

| Folder | Role | Depends on |
|---|---|---|
| `src/core` | WGS84, Mercator tiles, camera, quadtree, Sun | Qt Core |
| `src/data` | Local-file reading, projections, multi-resolution mosaics; vector tiles for buildings and vegetation, planting and street-photo analysis | Qt Core, GDAL (optional) |
| `src/compute` | Terrain blending, slopes, sky view, in C and CUDA | Qt Core, CUDA (optional) |
| `src/capture` | AVI file writing | Qt Core |
| `src/render` | Engine: `Vk` (Vulkan base), `Upscaler` (DLSS), `GlobeRenderer` (rendering) | Qt Core, Vulkan, Streamline (optional) |
| `src/app` | 3D view, networking, decoding and settings; `Backend` exposes them to the interface | Qt Gui, Network, Qml |
| `src/qml` | Interface: window, panels and controls | Qt Quick, `Backend` |
| `shaders` | Blending, lighting, swell, water and atmosphere | |

Processing pipeline: download (Qt) → decode (thread pool) → terrain (CUDA or C) → GPU textures → per-pixel blending in `terrain.frag` → atmosphere, tone mapping and motion vectors in `composite.frag` → DLSS or `temporal.frag`, otherwise smoothing in `smooth.frag` → sharpening in `sharpen.frag` → display.

`common.glsl`, `terrain_draw.glsl` and `building_draw.glsl` describe the data sent to shaders, in the same order as the structures in `GlobeRenderer.h`; update both together.

Every shader starts with a header describing its role, inputs, output and approach.

`relief_kernel.h` is compiled by both C and CUDA, keeping one formula to maintain; `core_tests` compares both results.

### Conventions

C++ uses Qt for containers, strings, files, threads, locks and shared pointers. The remaining `std` uses are:

- `std::move`, `std::as_const` (language features), and `std::function`, which Qt uses in its own API;
- `std::sort`, `std::nth_element`, etc.; Qt removed its algorithms in favor of these;
- floating-point `sinh`, `atanh`, `remainder`, `floor`, etc., which are absent from QtMath, and `memcpy`.

`relief_cpu.c`, `relief_kernel.h` and `relief_cuda.cu` stay independent of Qt and are built by the C compiler and nvcc.

### Code documentation

All C, C++ and CUDA files use Doxygen comments. Run `doxygen` from the root, then open `docs/doxygen/html/index.html`. The header describes each function's purpose; the block above its definition also explains how it works (`@details`).

The QML interface is documented the same way: one block per file, property, signal and function. Doxygen does not read QML, so the
`tools/qml_doxygen.py` filter presents it as C++ classes. It needs Python 3 on PATH, with no extra module.

## Add a data source

Edit `data/worldwind.json` or open another catalog from the Data panel. XYZ or WMTS REST tiles in EPSG:3857 (Web Mercator).

| Field | Values |
|---|---|
| `type` | `imagery` (up to 100), `elevation` (up to 20, one visible at a time), `detail` (fine terrain), `buildings`, `vegetation` or `water` |
| `url` | With `{z}`, `{x}`, `{y}`, or `{bbox}` (WMS), or `{west}`, `{south}`, `{east}`, `{north}` (WCS), in EPSG:3857 metres |
| `encoding` | Elevation: `terrarium`, `terrain-rgb` or `bil16` (raw elevations, WorldWind servers) |
| `blend` | `normal`, `multiply`, `screen`, `night` |
| `minLevel`, `maxLevel` | Served zoom levels |
| `photo` | Ground imagery, eligible for automatic best-resolution selection |
| `resolution` | Actual pixel size in metres, if the server upscales images at its highest levels |
| `heightMin`, `heightMax` | Show the layer only within this altitude range (m) |
| `whiteIsTransparent` | Makes pure white connected to a tile edge transparent (outside-area fill) |
| `surface` | `detail`: true if the terrain includes buildings and vegetation |
| `vectorLayer`, `natureField`, `detailField`, `buildingLayer` | `vegetation`: area layer, primary and secondary attributes, and buildings to avoid |
| `heightFormat` | Height format for the layer: `raw32` (default, headerless 32-bit floats), `tiff` or `gsi-png` (Japan) |
| `canopyUrl` | Optional for `vegetation`: measured heights, 1024 × 1024 `raw32`, or any-size `tiff` |
| `canopyGroundUrl` | Optional for `vegetation`: ground elevations when `canopyUrl` contains surface elevations |
| `cropsUrl` | Optional for `vegetation`: crop parcels as GeoJSON (EPSG:3857), with `code_cultu` and `code_group`, or `gewas` |
| `colorZoom` | `vegetation`: 1–3 if `colorUrl` serves `{z}/{x}/{y}` tiles; tiles from this many finer levels are assembled |
| `lidarSurface` | `buildings`: true if `lidarUrl` contains surface elevations; subtract `groundUrl` |
| `infraredUrl`, `colorUrl` | Optional for `vegetation`: infrared (near-infrared, red, green) and color imagery, with `{bbox}` |
| `lidarUrl`, `groundUrl` | Optional for `buildings`: above-ground heights (1024 × 1024) and ground elevations (256 × 256), with `{bbox}`; `groundUrl` also serves surface `detail` |
| `usageField`, `natureField`, `wallField`, `roofField`, `yearField`, `colorField` | Optional for `buildings`: use, type, material codes, date and color `#rrggbb` for facade appearance |
| `standsUrl` | Optional for `vegetation`: forest stands as GeoJSON (EPSG:3857), with an `essence` or `tfv` attribute |
| `tileJson` | `buildings`, `vegetation`: document providing tile URLs instead of `url` |
| `tileLevel` | `buildings`, `vegetation`: downloaded tile level, 13–15 |
| `vectorLayer`, `heightField`, `minHeightField`, `floorsField`, `hiddenField` | `buildings`: vector tile (MVT) layer and attributes |
| `landmarkSearch` | `buildings`: enable a one-off Overpass search for detailed OSM parts near the camera target (requires internet) |

A `detail` layer serves 256 × 256 tiles using `heightFormat`.

## Local data

Use File → “Add local imagery” or “Add local elevation” (multiple files at once), or add files permanently to a catalog; see `data/exemple-local.json`.

- **Multi-resolution**: files at the same resolution form a seamless mosaic; different resolutions overlap, with the finest on top and a feathered edge.
- **Built-in reader**: GeoTIFF and BigTIFF (uncompressed, LZW, Deflate; 8–64 bits; tiled or striped; internal overviews) and ASC grids. Projections: lat/lon, Web Mercator, UTM (WGS84 and ETRS89), Lambert-93, CC42–CC50.
- **16-bit imagery**: contrast is automatically stretched between the 2nd and 98th percentiles.

| Field | Role |
|---|---|
| `files` | Files, folders or patterns, relative to the catalog |
| `epsg` | Projection, if the file does not declare it (ASC files) |
| `nodata` | No-data value, if undeclared |
| `feather` | Feather width in file pixels (32 for elevation, 8 for imagery) |
| `heightOffset` | Added to elevations in metres, e.g. to convert ellipsoidal height to altitude |

For large orthophotos, build overviews (`gdaladdo -r average file.tif 2 4 8 16`); otherwise the first display reads the whole file. `gf_rasterinfo file.tif` reports what the reader can interpret.

## Known limitations

- TIFF files compressed with JPEG, ZSTD or LERC: use GDAL or convert them.
- At most 7 local terrain resolutions can overlap per tile; only one global terrain source.
- WGS84, ETRS89 and RGF93 are treated as identical: suitable for display, not topographic measurement.
- No automatic conversion between vertical datums (ellipsoid, NGF, EGM); see `heightOffset`.
- Files crossing the antimeridian (180°) are not supported.
- CUDA transfers use system memory; direct texture sharing is not implemented yet.
- Land below sea level is displayed at elevation 0.
- Sky view is computed tile by tile; slight seams can occur in steep terrain.
- Cast shadows use three cascades around the target and fade out beyond 800 km.
- Multiple scattering in the atmosphere is approximate.
- Video capture has no audio.
- Buildings: roof overhangs, dormers under 5 m² and chimneys are not modelled; facades are real only when a photo is available and otherwise plausible. A large building split across tiles can show a slight offset.
- Roof imagery is not always vertical; tall buildings may be offset by a few metres and show part of a street or facade.
- Buildings appear and disappear by tile, without fading.
- Vegetation: rows in vineyards or orchards split at tile edges may shift; bark and foliage are rendered, not photographed.

## Licenses

Code: MIT (to be confirmed by the project owner). Data retain their own licenses; required credits are listed in the expanded Journal:

- WorldWind terrain (SRTM30, ASTER GDEM v2, USGS NED): NASA WMS service; check terms before distribution
- Terrain Tiles: https://github.com/tilezen/joerd/blob/master/docs/attribution.md
- NASA GIBS: https://www.earthdata.nasa.gov/gibs
- NVIDIA Streamline and DLSS, not distributed with Estreol Globe 3D: NVIDIA licenses apply; read them before distribution
- Street photos: Panoramax; license and author vary by photo
- Photos of well-known places: Wikimedia Commons; license and author vary by photo, often CC BY-SA; comply when redistributing images
- IGN (BD ORTHO, BD TOPO, LiDAR HD): Licence Ouverte Etalab 2.0
- Netherlands: AHN and BRP (CC0), PDOK imagery; check terms before distribution
- Switzerland: © swisstopo; Austria: basemap.at, CC BY 4.0; Spain: PNOA, CC BY 4.0 scne.es
- United States: USGS 3DEP, USDA NAIP; Japan: GSI, source attribution required; check terms before distribution
- Vegetation and crops: IGN BD TOPO, BD Forêt, RPG and MNH LiDAR HD (Licence Ouverte Etalab 2.0); elsewhere OpenFreeMap, © OpenMapTiles, © OpenStreetMap contributors (ODbL)
- Worldwide buildings: OpenFreeMap, © OpenMapTiles, data © OpenStreetMap contributors (ODbL)
- Sentinel-2 cloudless 2016, EOX: CC BY 4.0. Imagery from 2018 onward is CC BY-NC-SA and therefore non-commercial.
