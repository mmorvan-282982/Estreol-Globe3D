/**
 * @file
 * @brief Règles d'estimation des cultures.
 */
#include "Crops.h"
#include "Geo.h"
#include <initializer_list>

namespace gf {
namespace {

struct Share { Crop crop; double weight; };
/** @brief Tire une culture dans une liste pondérée. */
Crop draw(std::initializer_list<Share> list, double r) {
    double total = 0;
    for (const Share& s : list) total += s.weight;
    r *= total;
    for (const Share& s : list) {
        if (r < s.weight) return s.crop;
        r -= s.weight;
    }
    return (list.end() - 1)->crop;
}

/** @brief Région agricole. */
enum class Farm { NorthPlain, Lowlands, West, SouthWest, Mediterranean, Mountain, CornBelt, GreatPlains, CottonSouth, FarWest, Japan, AsianRice, AsianDry, Tropics, SugarIsland, Dry, Temperate };

Farm farmRegion(double latRad, double lonRad) {
    const double lat = latRad / kDeg, lon = lonRad / kDeg;
    const auto in = [&](double w, double s, double e, double n) { return lon >= w && lon <= e && lat >= s && lat <= n; };
    const FloraZone zone = floraZone(latRad, lonRad);
    if (zone == FloraZone::Mascarenes) return Farm::SugarIsland;
    if (in(3.2, 51.2, 7.3, 53.7)) return Farm::Lowlands;
    if (zone == FloraZone::Mediterranean) return Farm::Mediterranean;
    if (in(5.8, 44.2, 16, 47.6) && !in(8, 44.5, 12.6, 45.8)) return Farm::Mountain;
    if (zone == FloraZone::Landes || in(-1.8, 42.8, 2.6, 46.3)) return Farm::SouthWest;
    if (in(-11, 46.3, -0.4, 59)) return Farm::West;
    if (in(-0.4, 46.3, 32, 56)) return Farm::NorthPlain;
    if (in(-98, 36.8, -80.5, 47)) return Farm::CornBelt;
    if (in(-105, 31, -98, 50) || in(-116, 45, -98, 53)) return Farm::GreatPlains;
    if (in(-98, 28, -76, 36.8)) return Farm::CottonSouth;
    if (in(-125, 31, -105, 50)) return Farm::FarWest;
    if (in(128, 30, 146, 46)) return Farm::Japan;
    if (zone == FloraZone::EastAsia || zone == FloraZone::Monsoon) return Farm::AsianRice;
    if (zone == FloraZone::Rainforest || zone == FloraZone::Savanna) return Farm::Tropics;
    if (zone == FloraZone::Desert || zone == FloraZone::DrySubtropics) return Farm::Dry;
    return Farm::Temperate;
}

} // namespace

/**
 * @details Rectangles tracés à grands traits d'après des connaissances générales, à vérifier avec une carte rizicole. Ils laissent dehors les déserts, les steppes,
 * les hautes montagnes et les plaines à blé. Un massif peut rester dans un rectangle : là, seul un champ de la carte peut porter du riz.
 */
bool riceGrows(double latRad, double lonRad) {
    static const struct { double w, s, e, n; } kBasins[] = {
        // Japon et Corée
        {129.5, 31, 142.2, 41.6}, {140.2, 41.6, 142.9, 44.4},   // de Kyushu à Honshu ; ouest de Hokkaido
        {126, 34.2, 129.5, 38.5}, {124.3, 38.5, 127.8, 40.2},
        // Chine et Taïwan
        {121.5, 40.7, 124, 42.5}, {123.5, 43, 127.8, 47.3}, {129.5, 45, 133.8, 48},   // Liao, Songnen, Sanjiang
        {110, 24, 122.3, 33.2}, {117, 33.2, 121, 35}, {103.2, 28.3, 110, 32.2},   // Yangtsé, nord du Jiangsu, Sichuan
        {97.5, 21.2, 110, 27.5}, {110, 21.2, 120, 24}, {108.5, 18, 111.2, 20.3}, {120, 21.9, 122.1, 25.4},   // sud-ouest, côte sud, Hainan, Taïwan
        // Asie du Sud-Est
        {94, 10, 109.5, 21.2}, {92.2, 17, 94, 21.2}, {94, 21.2, 97.5, 25.5}, {119.7, 10, 122, 18.7},   // péninsule indochinoise, Birmanie, Philippines
        // Inde, Népal, Bangladesh, Sri Lanka
        {74, 28.5, 77.5, 32}, {77.5, 27, 81, 29}, {80, 24, 88.5, 27.5}, {85.5, 21.5, 96, 27.5},   // Pendjab, Gange, Bengale et Assam
        {80, 18, 87.5, 24}, {78, 13.5, 84.5, 19}, {77.5, 8, 80.4, 13.5}, {74, 10.5, 76.4, 15}, {76, 8, 77.5, 10.5}, {72.7, 15, 74.2, 20}, {79.6, 5.9, 82, 9.9},
        // États-Unis : basse vallée du Mississippi, côte du golfe du Mexique
        {-92.6, 32.5, -89.6, 36.8}, {-96.8, 28.7, -91.5, 31.2}};
    const double lat = latRad / kDeg, lon = lonRad / kDeg;
    for (const auto& b : kBasins) if (lon >= b.w && lon <= b.e && lat >= b.s && lat <= b.n) return true;
    return false;
}

const char* cropName(Crop crop) {
    static const char* const kNames[] = {"terrain nu", "pelouse", "prairie", "blé", "orge", "maïs", "colza", "tournesol", "soja", "betterave", "pomme de terre", "riz", "lavande", "coton",
                                         "canne à sucre", "légumes", "lin", "jachère"};
    static_assert(sizeof kNames / sizeof kNames[0] == size_t(Crop::Count));
    return kNames[qMin(int(crop), int(Crop::Count) - 1)];
}

/**
 * @details Seuils choisis pour des photos aériennes en couleurs naturelles, peu contrastées. Ils ne dépendent que des rapports entre couleurs, sauf pour
 * séparer clair et sombre.
 */
FieldTone fieldTone(double r, double g, double b) {
    const double sum = qMax(1.0, r + g + b), light = sum / 3, green = (2 * g - r - b) / sum, warm = (r - b) / sum;
    if (light < 18) return FieldTone::Unknown;
    if (b > g * 1.06 && r > g * 1.0 && (r + b - 2 * g) / sum > 0.05) return FieldTone::Violet;
    if (light > 105 && warm > 0.24 && g > r * 0.88 && b < g * 0.58) return FieldTone::BrightYellow;
    if (green > 0.035 && g >= r * 0.99) return light > 92 ? FieldTone::FreshGreen : FieldTone::DeepGreen;
    if (warm > 0.075) return light > 128 ? (warm > 0.13 ? FieldTone::Gold : FieldTone::Pale) : light < 118 && r > g * 1.08 ? FieldTone::Brown : FieldTone::Pale;
    return FieldTone::Mineral;
}

/**
 * @details La couleur écarte d'abord l'impossible : un champ doré n'est pas du maïs en herbe, un champ jaune vif au nord est du colza en fleur.
 * La région pondère ensuite ce qui reste. Le riz demande à la fois un champ de la carte et un bassin rizicole.
 */
Crop estimateCrop(double lat, double lon, FieldTone tone, double r, bool farmland) {
    Farm farm = farmRegion(lat, lon);
    const bool rice = farmland && riceGrows(lat, lon);
    if (!rice && (farm == Farm::Japan || farm == Farm::AsianRice)) farm = Farm::AsianDry;
    if (tone == FieldTone::Mineral) return Crop::None;
    if (tone == FieldTone::Violet) return farm == Farm::Mediterranean || farm == Farm::Mountain ? Crop::Lavender : Crop::Fallow;
    if (tone == FieldTone::BrightYellow) return farm == Farm::Mediterranean || farm == Farm::SouthWest ? draw({{Crop::Rapeseed, 3}, {Crop::Sunflower, 5}}, r) : Crop::Rapeseed;
    const bool ripe = tone == FieldTone::Gold || tone == FieldTone::Pale, deep = tone == FieldTone::DeepGreen;
    if (ripe) {
        switch (farm) {
            case Farm::Japan: case Farm::AsianRice: return draw({{Crop::Rice, 8}, {Crop::Wheat, 2}}, r);
            case Farm::AsianDry: return draw({{Crop::Wheat, 6}, {Crop::Maize, 3}, {Crop::Barley, 1}}, r);
            case Farm::CottonSouth: return draw({{Crop::Cotton, 4}, {Crop::Wheat, 3}, {Crop::Maize, 2}}, r);
            case Farm::CornBelt: return draw({{Crop::Maize, 5}, {Crop::Soybean, 4}, {Crop::Wheat, 2}}, r);
            case Farm::Tropics: case Farm::SugarIsland: return draw({{Crop::Maize, 4}, {Crop::SugarCane, 3}, {Crop::Fallow, 3}}, r);
            default: return draw({{Crop::Wheat, 7}, {Crop::Barley, 3}}, r);
        }
    }
    switch (farm) {
        case Farm::NorthPlain:
            return deep ? draw({{Crop::Beet, 4}, {Crop::Maize, 4}, {Crop::Potato, 2}, {Crop::Rapeseed, 1}}, r) : draw({{Crop::Wheat, 7}, {Crop::Barley, 3}, {Crop::Meadow, 2}, {Crop::Flax, 0.6}}, r);
        case Farm::Lowlands: return deep ? draw({{Crop::Potato, 4}, {Crop::Beet, 2}, {Crop::Maize, 4}}, r) : draw({{Crop::Meadow, 8}, {Crop::Wheat, 2}, {Crop::Vegetables, 1}}, r);
        case Farm::West: return deep ? draw({{Crop::Maize, 7}, {Crop::Meadow, 3}}, r) : draw({{Crop::Meadow, 6}, {Crop::Wheat, 4}}, r);
        case Farm::SouthWest: return deep ? draw({{Crop::Maize, 6}, {Crop::Sunflower, 3}, {Crop::Soybean, 2}}, r) : draw({{Crop::Wheat, 4}, {Crop::Meadow, 3}, {Crop::Sunflower, 1}}, r);
        case Farm::Mediterranean: return deep ? draw({{Crop::Vegetables, 4}, {Crop::Maize, 1}, {Crop::Sunflower, 2}}, r) : draw({{Crop::Wheat, 4}, {Crop::Meadow, 3}, {Crop::Vegetables, 2}}, r);
        case Farm::Mountain: return draw({{Crop::Meadow, 9}, {Crop::Wheat, deep ? 0.2 : 1.0}, {Crop::Maize, deep ? 1.0 : 0.2}}, r);
        case Farm::CornBelt: return deep ? draw({{Crop::Maize, 5}, {Crop::Soybean, 4}}, r) : draw({{Crop::Soybean, 5}, {Crop::Maize, 3}, {Crop::Meadow, 2}}, r);
        case Farm::GreatPlains: return deep ? draw({{Crop::Maize, 4}, {Crop::Soybean, 2}, {Crop::Meadow, 2}}, r) : draw({{Crop::Wheat, 6}, {Crop::Meadow, 3}}, r);
        case Farm::CottonSouth: return deep ? draw({{Crop::Cotton, 4}, {Crop::Soybean, 3}, {Crop::Maize, 2}}, r) : draw({{Crop::Rice, rice ? 1.0 : 0.0}, {Crop::Meadow, 4}, {Crop::Soybean, 2}, {Crop::Cotton, 2}}, r);
        case Farm::FarWest: return deep ? draw({{Crop::Vegetables, 4}, {Crop::Maize, 2}, {Crop::Meadow, 3}}, r) : draw({{Crop::Meadow, 5}, {Crop::Wheat, 2}, {Crop::Vegetables, 2}}, r);
        case Farm::Japan: case Farm::AsianRice: return deep ? draw({{Crop::Rice, 6}, {Crop::Vegetables, 3}, {Crop::Soybean, 1}}, r) : draw({{Crop::Rice, 8}, {Crop::Vegetables, 1.5}}, r);
        case Farm::AsianDry: return deep ? draw({{Crop::Maize, 4}, {Crop::Vegetables, 3}, {Crop::Soybean, 2}, {Crop::Meadow, 2}}, r) : draw({{Crop::Meadow, 5}, {Crop::Wheat, 3}, {Crop::Vegetables, 2}}, r);
        case Farm::Tropics: return draw({{Crop::Maize, 4}, {Crop::SugarCane, 2}, {Crop::Soybean, 2}, {Crop::Meadow, 2}}, r);
        case Farm::SugarIsland: return draw({{Crop::SugarCane, 8}, {Crop::Meadow, 1}, {Crop::Vegetables, 1}}, r);
        case Farm::Dry: return draw({{Crop::Vegetables, 3}, {Crop::Wheat, 3}, {Crop::Meadow, 2}}, r);
        case Farm::Temperate: break;
    }
    return deep ? draw({{Crop::Maize, 4}, {Crop::Meadow, 4}, {Crop::Vegetables, 1}}, r) : draw({{Crop::Meadow, 5}, {Crop::Wheat, 4}}, r);
}

/**
 * @details Correspondances écrites de mémoire d'après les nomenclatures publiques, à vérifier à chaque nouvelle édition. Un code inconnu est cherché dans son
 * groupe ; sans groupe connu, la parcelle est estimée comme si elle n'était pas déclarée.
 */
Crop declaredCrop(const QByteArray& code, const QByteArray& group) {
    static const struct { const char* code; Crop crop; } kCodes[] = {
        {"BTH", Crop::Wheat}, {"BTP", Crop::Wheat}, {"BDH", Crop::Wheat}, {"BDP", Crop::Wheat}, {"ORH", Crop::Barley}, {"ORP", Crop::Barley}, {"MIS", Crop::Maize}, {"MIE", Crop::Maize},
        {"MID", Crop::Maize}, {"CZH", Crop::Rapeseed}, {"CZP", Crop::Rapeseed}, {"TRN", Crop::Sunflower}, {"SOJ", Crop::Soybean}, {"RIZ", Crop::Rice}, {"BTN", Crop::Beet}, {"PTF", Crop::Potato},
        {"PTC", Crop::Potato}, {"LIF", Crop::Flax}, {"LAV", Crop::Lavender}, {"CSS", Crop::SugarCane}, {"PPH", Crop::Meadow}, {"PTR", Crop::Meadow}, {"SPH", Crop::Meadow}, {"LUZ", Crop::Meadow}};
    for (const auto& c : kCodes) if (code == QByteArray(c.code)) return c.crop;
    static const struct { const char* group; Crop crop; } kGroups[] = {
        {"1", Crop::Wheat}, {"2", Crop::Maize}, {"3", Crop::Barley}, {"4", Crop::Wheat}, {"5", Crop::Rapeseed}, {"6", Crop::Sunflower}, {"7", Crop::Soybean}, {"8", Crop::Soybean}, {"9", Crop::Flax},
        {"11", Crop::Fallow}, {"14", Crop::Rice}, {"15", Crop::Soybean}, {"16", Crop::Meadow}, {"17", Crop::Meadow}, {"18", Crop::Meadow}, {"19", Crop::Meadow}, {"25", Crop::Vegetables}, {"26", Crop::SugarCane}};
    for (const auto& g : kGroups) if (group == QByteArray(g.group)) return g.crop;
    QByteArray low = code;
    for (char& c : low) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    static const struct { const char* text; Crop crop; } kDutch[] = {
        {"grasland", Crop::Meadow}, {"graszoden", Crop::Lawn}, {"graszaad", Crop::Meadow}, {"mais", Crop::Maize}, {"maïs", Crop::Maize}, {"aardappel", Crop::Potato}, {"bieten", Crop::Beet}, {"tarwe", Crop::Wheat},
        {"gerst", Crop::Barley}, {"rogge", Crop::Wheat}, {"haver", Crop::Wheat}, {"triticale", Crop::Wheat}, {"koolzaad", Crop::Rapeseed}, {"zonnebloem", Crop::Sunflower}, {"soja", Crop::Soybean}, {"vlas", Crop::Flax},
        {"luzerne", Crop::Meadow}, {"klaver", Crop::Meadow}, {"braak", Crop::Fallow}, {"ui", Crop::Vegetables}, {"kool", Crop::Vegetables}, {"wortel", Crop::Vegetables}, {"tulp", Crop::Vegetables}, {"bonen", Crop::Soybean}};
    for (const auto& d : kDutch) if (low.contains(QByteArray(d.text))) return d.crop;
    return Crop::None;
}

int cropLook(Crop crop, FieldTone tone) {
    const bool ripe = tone == FieldTone::Gold || tone == FieldTone::Pale, green = tone == FieldTone::FreshGreen || tone == FieldTone::DeepGreen;
    if (tone == FieldTone::Mineral) return -1;
    if (tone == FieldTone::Brown && crop != Crop::Meadow && crop != Crop::Lawn && crop != Crop::Lavender) return -1;   // labouré ou tout juste semé
    switch (crop) {
        case Crop::Lawn: return LawnGrass;
        case Crop::Meadow: case Crop::Fallow: return MeadowGrass;
        case Crop::Wheat: case Crop::Barley: return tone == FieldTone::Pale ? int(StubbleField) : green ? int(YoungCereal) : int(CerealPlant);
        case Crop::Maize: return tone == FieldTone::Pale ? int(StubbleField) : int(MaizePlant);
        case Crop::Rapeseed: return green ? int(LeafyPlant) : ripe ? int(StubbleField) : int(RapeseedPlant);
        case Crop::Sunflower: return green ? int(LeafyPlant) : ripe ? int(StubbleField) : int(SunflowerPlant);   // pas de fleurs si la photo n'en montre pas
        case Crop::Soybean: case Crop::Beet: case Crop::Potato: case Crop::Vegetables: return ripe ? int(StubbleField) : int(LeafyPlant);
        case Crop::Rice: return tone == FieldTone::Pale ? int(StubbleField) : green ? int(YoungCereal) : int(RicePlant);
        case Crop::Lavender: return green ? int(LeafyPlant) : int(LavenderPlant);
        case Crop::Cotton: return green ? int(LeafyPlant) : int(CottonPlant);
        case Crop::SugarCane: return tone == FieldTone::Pale ? int(StubbleField) : int(CanePlant);
        case Crop::Flax: return green ? int(YoungCereal) : int(CerealPlant);
        case Crop::None: case Crop::Count: break;
    }
    return -1;
}

} // namespace gf
