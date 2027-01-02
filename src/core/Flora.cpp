/**
 * @file
 * @brief Table des essences et règles de répartition.
 */
#include "Flora.h"
#include "Geo.h"
#include <initializer_list>

namespace gf {
namespace {

using F = TreeForm;
using L = LeafKind;
/** @brief Essences, dans l'ordre de SpeciesId. Les couleurs sont des parts de lumière renvoyée, pas des couleurs d'écran. */
const Species kTable[kSpecies] = {
    {"Chêne pédonculé", "Quercus robur", F::Round, L::Lobed, 18, 30, 0.75f, 0.22f, {0.060f, 0.115f, 0.026f}, {0.16f, 0.13f, 0.10f}},
    {"Chêne pubescent", "Quercus pubescens", F::Round, L::Lobed, 8, 16, 0.80f, 0.20f, {0.075f, 0.115f, 0.034f}, {0.15f, 0.13f, 0.11f}},
    {"Chêne vert", "Quercus ilex", F::Round, L::Small, 6, 14, 0.90f, 0.14f, {0.042f, 0.066f, 0.026f}, {0.11f, 0.10f, 0.09f}},
    {"Hêtre", "Fagus sylvatica", F::Oval, L::Oval, 22, 34, 0.55f, 0.28f, {0.060f, 0.135f, 0.022f}, {0.30f, 0.29f, 0.27f}},
    {"Châtaignier", "Castanea sativa", F::Round, L::Oval, 15, 26, 0.70f, 0.18f, {0.074f, 0.140f, 0.026f}, {0.17f, 0.14f, 0.11f}},
    {"Charme", "Carpinus betulus", F::Oval, L::Oval, 12, 20, 0.62f, 0.16f, {0.066f, 0.130f, 0.028f}, {0.25f, 0.24f, 0.22f}},
    {"Frêne", "Fraxinus excelsior", F::Oval, L::Compound, 18, 30, 0.55f, 0.28f, {0.070f, 0.135f, 0.034f}, {0.24f, 0.22f, 0.19f}},
    {"Bouleau", "Betula pendula", F::Weeping, L::Small, 12, 22, 0.42f, 0.22f, {0.092f, 0.155f, 0.034f}, {0.62f, 0.60f, 0.56f}},
    {"Peuplier d'Italie", "Populus nigra 'Italica'", F::Column, L::Small, 18, 30, 0.16f, 0.06f, {0.070f, 0.130f, 0.030f}, {0.21f, 0.19f, 0.16f}},
    {"Platane", "Platanus × hispanica", F::Round, L::Lobed, 16, 28, 0.72f, 0.26f, {0.080f, 0.140f, 0.034f}, {0.42f, 0.40f, 0.31f}},
    {"Tilleul", "Tilia platyphyllos", F::Oval, L::Oval, 15, 26, 0.60f, 0.20f, {0.076f, 0.145f, 0.030f}, {0.19f, 0.17f, 0.15f}},
    {"Érable champêtre", "Acer campestre", F::Round, L::Lobed, 8, 15, 0.75f, 0.16f, {0.078f, 0.140f, 0.030f}, {0.21f, 0.18f, 0.15f}},
    {"Saule blanc", "Salix alba", F::Weeping, L::Small, 10, 20, 0.75f, 0.16f, {0.110f, 0.150f, 0.072f}, {0.19f, 0.17f, 0.14f}},
    {"Aulne glutineux", "Alnus glutinosa", F::Oval, L::Oval, 10, 20, 0.45f, 0.18f, {0.048f, 0.100f, 0.028f}, {0.12f, 0.11f, 0.10f}},
    {"Robinier", "Robinia pseudoacacia", F::Round, L::Compound, 12, 22, 0.55f, 0.30f, {0.086f, 0.150f, 0.044f}, {0.18f, 0.15f, 0.12f}},
    {"Pin sylvestre", "Pinus sylvestris", F::Tuft, L::LongNeedle, 15, 28, 0.42f, 0.48f, {0.062f, 0.105f, 0.059f}, {0.42f, 0.20f, 0.10f}},
    {"Pin maritime", "Pinus pinaster", F::Tuft, L::LongNeedle, 18, 30, 0.40f, 0.55f, {0.070f, 0.116f, 0.043f}, {0.21f, 0.12f, 0.09f}},
    {"Pin d'Alep", "Pinus halepensis", F::Tuft, L::LongNeedle, 8, 18, 0.65f, 0.32f, {0.100f, 0.146f, 0.049f}, {0.27f, 0.21f, 0.17f}},
    {"Pin parasol", "Pinus pinea", F::Umbrella, L::LongNeedle, 12, 22, 0.80f, 0.58f, {0.068f, 0.119f, 0.038f}, {0.31f, 0.18f, 0.11f}},
    {"Pin laricio", "Pinus nigra", F::Tuft, L::LongNeedle, 18, 34, 0.36f, 0.40f, {0.046f, 0.084f, 0.041f}, {0.26f, 0.23f, 0.20f}},
    {"Pin à crochets", "Pinus uncinata", F::Cone, L::LongNeedle, 6, 15, 0.45f, 0.14f, {0.049f, 0.089f, 0.041f}, {0.17f, 0.15f, 0.13f}},
    {"Sapin pectiné", "Abies alba", F::Cone, L::ShortNeedle, 25, 42, 0.27f, 0.14f, {0.030f, 0.060f, 0.034f}, {0.31f, 0.29f, 0.26f}},
    {"Épicéa", "Picea abies", F::Cone, L::ShortNeedle, 22, 40, 0.24f, 0.08f, {0.032f, 0.060f, 0.026f}, {0.21f, 0.15f, 0.11f}},
    {"Mélèze", "Larix decidua", F::Cone, L::ShortNeedle, 18, 34, 0.29f, 0.18f, {0.092f, 0.150f, 0.040f}, {0.24f, 0.18f, 0.14f}},
    {"Douglas", "Pseudotsuga menziesii", F::Cone, L::ShortNeedle, 28, 48, 0.24f, 0.16f, {0.036f, 0.076f, 0.036f}, {0.18f, 0.14f, 0.11f}},
    {"Cyprès", "Cupressus sempervirens", F::Column, L::Scale, 10, 20, 0.14f, 0.04f, {0.028f, 0.052f, 0.022f}, {0.20f, 0.17f, 0.14f}},
    {"Olivier", "Olea europaea", F::Round, L::Small, 3.5f, 7, 1.00f, 0.22f, {0.165f, 0.190f, 0.115f}, {0.24f, 0.22f, 0.19f}},
    {"Noisetier", "Corylus avellana", F::Bush, L::Oval, 3, 6, 0.95f, 0.02f, {0.074f, 0.135f, 0.030f}, {0.21f, 0.18f, 0.14f}},
    {"Ajonc", "Ulex europaeus", F::Bush, L::Scale, 1, 2.2f, 1.30f, 0.0f, {0.094f, 0.112f, 0.026f}, {0.18f, 0.15f, 0.12f}},
    {"Garrigue", "Quercus coccifera", F::Bush, L::Small, 1, 2.5f, 1.40f, 0.0f, {0.066f, 0.082f, 0.038f}, {0.18f, 0.15f, 0.12f}},
    {"Pommier", "Malus domestica", F::Round, L::Oval, 3, 5.5f, 0.95f, 0.26f, {0.070f, 0.130f, 0.032f}, {0.20f, 0.17f, 0.15f}},
    {"Vigne", "Vitis vinifera", F::Row, L::Vine, 1.4f, 1.9f, 3.00f, 0.25f, {0.080f, 0.145f, 0.030f}, {0.16f, 0.13f, 0.10f}},
    {"Palmier dattier", "Phoenix dactylifera", F::Palm, L::Frond, 9, 20, 0.45f, 0.80f, {0.076f, 0.112f, 0.048f}, {0.23f, 0.18f, 0.13f}},
    {"Cocotier", "Cocos nucifera", F::Palm, L::Frond, 12, 24, 0.40f, 0.84f, {0.082f, 0.138f, 0.036f}, {0.33f, 0.29f, 0.24f}},
    {"Acacia parasol", "Vachellia tortilis", F::Umbrella, L::Compound, 5, 12, 1.25f, 0.45f, {0.086f, 0.118f, 0.040f}, {0.19f, 0.15f, 0.12f}},
    {"Baobab", "Adansonia digitata", F::Umbrella, L::Compound, 12, 22, 0.80f, 0.55f, {0.074f, 0.120f, 0.036f}, {0.37f, 0.31f, 0.27f}},
    {"Eucalyptus", "Eucalyptus globulus", F::Tuft, L::Small, 20, 42, 0.38f, 0.42f, {0.082f, 0.112f, 0.066f}, {0.52f, 0.46f, 0.39f}},
    {"Arbre de forêt humide", "Ceiba pentandra", F::Round, L::Broad, 25, 45, 0.58f, 0.40f, {0.040f, 0.098f, 0.022f}, {0.32f, 0.30f, 0.26f}},
    {"Palétuvier", "Rhizophora mangle", F::Bush, L::Broad, 4, 10, 0.85f, 0.12f, {0.054f, 0.110f, 0.026f}, {0.22f, 0.18f, 0.15f}},
    {"Bananier", "Musa acuminata", F::Banana, L::Broad, 3, 5, 0.95f, 0.58f, {0.094f, 0.170f, 0.032f}, {0.20f, 0.23f, 0.12f}},
    {"Érable à sucre", "Acer saccharum", F::Oval, L::Lobed, 18, 32, 0.60f, 0.22f, {0.068f, 0.135f, 0.028f}, {0.22f, 0.20f, 0.18f}},
    {"Pin ponderosa", "Pinus ponderosa", F::Tuft, L::LongNeedle, 22, 42, 0.30f, 0.40f, {0.068f, 0.113f, 0.046f}, {0.40f, 0.23f, 0.13f}},
    {"Épinette noire", "Picea mariana", F::Cone, L::ShortNeedle, 6, 15, 0.18f, 0.06f, {0.030f, 0.050f, 0.028f}, {0.17f, 0.14f, 0.12f}},
    {"Séquoia sempervirent", "Sequoia sempervirens", F::Cone, L::ShortNeedle, 45, 90, 0.16f, 0.30f, {0.038f, 0.074f, 0.032f}, {0.33f, 0.16f, 0.10f}},
    {"Cèdre du Japon", "Cryptomeria japonica", F::Cone, L::ShortNeedle, 20, 40, 0.24f, 0.18f, {0.044f, 0.082f, 0.028f}, {0.32f, 0.19f, 0.13f}},
    {"Bambou", "Phyllostachys edulis", F::Column, L::Small, 9, 18, 0.22f, 0.30f, {0.110f, 0.175f, 0.044f}, {0.20f, 0.27f, 0.10f}},
    {"Teck", "Tectona grandis", F::Oval, L::Broad, 18, 32, 0.48f, 0.38f, {0.076f, 0.132f, 0.034f}, {0.29f, 0.25f, 0.20f}},
    {"Araucaria", "Araucaria araucana", F::Umbrella, L::Scale, 18, 36, 0.40f, 0.62f, {0.034f, 0.062f, 0.026f}, {0.24f, 0.22f, 0.20f}},
    {"Hêtre austral", "Nothofagus", F::Oval, L::Small, 16, 32, 0.50f, 0.28f, {0.046f, 0.094f, 0.026f}, {0.25f, 0.22f, 0.19f}},
    {"Filao", "Casuarina equisetifolia", F::Weeping, L::LongNeedle, 12, 24, 0.40f, 0.18f, {0.062f, 0.088f, 0.050f}, {0.22f, 0.18f, 0.15f}},
    {"Arbuste de désert", "Tamarix", F::Bush, L::Scale, 1, 3, 1.20f, 0.0f, {0.112f, 0.120f, 0.074f}, {0.24f, 0.20f, 0.16f}},
    {"Saule nain", "Salix herbacea", F::Bush, L::Small, 0.4f, 1.1f, 1.80f, 0.0f, {0.080f, 0.110f, 0.044f}, {0.18f, 0.15f, 0.12f}},
    // Herbes et cultures : largeur d'un carré rapportée à sa hauteur ; la seconde couleur est celle des épis, des fleurs ou des capsules.
    {"Pelouse", "Lolium perenne", F::Patch, L::Turf, 0.06f, 0.10f, 18.0f, 0, {0.070f, 0.135f, 0.026f}, {0.62f, 0.60f, 0.52f}},
    {"Prairie", "Poaceae", F::Patch, L::Grass, 0.22f, 0.45f, 6.0f, 0, {0.090f, 0.145f, 0.034f}, {0.60f, 0.47f, 0.05f}},
    {"Céréale", "Triticum aestivum", F::Patch, L::Ears, 0.65f, 0.95f, 2.8f, 0, {0.110f, 0.165f, 0.040f}, {0.40f, 0.29f, 0.12f}},
    {"Chaume", "Poaceae", F::Patch, L::Grass, 0.12f, 0.20f, 12.0f, 0, {0.330f, 0.260f, 0.130f}, {0.36f, 0.28f, 0.14f}},
    {"Maïs", "Zea mays", F::Furrows, L::Corn, 1.9f, 2.7f, 1.0f, 0, {0.056f, 0.120f, 0.022f}, {0.235f, 0.185f, 0.075f}},
    {"Colza en fleur", "Brassica napus", F::Patch, L::Blossom, 1.1f, 1.5f, 1.8f, 0, {0.085f, 0.140f, 0.036f}, {0.62f, 0.50f, 0.020f}},
    {"Tournesol", "Helianthus annuus", F::Furrows, L::Sunflower, 1.4f, 1.9f, 1.4f, 0, {0.066f, 0.120f, 0.028f}, {0.66f, 0.40f, 0.015f}},
    {"Riz", "Oryza sativa", F::Furrows, L::Rice, 0.60f, 0.95f, 3.0f, 0, {0.090f, 0.170f, 0.030f}, {0.36f, 0.29f, 0.09f}},
    {"Culture feuillue", "Beta vulgaris, Glycine max", F::Furrows, L::Broad, 0.40f, 0.70f, 4.2f, 0, {0.056f, 0.130f, 0.022f}, {0.20f, 0.18f, 0.06f}},
    {"Lavande", "Lavandula", F::Furrows, L::Spikes, 0.45f, 0.65f, 4.2f, 0, {0.120f, 0.150f, 0.090f}, {0.20f, 0.11f, 0.42f}},
    {"Coton", "Gossypium hirsutum", F::Furrows, L::Bolls, 0.70f, 1.1f, 2.6f, 0, {0.066f, 0.115f, 0.030f}, {0.70f, 0.68f, 0.62f}},
    {"Canne à sucre", "Saccharum officinarum", F::Furrows, L::Corn, 2.2f, 3.4f, 0.85f, 0, {0.086f, 0.155f, 0.032f}, {0.30f, 0.25f, 0.12f}},
    {"Céréale en herbe", "Triticum aestivum", F::Patch, L::Grass, 0.35f, 0.60f, 4.8f, 0, {0.085f, 0.165f, 0.032f}, {0.16f, 0.20f, 0.06f}},
    {"Riz en herbe", "Oryza sativa", F::Furrows, L::Paddy, 0.30f, 0.50f, 6.0f, 0, {0.085f, 0.180f, 0.030f}, {0.20f, 0.22f, 0.07f}}};

/** @brief Essence et sa fréquence. */
struct Share { int id; double weight; };
/** @brief Tire une essence dans une liste pondérée. */
int draw(std::initializer_list<Share> list, double r) {
    double total = 0;
    for (const Share& s : list) total += s.weight;
    r *= total;
    for (const Share& s : list) {
        if (r < s.weight) return s.id;
        r -= s.weight;
    }
    return (list.end() - 1)->id;
}

/** @brief Codes des essences reconnues ; les trois premiers ne donnent que le type de feuillage. */
enum Essence { Unknown, AnyBroadleaf, AnyNeedle, AnyMix, DeciduousOaks, EvergreenOaks, BeechOnly, ChestnutOnly, LocustOnly, PoplarOnly, MaritimeOnly, ScotsOnly, BlackOnly, AleppoOnly,
               MountainOnly, FirOrSpruce, LarchOnly, DouglasOnly, AnyPine };

/** @brief Feuillus d'une région, selon l'altitude. */
int broadleaf(FloraZone z, double alt, double r) {
    switch (z) {
        case FloraZone::Landes: return draw({{PedunculateOak, 6}, {DownyOak, 1}, {Alder, 2}, {Birch, 1}, {Chestnut, 1}}, r);
        case FloraZone::Atlantic:
            if (alt > 1300) return draw({{Beech, 6}, {Birch, 3}, {Willow, 1}}, r);
            if (alt > 700) return draw({{Beech, 7}, {PedunculateOak, 1}, {Chestnut, 1}, {Birch, 2}, {Ash, 1}}, r);
            return draw({{PedunculateOak, 6}, {Beech, 2}, {Chestnut, 2.5}, {Hornbeam, 2}, {Ash, 1.5}, {Birch, 1.2}, {FieldMaple, 0.7}, {Lime, 0.4}, {BlackLocust, 0.4}}, r);
        case FloraZone::Continental:
            if (alt > 1300) return draw({{Beech, 5}, {Birch, 3}, {Alder, 1}}, r);
            if (alt > 600) return draw({{Beech, 8}, {Ash, 1.5}, {FieldMaple, 1}, {Birch, 1}}, r);
            return draw({{PedunculateOak, 5}, {Beech, 4}, {Hornbeam, 4}, {Ash, 1.5}, {Lime, 1}, {FieldMaple, 1}, {Birch, 1}, {BlackLocust, 0.5}}, r);
        case FloraZone::Mediterranean:
            if (alt > 1000) return draw({{Beech, 6}, {DownyOak, 3}, {FieldMaple, 1}}, r);
            if (alt > 500) return draw({{DownyOak, 6}, {HolmOak, 3}, {Chestnut, 2}}, r);
            return draw({{HolmOak, 6}, {DownyOak, 4}, {Olive, 0.6}}, r);
        case FloraZone::Boreal: return draw({{Birch, 8}, {Alder, 1}, {Willow, 1}}, r);
        case FloraZone::AmericaEast: return draw({{SugarMaple, 5}, {PedunculateOak, 4}, {Beech, 2}, {Birch, 1.5}, {Ash, 1}}, r);
        case FloraZone::AmericaWest: return draw({{HolmOak, 4}, {Alder, 3}, {SugarMaple, 1}, {Birch, 2}}, r);
        case FloraZone::AmericaBoreal: return draw({{Birch, 8}, {Willow, 1}}, r);
        case FloraZone::DrySubtropics: return draw({{HolmOak, 3}, {Olive, 2}, {Eucalyptus, 1}}, r);
        case FloraZone::Savanna: return draw({{UmbrellaThorn, 9}, {Baobab, 0.6}}, r);
        case FloraZone::Rainforest: return alt > 1800 ? draw({{RainforestTree, 3}, {Alder, 2}}, r) : draw({{RainforestTree, 9}, {CoconutPalm, 0.6}}, r);
        case FloraZone::Monsoon: return alt > 1500 ? draw({{PedunculateOak, 4}, {Chestnut, 2}, {Birch, 1}}, r) : draw({{Teak, 5}, {RainforestTree, 3}, {Bamboo, 2}, {CoconutPalm, 0.6}}, r);
        case FloraZone::EastAsia: return draw({{PedunculateOak, 4}, {Beech, 3}, {FieldMaple, 2}, {Bamboo, 1.5}, {Birch, 1}}, r);
        case FloraZone::Australia: return draw({{Eucalyptus, 10}, {UmbrellaThorn, 1}, {Casuarina, 1}}, r);
        case FloraZone::SouthernTemperate: return draw({{SouthernBeech, 8}, {Willow, 0.5}}, r);
        case FloraZone::Mascarenes: return alt > 1100 ? draw({{RainforestTree, 5}, {UmbrellaThorn, 2}}, r) : draw({{RainforestTree, 6}, {Casuarina, 2}, {CoconutPalm, 1}, {BananaPlant, 0.6}}, r);
        case FloraZone::Desert: return draw({{DatePalm, 4}, {UmbrellaThorn, 3}, {DesertShrub, 3}}, r);
    }
    return PedunculateOak;
}

/** @brief Conifères d'une région, selon l'altitude. */
int needleleaf(FloraZone z, double lat, double alt, double r) {
    switch (z) {
        case FloraZone::Landes: return draw({{MaritimePine, 12}, {StonePine, 0.4}}, r);
        case FloraZone::Atlantic:
            if (alt > 1600) return draw({{MountainPine, 7}, {SilverFir, 2}}, r);
            if (alt > 800) return draw({{SilverFir, 5}, {Spruce, 3}, {Douglas, 2}, {ScotsPine, 1}}, r);
            return draw({{ScotsPine, 4}, {Douglas, 3}, {MaritimePine, 2}, {Spruce, 1.5}, {BlackPine, 1.5}}, r);
        case FloraZone::Continental:
            if (alt > treeLine(lat) - 500) return draw({{Larch, 5}, {MountainPine, 3}, {Spruce, 3}}, r);
            if (alt > 800) return draw({{Spruce, 6}, {SilverFir, 5}, {ScotsPine, 1}, {Larch, 0.6}}, r);
            return draw({{ScotsPine, 4}, {Spruce, 4}, {Douglas, 2}, {BlackPine, 1}}, r);
        case FloraZone::Mediterranean:
            if (alt > 1500) return draw({{Larch, 5}, {MountainPine, 4}, {ScotsPine, 2}}, r);
            if (alt > 700) return draw({{ScotsPine, 6}, {BlackPine, 4}, {SilverFir, 1}}, r);
            return draw({{AleppoPine, 8}, {StonePine, 1.6}, {MaritimePine, 1}, {Cypress, 0.8}}, r);
        case FloraZone::Boreal: return draw({{ScotsPine, 5}, {Spruce, 6}, {Larch, 1.5}}, r);
        case FloraZone::AmericaEast: return draw({{ScotsPine, 4}, {SilverFir, 2}, {Spruce, 2}}, r);
        case FloraZone::AmericaWest:
            if (alt < 900 && lat > 35 * kDeg && lat < 43 * kDeg) return draw({{Sequoia, 3}, {Douglas, 6}, {PonderosaPine, 2}}, r);
            return alt > 1200 ? draw({{PonderosaPine, 6}, {SilverFir, 2}, {Douglas, 2}}, r) : draw({{Douglas, 8}, {Spruce, 2}}, r);
        case FloraZone::AmericaBoreal: return draw({{BlackSpruce, 8}, {Spruce, 2}, {Larch, 1}}, r);
        case FloraZone::EastAsia: return draw({{JapaneseCedar, 6}, {ScotsPine, 3}, {Cypress, 1}}, r);
        case FloraZone::Australia: return draw({{Casuarina, 5}, {MaritimePine, 2}}, r);
        case FloraZone::SouthernTemperate: return draw({{Araucaria, 6}, {BlackPine, 2}}, r);
        case FloraZone::Mascarenes: return JapaneseCedar;   // planté dans les Hauts de La Réunion
        case FloraZone::DrySubtropics: return draw({{AleppoPine, 6}, {Cypress, 2}, {StonePine, 1}}, r);
        case FloraZone::Monsoon: return draw({{Spruce, 3}, {BlackPine, 4}, {Cypress, 1}}, r);
        case FloraZone::Savanna: case FloraZone::Rainforest: case FloraZone::Desert: return draw({{MaritimePine, 3}, {Cypress, 1}}, r);
    }
    return Spruce;
}

/** @brief Vrai pour une région chaude, sans conifère courant. */
bool isHot(FloraZone z) { return z == FloraZone::Savanna || z == FloraZone::Rainforest || z == FloraZone::Monsoon || z == FloraZone::Mascarenes || z == FloraZone::Desert || z == FloraZone::Australia; }

} // namespace

const Species& species(int id) { return kTable[qBound(0, id, int(kSpecies) - 1)]; }

/**
 * @details Monte d'environ 550 m près du cercle polaire à 3900 m sous les tropiques. À 46° de latitude, elle vaut 2080 m.
 */
double treeLine(double lat) { return qMax(0.0, 3900.0 - qMax(0.0, qFabs(lat) / kDeg - 20.0) * 70.0); }

/**
 * @details Découpage en rectangles, du plus précis au plus général. La France est la plus détaillée : pourtour méditerranéen, Landes de
 * Gascogne, façade atlantique, est et montagnes.
 */
FloraZone floraZone(double latRad, double lonRad) {
    const double lat = latRad / kDeg, lon = lonRad / kDeg;
    const auto in = [&](double w, double s, double e, double n) { return lon >= w && lon <= e && lat >= s && lat <= n; };
    // Îles et cas particuliers.
    if (in(55, -21.6, 58, -19.8)) return FloraZone::Mascarenes;
    // Europe et pourtour méditerranéen.
    if (in(-1.6, 43.45, 0.2, 45.6) && !(lat > 44.9 && lon > -0.4)) return FloraZone::Landes;
    if (in(8.4, 41.2, 9.7, 43.2)) return FloraZone::Mediterranean;   // Corse
    if (in(2.2, 42.3, 7.8, 44.5) && lat < 43.3 + 0.24 * (lon - 2.2) + (lon > 4.3 ? 0.5 : 0)) return FloraZone::Mediterranean;
    if (in(-10, 35.8, 4.4, 41.8) || in(8, 35.5, 19, 42.8) || in(19, 34.5, 37, 41.2) || in(-10, 30, 11.5, 37.3) || in(34, 31, 36.5, 37)) return FloraZone::Mediterranean;
    if (in(-11, 41.8, 3.2, 59)) return FloraZone::Atlantic;
    if (in(-25, 57, 180, 73) ) return FloraZone::Boreal;
    if (in(3.2, 41, 60, 57)) return FloraZone::Continental;
    if (in(60, 50, 135, 57)) return FloraZone::Boreal;
    // Amérique du Nord.
    if (in(-170, 50, -52, 75)) return lon < -120 && lat < 56 ? FloraZone::AmericaWest : FloraZone::AmericaBoreal;
    if (in(-130, 36, -104, 50)) return FloraZone::AmericaWest;
    if (in(-125, 23, -103, 36)) return lon < -117 ? FloraZone::DrySubtropics : FloraZone::Desert;
    if (in(-104, 26, -52, 50)) return FloraZone::AmericaEast;
    // Asie.
    if (in(100, 27, 146, 50)) return FloraZone::EastAsia;
    if (in(68, 6, 100, 33)) return lon < 74 && lat > 22 ? FloraZone::Desert : FloraZone::Monsoon;
    if (in(95, 10, 122, 27)) return FloraZone::Monsoon;
    // Océanie et hémisphère sud.
    if (in(112, -44, 154, -10)) return FloraZone::Australia;
    if (in(165, -48, 180, -33) || in(-76, -56, -64, -37)) return FloraZone::SouthernTemperate;
    if (in(-73, -37, -69, -29) || in(16, -35.5, 20.5, -31)) return FloraZone::DrySubtropics;
    // Zones chaudes, par latitude.
    if (in(-18, 17, 68, 33) || in(-76, -29, -69, -5) || in(11, -30, 20, -16)) return FloraZone::Desert;
    if (in(-18, 7, 52, 17) || in(12, -35, 42, -8) || in(28, -8, 42, 7) || in(-60, -24, -40, -8) || in(43, -26, 51, -11)) return FloraZone::Savanna;
    if (qAbs(lat) <= 24) return FloraZone::Rainforest;
    if (lat < 0) return lat < -36 ? FloraZone::SouthernTemperate : FloraZone::Savanna;
    return lat < 36 ? FloraZone::Desert : lat < 57 ? FloraZone::Continental : FloraZone::Boreal;
}

int essenceCode(const QByteArray& label) {
    // Du plus précis au plus vague : « Pin sylvestre » avant « Pins ».
    QByteArray low = label;   // les accents ne changent pas : les noms cherchés les évitent en première lettre
    for (char& c : low)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    static const struct { const char* text; int code; } kNames[] = {
        {"sempervirent", EvergreenOaks}, {"chêne", DeciduousOaks}, {"hêtre", BeechOnly}, {"châtaignier", ChestnutOnly}, {"robinier", LocustOnly}, {"peupl", PoplarOnly},
        {"pin maritime", MaritimeOnly}, {"pin sylvestre", ScotsOnly}, {"laricio", BlackOnly}, {"pin noir", BlackOnly}, {"alep", AleppoOnly}, {"crochets", MountainOnly}, {"cembro", MountainOnly},
        {"mélèze", LarchOnly}, {"douglas", DouglasOnly}, {"sapin", FirOrSpruce}, {"picéa", FirOrSpruce}, {"pin", AnyPine}, {"mixte", AnyMix}, {"conifère", AnyNeedle}, {"feuillu", AnyBroadleaf}};
    for (const auto& n : kNames)
        if (low.contains(QByteArray(n.text))) return n.code;
    return Unknown;
}

Habitat habitatOf(const QByteArray& nature, const QByteArray& detail) {
    static const struct { const char* text; Habitat habitat; } kNames[] = {
        // Attribut « nature » de la BD TOPO
        {"Forêt fermée de feuillus", Habitat::Broadleaf}, {"Forêt fermée de conifères", Habitat::Needleleaf}, {"Forêt fermée mixte", Habitat::Mixed}, {"Forêt ouverte", Habitat::Open},
        {"Bois", Habitat::Wood}, {"Zone arborée", Habitat::Wood}, {"Haie", Habitat::Hedge}, {"Lande ligneuse", Habitat::Scrub}, {"Verger", Habitat::Orchard}, {"Vigne", Habitat::Vineyard},
        {"Peupleraie", Habitat::Poplar}, {"Mangrove", Habitat::Mangrove}, {"Bananeraie", Habitat::Banana},
        // Attributs « subclass » puis « class » du schéma OpenMapTiles
        {"orchard", Habitat::Orchard}, {"vineyard", Habitat::Vineyard}, {"scrub", Habitat::Scrub}, {"heath", Habitat::Scrub}, {"mangrove", Habitat::Mangrove}, {"swamp", Habitat::Open},
        {"forest", Habitat::Wood}, {"wood", Habitat::Wood}};
    for (const QByteArray* value : {&detail, &nature})
        for (const auto& n : kNames)
            if (*value == QByteArray(n.text)) return n.habitat;
    return Habitat::None;
}

/**
 * @details L'essence relevée sur place l'emporte, avec une petite part d'essences d'accompagnement : une forêt n'est jamais tout à fait pure.
 * Au-dessus de la limite des arbres, il ne reste que des arbustes nains, puis rien 400 m plus haut.
 */
int chooseSpecies(FloraZone zone, double lat, double alt, Habitat habitat, int essence, double r) {
    if (habitat == Habitat::None) return -1;
    const double line = treeLine(lat);
    if (alt > line + 400) return -1;
    if (alt > line && essence == Unknown) return habitat == Habitat::Scrub || habitat == Habitat::Open ? int(DwarfWillow) : draw({{MountainPine, 2}, {DwarfWillow, 5}}, r);

    // Le tirage est coupé en deux : le premier choisit la famille, le second l'essence, sans dépendre l'un de l'autre.
    const double inner = std::fmod(r * 97.0, 1.0);
    const auto local = [&](bool needles) { return needles ? needleleaf(zone, lat, alt, inner) : broadleaf(zone, alt, inner); };
    if (essence >= DeciduousOaks) {
        if (r > 0.93) return local(essence >= MaritimeOnly);
        switch (essence) {
            case DeciduousOaks: return zone == FloraZone::Mediterranean ? int(DownyOak) : zone == FloraZone::Atlantic || zone == FloraZone::Continental || zone == FloraZone::Landes ? draw({{PedunculateOak, 8}, {Hornbeam, 1}}, inner) : int(PedunculateOak);
            case EvergreenOaks: return HolmOak;
            case BeechOnly: return Beech;
            case ChestnutOnly: return Chestnut;
            case LocustOnly: return BlackLocust;
            case PoplarOnly: return LombardyPoplar;
            case MaritimeOnly: return MaritimePine;
            case ScotsOnly: return ScotsPine;
            case BlackOnly: return BlackPine;
            case AleppoOnly: return AleppoPine;
            case MountainOnly: return MountainPine;
            case FirOrSpruce: return draw({{SilverFir, 1}, {Spruce, 1.2}}, inner);
            case LarchOnly: return Larch;
            case DouglasOnly: return Douglas;
            default: return zone == FloraZone::Mediterranean ? draw({{AleppoPine, 4}, {ScotsPine, 2}, {BlackPine, 2}}, inner) : draw({{ScotsPine, 4}, {BlackPine, 2}, {MaritimePine, 1}}, inner);
        }
    }
    if (essence == AnyBroadleaf) return local(false);
    if (essence == AnyNeedle) return local(true);
    if (essence == AnyMix) return local(r > 0.5);

    switch (habitat) {
        case Habitat::Broadleaf: return local(r > 0.97);
        case Habitat::Needleleaf: return local(r < 0.95);
        case Habitat::Mixed: return local(r > 0.5);
        case Habitat::Wood: case Habitat::Open: {   // type de feuillage inconnu : la part des conifères vient de la région et de l'altitude
            if (isHot(zone)) return local(false);
            double share = zone == FloraZone::Landes ? 0.85 : zone == FloraZone::Boreal || zone == FloraZone::AmericaBoreal ? 0.8 : zone == FloraZone::AmericaWest ? 0.8
                         : zone == FloraZone::Mediterranean || zone == FloraZone::DrySubtropics ? 0.4 : 0.15;
            if (alt > 900) share = qMax(share, qMin(0.95, 0.3 + (alt - 900) / 1200));
            return local(r < share);
        }
        case Habitat::Hedge:
            if (isHot(zone)) return local(false);
            if (zone == FloraZone::Mediterranean || zone == FloraZone::DrySubtropics) return draw({{Cypress, 6}, {HolmOak, 3}, {Garrigue, 2}}, inner);
            return draw({{Hazel, 6}, {PedunculateOak, 1.5}, {FieldMaple, 2}, {Ash, 1}, {Hornbeam, 1.5}}, inner);
        case Habitat::Scrub:
            if (zone == FloraZone::Desert || zone == FloraZone::Savanna) return DesertShrub;
            if (zone == FloraZone::Mediterranean || zone == FloraZone::DrySubtropics || zone == FloraZone::Australia) return draw({{Garrigue, 8}, {HolmOak, 0.4}}, inner);
            return alt > 1400 ? int(DwarfWillow) : draw({{Gorse, 7}, {Hazel, 1.5}, {Birch, 0.3}}, inner);
        case Habitat::Orchard: return zone == FloraZone::Mediterranean || zone == FloraZone::DrySubtropics ? int(Olive) : isHot(zone) ? int(BananaPlant) : int(Apple);
        case Habitat::Vineyard: return GrapeVine;
        case Habitat::Poplar: return LombardyPoplar;
        case Habitat::Mangrove: return Mangrove;
        case Habitat::Banana: return BananaPlant;
        case Habitat::Lone:   // arbre isolé, en ville ou au bord d'un chemin
            if (isHot(zone) || zone == FloraZone::Boreal || zone == FloraZone::AmericaBoreal) return local(false);
            if (zone == FloraZone::Mediterranean || zone == FloraZone::DrySubtropics) return draw({{Plane, 5}, {StonePine, 2}, {HolmOak, 2}, {Cypress, 1.5}, {Olive, 1}, {DatePalm, 0.4}}, inner);
            return draw({{Plane, 3}, {Lime, 4}, {FieldMaple, 3}, {Ash, 1}, {Birch, 1}, {PedunculateOak, 1}, {Beech, 0.6}}, inner);
        case Habitat::None: break;
    }
    return -1;
}

} // namespace gf
