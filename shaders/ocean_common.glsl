// HOULE, constantes communes
//
// La mer est la somme de trois océans carrés qui se répètent, de 1600, 173 et 23 m de côté : grandes vagues, vagues, clapot.
// Chacun est décrit par ses ondes (étape 1), changé en surface par une transformée de Fourier (étape 2), puis préparé pour
// l'affichage (étape 3). Tout est refait à chaque image.
const int OCEAN_N = 256;                // points par côté
const int OCEAN_CASCADES = 3;           // nombre d'océans
const float OCEAN_SIZE[3] = float[3](1600.0, 173.0, 23.0);   // côté (m), repris dans GlobeRenderer.cpp
