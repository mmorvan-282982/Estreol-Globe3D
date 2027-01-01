/**
 * @file
 * @brief Règles d'aspect des façades.
 */
#include "Facades.h"
#include "Geo.h"
#include <initializer_list>

namespace gf {
namespace {

using S = FacadeStyle;
struct Share { FacadeStyle style; double weight; };
/** @brief Tire une famille dans une liste pondérée. */
FacadeStyle draw(std::initializer_list<Share> list, double r) {
    double total = 0;
    for (const Share& s : list) total += s.weight;
    r *= total;
    for (const Share& s : list) {
        if (r < s.weight) return s.style;
        r -= s.weight;
    }
    return (list.end() - 1)->style;
}
/** @brief Tirage de 0 à 1, différent pour chaque rang. */
double chance(quint32 seed, quint32 rank) {
    quint32 v = seed ^ rank * 2654435761u;
    v = (v ^ 61u) ^ (v >> 16);
    v *= 9u;
    v ^= v >> 4;
    v *= 0x27d4eb2du;
    return double((v ^ (v >> 15)) >> 8) / 16777216.0;
}

/** @brief Région de construction. */
enum class Land { Paris, NorthBrick, Brittany, Normandy, Alsace, Alps, South, France, Britain, LowCountries, Germanic, Iberia, Italy, Nordic, AmericaEast, AmericaSouth, AmericaWest, Japan, EastAsia, Hot, World };
Land landOf(double latRad, double lonRad) {
    const double lat = latRad / kDeg, lon = lonRad / kDeg;
    const auto in = [&](double w, double s, double e, double n) { return lon >= w && lon <= e && lat >= s && lat <= n; };
    if (in(2.22, 48.80, 2.48, 48.91)) return Land::Paris;
    if (in(1.5, 49.9, 4.3, 51.1)) return Land::NorthBrick;
    if (in(-5.3, 47.2, -1.2, 48.95)) return Land::Brittany;
    if (in(-1.9, 48.4, 1.6, 50.1)) return Land::Normandy;
    if (in(6.9, 47.4, 8.25, 49.1)) return Land::Alsace;
    if (in(-10.7, 49.8, 1.8, 61)) return Land::Britain;
    if (in(2.5, 50.6, 7.2, 53.7)) return Land::LowCountries;
    if (in(5.7, 45.0, 7.8, 46.5)) return Land::Alps;
    if (in(-1.8, 42.3, 8, 45.0) || in(8.5, 41.3, 9.6, 43.1)) return Land::South;
    if (in(-5.3, 42.3, 8.2, 51.1)) return Land::France;
    if (in(-9.6, 35.9, 4.4, 43.8)) return Land::Iberia;
    if (in(6.6, 36.5, 18.6, 46.5) || in(19, 34.7, 28.5, 41.5)) return Land::Italy;
    if (in(4, 55, 32, 71.5)) return Land::Nordic;
    if (in(5.8, 45.7, 25, 55)) return Land::Germanic;
    if (in(-90, 36.5, -66, 49)) return Land::AmericaEast;
    if (in(-104, 24.5, -75, 36.5)) return Land::AmericaSouth;
    if (in(-125, 24.5, -90, 60)) return Land::AmericaWest;
    if (in(128, 30, 146, 46)) return Land::Japan;
    if (in(73, 18, 135, 54)) return Land::EastAsia;
    return lat > -30 && lat < 30 ? Land::Hot : Land::World;
}

struct Tone { quint8 c[3]; };
/** @brief Recopie une teinte prise dans une palette, avec une petite variation. */
template <int N>
void tint(quint8 out[3], const Tone (&palette)[N], quint32 seed, quint32 rank) {
    const Tone& t = palette[qMin(N - 1, int(chance(seed, rank) * N))];
    const double light = 0.94 + 0.12 * chance(seed, rank + 1);
    for (int k = 0; k < 3; ++k) out[k] = quint8(qBound(0, qRound(t.c[k] * light), 255));
}

} // namespace

const FacadeModel& facadeModel(FacadeStyle style) {
    static const FacadeModel kModels[] = {
        {"enduit", 2.9f, 2.8f}, {"enduit à volets", 3.0f, 2.8f}, {"pierre de pays", 3.0f, 2.7f}, {"brique", 2.6f, 2.8f}, {"colombages", 2.8f, 2.6f}, {"pierre de taille à balcons", 2.3f, 3.2f},
        {"béton", 3.2f, 2.8f}, {"logement récent", 3.4f, 2.9f}, {"verre", 3.0f, 3.5f}, {"bardage métallique", 5.0f, 4.5f}, {"grange", 4.5f, 4.0f}, {"édifice religieux", 5.5f, 11.0f},
        {"pierre classique", 3.4f, 4.6f}, {"bardeaux de bois", 3.0f, 2.9f}, {"brique américaine", 2.5f, 3.2f}, {"maison japonaise", 3.2f, 2.8f}, {"immeuble japonais", 3.4f, 2.9f}, {"commerce", 4.5f, 4.2f},
        {"gothique", 5.2f, 10.0f, 1.2f}, {"arcades romaines", 6.6f, 11.5f, 1.2f}, {"pagode", 3.4f, 5.0f, 1.2f}, {"colonnade antique", 4.2f, 12.0f, 1.2f}, {"arcs persans et ottomans", 5.0f, 9.0f, 1.2f},
        {"forteresse", 5.0f, 6.0f, 1.2f}, {"treillis de fer", 6.0f, 6.0f, 1.2f},
        {"palais impérial", 4.6f, 7.0f, 1.2f}, {"palais classique", 5.2f, 8.0f, 1.2f}, {"ruine de pierre", 3.4f, 3.4f, 1.2f}, {"pyramide", 5.0f, 5.0f, 1.2f}, {"grès sculpté", 4.0f, 6.0f, 1.2f},
        {"basilique", 7.0f, 15.0f, 1.2f}, {"marbres de Toscane", 6.0f, 14.0f, 1.2f}};
    static_assert(sizeof kModels / sizeof kModels[0] == size_t(FacadeStyle::Count));
    return kModels[qMin(int(style), int(FacadeStyle::Count) - 1)];
}

/**
 * @details Dans l'ordre : l'usage impose une famille aux édifices particuliers ; un matériau relevé écarte ce qui le contredit ; la date sépare le béton
 * d'après-guerre du logement récent ; la région tranche pour le reste.
 */
FacadeLook chooseFacade(const BuildingTraits& t, double lat, double lon, double area, double height, quint32 seed) {
    FacadeLook out;
    const Land land = landOf(lat, lon);
    const bool france = land == Land::Paris || land == Land::NorthBrick || land == Land::Brittany || land == Land::Normandy || land == Land::Alsace || land == Land::Alps || land == Land::South || land == Land::France;
    const bool america = land == Land::AmericaEast || land == Land::AmericaSouth || land == Land::AmericaWest;
    const bool flats = height > 9.5 || area > 420, tower = height > 38;
    const double r = chance(seed, 1);
    const int year = t.year;
    S style = S::Render;
    if (t.landmark != Landmark::None) style = S(kFirstLandmark + int(t.landmark) - 1);
    else switch (t.use) {
        case BuildingUse::Religious: style = S::Church; break;
        case BuildingUse::Monument: style = S::Classical; break;
        case BuildingUse::Industry: style = S::Metal; break;
        case BuildingUse::Greenhouse: style = S::Glass; break;
        case BuildingUse::Farm: style = t.wall == WallMaterial::Stone ? S::Stone : area > 350 && chance(seed, 2) < 0.6 ? S::Metal : S::Barn; break;
        case BuildingUse::Sport: style = area > 500 ? S::Metal : S::Concrete; break;
        case BuildingUse::Office:
            if (land == Land::Paris && !tower && year < 1940 && height > 12) style = S::Haussmann;
            else style = height < 7.5 ? S::Shop : tower ? S::Glass : year > 0 && year < 1945 ? S::Classical : draw({{S::Glass, 4}, {S::Concrete, 3}, {S::Modern, 2}}, r);
            break;
        default: {
            // Une surface immense et basse n'est pas un logement.
            if (t.use == BuildingUse::Unknown && area > 1800 && height < 13) { style = S::Metal; break; }
            if (tower) { style = land == Land::Japan ? draw({{S::JapanFlats, 3}, {S::Glass, 2}}, r) : year >= 1950 && year < 1985 ? S::Concrete : draw({{S::Glass, 5}, {S::Concrete, 3}, {S::Modern, 2}}, r); break; }
            if (land == Land::Japan) { style = flats ? S::JapanFlats : S::JapanHouse; break; }
            if (flats && year >= 1985) { style = S::Modern; break; }
            if (flats && year >= 1948) { style = S::Concrete; break; }
            switch (land) {
                case Land::Paris: style = flats ? draw({{S::Haussmann, 8}, {S::Shutters, 1}, {S::Brick, 0.7}, {S::Concrete, year ? 0.0 : 1.5}}, r) : draw({{S::Shutters, 3}, {S::Render, 2}}, r); break;
                case Land::NorthBrick: case Land::Britain: style = draw({{S::Brick, 8}, {S::Render, 1.5}}, r); break;
                case Land::LowCountries: style = flats ? draw({{S::Brick, 6}, {S::Modern, 2}}, r) : S::Brick; break;
                case Land::Brittany: style = flats ? draw({{S::Shutters, 3}, {S::Stone, 3}, {S::Concrete, 2}}, r) : draw({{S::Shutters, year > 1950 ? 9.0 : 5.0}, {S::Stone, year > 1950 ? 1.0 : 5.0}}, r); break;
                case Land::Normandy: style = draw({{S::HalfTimber, year > 1920 ? 0.2 : 3.0}, {S::Brick, 3}, {S::Shutters, 4}}, r); break;
                case Land::Alsace: style = draw({{S::HalfTimber, year > 1920 ? 0.3 : 4.0}, {S::Shutters, 6}}, r); break;
                case Land::Alps: style = flats ? draw({{S::Shutters, 3}, {S::Modern, 2}}, r) : draw({{S::Barn, 2}, {S::Shutters, 5}, {S::Stone, 1}}, r); break;
                case Land::South: case Land::France: style = draw({{S::Shutters, 8}, {S::Stone, year > 1950 ? 0.3 : 2.5}}, r); break;
                case Land::Iberia: case Land::Italy: style = flats ? draw({{S::Shutters, 5}, {S::Concrete, 3}, {S::Brick, land == Land::Iberia ? 3.0 : 0.3}}, r) : draw({{S::Shutters, 6}, {S::Render, 3}, {S::Stone, 1}}, r); break;
                case Land::Germanic: style = draw({{S::Render, 7}, {S::HalfTimber, year > 1920 ? 0.1 : 1.0}, {S::Shutters, 1}}, r); break;
                case Land::Nordic: style = flats ? draw({{S::Render, 4}, {S::Brick, 3}}, r) : draw({{S::Clapboard, 7}, {S::Brick, 1}}, r); break;
                case Land::AmericaEast: style = flats ? draw({{S::Brownstone, 6}, {S::Modern, 1.5}}, r) : draw({{S::Clapboard, 6}, {S::Brick, 3}}, r); break;
                case Land::AmericaSouth: style = flats ? draw({{S::Modern, 4}, {S::Brownstone, 3}}, r) : draw({{S::Clapboard, 3}, {S::Brick, 6}}, r); break;
                case Land::AmericaWest: style = flats ? draw({{S::Modern, 5}, {S::Brownstone, 2}}, r) : draw({{S::Render, 5}, {S::Clapboard, 5}}, r); break;
                case Land::EastAsia: style = flats ? draw({{S::Concrete, 6}, {S::JapanFlats, 2}}, r) : S::Render; break;
                default: style = flats ? draw({{S::Concrete, 6}, {S::Render, 2}}, r) : S::Render; break;
            }
        }
    }
    // Le matériau relevé corrige la région.
    const bool plain = style == S::Render || style == S::Shutters || style == S::Stone || style == S::Brick || style == S::HalfTimber || style == S::Concrete || style == S::Barn;
    if (plain && t.use != BuildingUse::Farm) {
        if (t.wall == WallMaterial::Brick) style = S::Brick;
        else if (t.wall == WallMaterial::Wood) style = land == Land::Alsace || land == Land::Normandy ? S::HalfTimber : S::Clapboard;
        else if (t.wall == WallMaterial::Stone && (style == S::Brick || style == S::Concrete || style == S::HalfTimber)) style = S::Stone;
        else if ((t.wall == WallMaterial::Concrete || t.wall == WallMaterial::Block) && (style == S::Stone || style == S::Brick || style == S::HalfTimber)) style = flats ? S::Concrete : france ? S::Shutters : S::Render;
    }
    out.style = style;

    const double storey = double(facadeModel(style).storey);
    out.storeys = qBound(1, qRound(height / storey), 250);
    // Un nombre d'étages relevé n'est suivi que s'il donne des étages d'une hauteur plausible.
    if (style == S::Pagoda) { if (t.floors > 0 && height / t.floors > 3 && height / t.floors < 9) out.storeys = t.floors; }
    else if (isLandmark(style)) {}   // un étage de monument n'est pas un étage d'habitation
    else if (t.floors > 0 && style != S::Church && style != S::Metal && height / t.floors > 2.2 && height / t.floors < 5.5) out.storeys = t.floors;
    out.shops = !isLandmark(style) && (style == S::Shop || (out.storeys >= 3 && (style == S::Haussmann || style == S::Brownstone || style == S::JapanFlats ? chance(seed, 3) < 0.55 : flats && chance(seed, 3) < 0.22)));

    // Teintes.
    static const Tone kCream[] = {{{226, 214, 188}}, {{216, 200, 172}}, {{232, 226, 210}}, {{208, 194, 170}}, {{222, 206, 184}}, {{204, 198, 186}}};
    static const Tone kOchre[] = {{{222, 184, 130}}, {{214, 160, 110}}, {{230, 200, 150}}, {{206, 150, 116}}, {{232, 212, 176}}, {{218, 172, 140}}};
    static const Tone kPastel[] = {{{230, 222, 190}}, {{206, 214, 196}}, {{224, 196, 170}}, {{200, 208, 216}}, {{236, 214, 160}}, {{226, 226, 220}}, {{214, 176, 150}}};
    static const Tone kWhite[] = {{{232, 230, 224}}, {{222, 220, 214}}, {{238, 236, 230}}, {{210, 208, 202}}};
    static const Tone kLutetian[] = {{{214, 200, 172}}, {{206, 192, 164}}, {{222, 210, 184}}, {{196, 184, 160}}};
    static const Tone kGranite[] = {{{168, 160, 150}}, {{154, 148, 142}}, {{178, 168, 150}}};
    static const Tone kLimestone[] = {{{206, 188, 152}}, {{194, 176, 144}}, {{214, 198, 166}}};
    static const Tone kRedBrick[] = {{{150, 78, 58}}, {{164, 90, 66}}, {{138, 70, 54}}, {{172, 104, 78}}, {{146, 92, 74}}};
    static const Tone kWood[] = {{{232, 232, 226}}, {{190, 202, 210}}, {{222, 212, 180}}, {{168, 182, 160}}, {{160, 60, 48}}, {{204, 196, 184}}};
    static const Tone kSteel[] = {{{186, 190, 192}}, {{150, 160, 168}}, {{206, 204, 196}}, {{120, 134, 146}}, {{170, 176, 160}}};
    static const Tone kBarn[] = {{{128, 100, 74}}, {{112, 90, 70}}, {{146, 122, 96}}};
    static const Tone kConcrete[] = {{{196, 190, 180}}, {{206, 204, 198}}, {{182, 176, 168}}, {{214, 204, 186}}};
    static const Tone kTiles[] = {{{204, 192, 174}}, {{186, 170, 150}}, {{214, 210, 204}}, {{160, 140, 124}}, {{176, 176, 174}}};
    static const Tone kTravertine[] = {{{212, 194, 160}}, {{206, 186, 150}}, {{218, 202, 172}}};
    static const Tone kVermilion[] = {{{172, 58, 38}}, {{158, 50, 36}}, {{180, 70, 46}}};
    static const Tone kGold[] = {{{214, 166, 70}}, {{222, 178, 86}}};
    static const Tone kMarble[] = {{{232, 222, 202}}, {{226, 214, 190}}, {{236, 228, 212}}};
    static const Tone kCarrara[] = {{{238, 232, 220}}, {{234, 228, 214}}};
    static const Tone kSand[] = {{{206, 178, 132}}, {{198, 170, 126}}}, kSandstone[] = {{{146, 134, 116}}, {{156, 138, 114}}, {{134, 128, 114}}};
    static const Tone kIron[] = {{{132, 104, 78}}, {{126, 98, 74}}};
    switch (style) {
        case S::Gothic: if (land == Land::Brittany) tint(out.wall, kGranite, seed, 10); else tint(out.wall, kLutetian, seed, 10); break;
        case S::Arena: tint(out.wall, kTravertine, seed, 10); break;
        case S::Pagoda: if (land == Land::Hot || (land == Land::EastAsia && lat < 21 * kDeg && lon < 106 * kDeg)) tint(out.wall, kGold, seed, 10); else tint(out.wall, kVermilion, seed, 10); break;
        case S::Temple: case S::Islamic: tint(out.wall, kMarble, seed, 10); break;
        case S::Fortress: if (land == Land::Brittany || land == Land::Alps || land == Land::Britain) tint(out.wall, kGranite, seed, 10); else tint(out.wall, kLimestone, seed, 10); break;
        case S::Iron: tint(out.wall, kIron, seed, 10); break;
        case S::Imperial: tint(out.wall, kVermilion, seed, 10); break;
        case S::Palace: tint(out.wall, kLutetian, seed, 10); break;
        case S::Ruin: if (heritageOf(lat, lon) == Heritage::Andes || land == Land::Britain || land == Land::Brittany) tint(out.wall, kGranite, seed, 10); else tint(out.wall, kLimestone, seed, 10); break;
        case S::Pyramid: tint(out.wall, kSand, seed, 10); break;
        case S::Khmer: tint(out.wall, kSandstone, seed, 10); break;
        case S::Basilica: tint(out.wall, kTravertine, seed, 10); break;
        case S::Duomo: tint(out.wall, kCarrara, seed, 10); break;
        case S::Haussmann: case S::Classical: case S::Church: if (land == Land::Brittany) tint(out.wall, kGranite, seed, 10); else tint(out.wall, kLutetian, seed, 10); break;
        case S::Stone: if (land == Land::Brittany || land == Land::Alps || land == Land::Britain) tint(out.wall, kGranite, seed, 10); else tint(out.wall, kLimestone, seed, 10); break;
        case S::Brick: case S::Brownstone: tint(out.wall, kRedBrick, seed, 10); break;
        case S::Clapboard: case S::JapanHouse: if (style == S::JapanHouse) tint(out.wall, kTiles, seed, 10); else tint(out.wall, kWood, seed, 10); break;
        case S::Metal: case S::Shop: case S::Glass: tint(out.wall, kSteel, seed, 10); break;
        case S::Barn: tint(out.wall, kBarn, seed, 10); break;
        case S::Concrete: tint(out.wall, kConcrete, seed, 10); break;
        case S::JapanFlats: tint(out.wall, kTiles, seed, 10); break;
        case S::Modern: tint(out.wall, kWhite, seed, 10); break;
        case S::HalfTimber: if (land == Land::Alsace) tint(out.wall, kPastel, seed, 10); else tint(out.wall, kCream, seed, 10); break;
        default:
            if (land == Land::South || land == Land::Italy || land == Land::Iberia) tint(out.wall, kOchre, seed, 10);
            else if (land == Land::Brittany || land == Land::Britain) tint(out.wall, kWhite, seed, 10);
            else if (land == Land::Germanic || land == Land::Alsace) tint(out.wall, kPastel, seed, 10);
            else tint(out.wall, kCream, seed, 10);
    }
    if (t.color[0] + t.color[1] + t.color[2] > 0) for (int k = 0; k < 3; ++k) out.wall[k] = t.color[k];

    static const Tone kTile[] = {{{160, 88, 62}}, {{148, 80, 58}}, {{172, 104, 74}}}, kCanal[] = {{{196, 140, 104}}, {{186, 124, 90}}, {{204, 156, 120}}}, kSlate[] = {{{82, 86, 94}}, {{74, 78, 86}}}, kZinc[] = {{{140, 146, 152}}, {{128, 134, 142}}},
                      kFlat[] = {{{128, 126, 122}}, {{146, 142, 136}}}, kShingle[] = {{{104, 98, 92}}, {{88, 84, 82}}, {{118, 104, 92}}};
    RoofMaterial cover = t.roof;
    if (cover == RoofMaterial::Unknown)
        cover = style == S::Gothic ? RoofMaterial::Zinc : style == S::Pagoda ? RoofMaterial::Slate : style == S::Fortress ? RoofMaterial::Slate : isLandmark(style) ? RoofMaterial::Concrete : style == S::Haussmann ? RoofMaterial::Zinc : flats || style == S::Metal || style == S::Shop ? RoofMaterial::Concrete : land == Land::Brittany || land == Land::Britain || land == Land::Japan ? RoofMaterial::Slate : america ? RoofMaterial::Other : RoofMaterial::Tile;
    if (cover == RoofMaterial::Tile) { if (land == Land::South || land == Land::Italy || land == Land::Iberia) tint(out.roof, kCanal, seed, 20); else tint(out.roof, kTile, seed, 20); }
    else if (cover == RoofMaterial::Slate) tint(out.roof, kSlate, seed, 20);
    else if (cover == RoofMaterial::Zinc) tint(out.roof, kZinc, seed, 20);
    else if (cover == RoofMaterial::Concrete) tint(out.roof, kFlat, seed, 20);
    else tint(out.roof, kShingle, seed, 20);
    // Couverture propre à chaque architecture, si la carte n'en dit rien.
    if (t.roof == RoofMaterial::Unknown) {
        static const Tone kLeadDome[] = {{{142, 154, 158}}, {{134, 148, 152}}}, kTerracotta[] = {{{184, 96, 66}}, {{176, 90, 62}}};
        static const Tone kLead[] = {{{120, 126, 130}}, {{110, 118, 122}}}, kGlazed[] = {{{104, 112, 104}}, {{96, 104, 100}}}, kDomes[] = {{{70, 150, 152}}, {{62, 140, 150}}}, kThatch[] = {{{168, 144, 96}}, {{152, 130, 88}}};
        const Heritage place = heritageOf(lat, lon);
        const auto walls = [&](double k) { for (int c = 0; c < 3; ++c) out.roof[c] = quint8(out.wall[c] * k); };
        switch (style) {
            case S::Gothic: tint(out.roof, kLead, seed, 20); break;
            case S::Palace: tint(out.roof, kSlate, seed, 20); break;
            case S::Basilica: tint(out.roof, kLeadDome, seed, 20); break;
            case S::Duomo: tint(out.roof, kTerracotta, seed, 20); break;
            case S::Pagoda: tint(out.roof, kSlate, seed, 20); break;
            case S::Imperial: tint(out.roof, kGlazed, seed, 20); break;
            case S::Islamic: if (place == Heritage::MiddleEast && lon > 44 * kDeg) tint(out.roof, kDomes, seed, 20); else if (place == Heritage::MiddleEast && lon > 24 * kDeg) tint(out.roof, kLead, seed, 20); else walls(1.0); break;
            case S::Ruin: tint(out.roof, kThatch, seed, 20); break;
            case S::Arena: case S::Iron: case S::Pyramid: case S::Khmer: case S::Temple: walls(0.9); break;
            default: break;
        }
    }
    if (t.roofColor[0] + t.roofColor[1] + t.roofColor[2] > 0) for (int k = 0; k < 3; ++k) out.roof[k] = t.roofColor[k];
    return out;
}

/** @details Positions et rayons écrits de mémoire, arrondis à quelques dizaines de mètres : à vérifier avant d'en ajouter d'autres sur ce modèle. */
const LandmarkSite* knownLandmark(double latRad, double lonRad, double height, double area) {
    using L = Landmark;
    static const LandmarkSite kSites[] = {
        {48.8610, 2.3358, 14, L::Pyramid, 0, 0, 0, true},   // pyramide du Louvre, avant le palais qui l'entoure
        {48.8606, 2.3376, 170, L::Palace, 1500}, {48.8614, 2.3338, 230, L::Palace, 2500},   // Louvre, cour Carrée puis ailes
        {48.8049, 2.1204, 320, L::Palace, 1200}, {48.8550, 2.3125, 170, L::Palace, 900}, {48.8720, 2.3316, 70, L::Palace, 3000}, {48.8661, 2.3125, 110, L::Palace, 3000},   // Versailles, Invalides, Opéra Garnier, Grand Palais
        {48.8564, 2.3525, 60, L::Palace, 3000}, {48.8600, 2.3266, 80, L::Palace, 4000}, {48.8482, 2.3371, 60, L::Palace, 2000}, {48.4021, 2.7000, 160, L::Palace, 600},   // Hôtel de Ville, Orsay, Luxembourg, Fontainebleau
        {47.6161, 1.5170, 80, L::Palace, 800}, {51.5014, -0.1419, 80, L::Palace, 2000}, {48.1845, 16.3122, 110, L::Palace, 1500}, {59.9404, 30.3138, 120, L::Palace, 3000},   // Chambord, Buckingham, Schönbrunn, Ermitage
        {40.4180, -3.7143, 100, L::Palace, 3000}, {41.0732, 14.3264, 140, L::Palace, 4000},   // Madrid, Caserte
        {41.9022, 12.4534, 140, L::Basilica, 60}, {41.9022, 12.4573, 130, L::Temple, 300}, {51.5138, -0.0984, 80, L::Basilica, 100, 0xDEDCD4},   // Saint-Pierre de Rome, sa colonnade, Saint-Paul de Londres
        {41.8976, 12.4984, 70, L::Basilica, 300}, {41.8859, 12.5057, 80, L::Basilica, 300}, {41.8587, 12.4768, 90, L::Basilica, 300}, {45.4346, 12.3397, 45, L::Basilica, 300}, {45.4306, 12.3347, 40, L::Basilica, 300},   // Sainte-Marie-Majeure, Latran, Saint-Paul-hors-les-Murs, Saint-Marc et la Salute à Venise
        {48.8867, 2.3431, 55, L::Basilica, 300, 0xF0EEE8, 0xECEAE4}, {59.9341, 30.3062, 65, L::Basilica, 1000, 0, 0xD2A446}, {52.5191, 13.4010, 70, L::Basilica, 1000, 0, 0x6E9C8C}, {48.1983, 16.3719, 45, L::Basilica, 300, 0xECE8DE, 0x6E9C8C},   // Sacré-Coeur, Saint-Isaac, cathédrale de Berlin, Saint-Charles de Vienne
        {47.5009, 19.0540, 55, L::Basilica, 1000}, {47.7990, 18.7364, 70, L::Basilica, 1000, 0, 0x6E9C8C}, {60.1704, 24.9522, 50, L::Basilica, 500, 0xF2F1EC, 0x5C8C78},   // Budapest, Esztergom, Helsinki
        {43.7731, 11.2560, 110, L::Duomo, 60}, {43.3177, 11.3290, 70, L::Duomo, 60}, {43.7232, 10.3960, 140, L::Duomo, 60}, {43.7686, 11.2622, 60, L::Duomo, 300}, {43.7746, 11.2494, 60, L::Duomo, 300},   // Florence, Sienne, Pise, Santa Croce, Santa Maria Novella
        {38.8899, -77.0091, 120, L::Palace, 5000},   // Capitole
        {-13.1633, -72.5456, 380, L::Ruin, 0, 0x9A958A}, {-13.5098, -71.9817, 260, L::Ruin, 0, 0x9A958A},   // Machu Picchu, Sacsayhuamán
        {40.7497, 14.4869, 560, L::Ruin, 0, 0xB49A78}, {40.8060, 14.3482, 110, L::Ruin, 0, 0xB49A78},   // Pompéi, Herculanum
        {29.9792, 31.1342, 70, L::Pyramid, 5000}, {29.9760, 31.1308, 70, L::Pyramid, 5000}, {29.9725, 31.1282, 50, L::Pyramid, 3000},   // Gizeh
        {20.6829, -88.5687, 35, L::Pyramid, 1500}, {19.6925, -98.8438, 110, L::Pyramid, 10000}, {19.6996, -98.8441, 85, L::Pyramid, 5000},   // Chichén Itzá, Teotihuacan
        {13.4125, 103.8670, 160, L::Khmer}, {13.4413, 103.8590, 90, L::Khmer}, {-7.6079, 110.2038, 70, L::Khmer}, {-7.7520, 110.4915, 110, L::Khmer},   // Angkor Vat, Bayon, Borobudur, Prambanan
        {48.8530, 2.3499, 70, L::Gothic}, {48.8554, 2.3450, 25, L::Gothic},   // Notre-Dame, Sainte-Chapelle
        {49.2538, 4.0341, 80, L::Gothic}, {48.4477, 1.4877, 75, L::Gothic}, {49.8947, 2.3022, 80, L::Gothic},   // Reims, Chartres, Amiens
        {48.5818, 7.7510, 65, L::Gothic}, {49.4402, 1.0950, 75, L::Gothic},   // Strasbourg, Rouen
        {50.9413, 6.9583, 80, L::Gothic}, {48.2085, 16.3731, 60, L::Gothic}, {50.0909, 14.4005, 65, L::Gothic},   // Cologne, Vienne, Prague
        {45.4641, 9.1919, 85, L::Gothic}, {37.3858, -5.9931, 80, L::Gothic}, {42.3408, -3.7044, 60, L::Gothic},   // Milan, Séville, Burgos
        {41.4036, 2.1744, 65, L::Gothic}, {40.7585, -73.9760, 45, L::Gothic},   // Sagrada Família, Saint-Patrick de New York
        {51.4993, -0.1273, 70, L::Gothic}, {51.4995, -0.1246, 110, L::Gothic},   // abbaye et palais de Westminster
        {41.8902, 12.4922, 90, L::Arena}, {43.8349, 4.3596, 70, L::Arena}, {43.6777, 4.6308, 70, L::Arena},   // Colisée, Nîmes, Arles
        {45.4390, 10.9944, 75, L::Arena}, {44.8732, 13.8502, 70, L::Arena}, {35.2964, 10.7069, 80, L::Arena},   // Vérone, Pula, El Jem
        {35.7148, 139.7967, 80, L::Pagoda, 60}, {34.9804, 135.7480, 110, L::Pagoda, 60, 0x6E4A34}, {34.6147, 135.7342, 60, L::Pagoda, 60, 0x7A5238},   // Senso-ji, To-ji, Horyu-ji
        {35.0394, 135.7292, 20, L::Pagoda, 0, 0xD6A646, 0x6B5038}, {34.9949, 135.7850, 60, L::Pagoda, 60, 0x6E4830, 0x6B5038}, {34.6890, 135.8398, 50, L::Pagoda, 500, 0x7A4A34},   // Kinkaku-ji, Kiyomizu-dera, Todai-ji
        {34.8394, 134.6939, 55, L::Pagoda, 60, 0xE6E4DC, 0x9A9C9C}, {34.6873, 135.5262, 45, L::Pagoda, 300, 0xE6E4DC, 0x5C7C68},   // châteaux de Himeji et d'Osaka
        {39.8822, 116.4066, 45, L::Imperial, 60, 0, 0x2C4A86}, {39.9163, 116.3972, 520, L::Imperial, 40, 0, 0xD29A34}, {37.5796, 126.9770, 220, L::Imperial, 40, 0, 0x5A605E},   // temple du Ciel, Cité interdite, Gyeongbokgung
        {13.7437, 100.4889, 45, L::Pagoda}, {16.7983, 96.1497, 90, L::Pagoda},   // Wat Arun, Shwedagon
        {37.9715, 23.7267, 45, L::Temple}, {37.9756, 23.7215, 22, L::Temple}, {41.8986, 12.4769, 40, L::Temple},   // Parthénon, Héphaïstéion, Panthéon de Rome
        {48.8462, 2.3461, 55, L::Temple}, {48.8700, 2.3245, 55, L::Temple}, {43.8383, 4.3561, 20, L::Temple},   // Panthéon et Madeleine à Paris, Maison carrée
        {38.8893, -77.0502, 40, L::Temple}, {52.5163, 13.3777, 25, L::Temple},   // Lincoln Memorial, porte de Brandebourg
        {27.1751, 78.0421, 70, L::Islamic}, {41.0086, 28.9802, 60, L::Islamic}, {41.0054, 28.9768, 60, L::Islamic}, {41.0162, 28.9640, 60, L::Islamic},   // Taj Mahal, Sainte-Sophie, Mosquée bleue, Süleymaniye
        {31.7780, 35.2354, 35, L::Islamic}, {33.6085, -7.6327, 110, L::Islamic}, {24.4128, 54.4750, 160, L::Islamic},   // dôme du Rocher, Hassan II, Cheikh Zayed
        {39.6548, 66.9757, 100, L::Islamic}, {32.6546, 51.6777, 80, L::Islamic}, {31.6239, -7.9936, 50, L::Islamic}, {37.8789, -4.7794, 90, L::Islamic},   // Registan, Ispahan, Koutoubia, Cordoue
        {51.5081, -0.0761, 100, L::Fortress}, {43.2064, 2.3646, 90, L::Fortress}, {55.9486, -3.1999, 100, L::Fortress},   // Tour de Londres, Carcassonne, Édimbourg
        {41.9031, 12.4663, 55, L::Fortress}, {43.9509, 4.8075, 70, L::Fortress}, {47.4701, -0.5600, 90, L::Fortress}, {40.9525, -4.1325, 45, L::Fortress},   // château Saint-Ange, palais des Papes, Angers, Ségovie
        {48.8583, 2.2945, 75, L::Iron}, {35.6586, 139.7454, 45, L::Iron},   // tours Eiffel et de Tokyo
        // Autres biens du patrimoine mondial ; l'emprise minimale écarte les maisons voisines.
        {48.6360, -1.5114, 45, L::Gothic, 300}, {47.0822, 2.3993, 70, L::Gothic, 1000}, {51.2798, 1.0830, 85, L::Gothic, 600}, {50.7747, 6.0839, 40, L::Gothic, 300},   // Mont-Saint-Michel, Bourges, Canterbury, Aix-la-Chapelle
        {39.8571, -4.0236, 65, L::Gothic, 1500}, {39.6592, -8.8260, 80, L::Gothic, 800}, {38.6979, -9.2068, 120, L::Gothic, 1500}, {38.6916, -9.2160, 25, L::Fortress, 150},   // Tolède, Batalha, Jerónimos et tour de Belém à Lisbonne
        {42.8806, -8.5447, 65, L::Basilica, 1500}, {19.4344, -99.1332, 65, L::Basilica, 1500},   // Saint-Jacques-de-Compostelle, Mexico
        {40.5892, -4.1477, 140, L::Palace, 3000}, {49.7928, 9.9389, 100, L::Palace, 2000}, {52.4042, 13.0385, 60, L::Palace, 800}, {52.4014, 13.0157, 80, L::Palace, 2000},   // Escurial, Wurtzbourg, Sanssouci et Nouveau Palais à Potsdam
        {51.8414, -1.3610, 90, L::Palace, 1500}, {59.3217, 17.8864, 80, L::Palace, 1000}, {56.0390, 12.6215, 75, L::Palace, 1000, 0xC8B694, 0x6E9C8C},   // Blenheim, Drottningholm, Kronborg
        {50.9663, 10.3065, 90, L::Fortress, 200}, {37.1770, -3.5899, 110, L::Islamic, 200, 0xC4936C, 0xA86E4C},   // Wartburg, Alhambra
        {40.4200, 15.0053, 50, L::Temple, 500}, {37.2896, 13.5920, 35, L::Temple, 300}, {34.0061, 36.2042, 45, L::Temple, 800},   // Paestum, Agrigente, Baalbek
        {25.7188, 32.6573, 180, L::Temple, 400, 0xC8A878}, {25.6995, 32.6391, 110, L::Temple, 400, 0xC8A878}, {24.0252, 32.8844, 50, L::Temple, 200, 0xC8AE86},   // Karnak, Louxor, Philae
        {29.8713, 31.2165, 60, L::Pyramid, 4000}, {29.8086, 31.2061, 90, L::Pyramid, 15000}, {29.7903, 31.2093, 80, L::Pyramid, 12000}, {16.9383, 33.7492, 220, L::Pyramid, 60, 0x8E6E52},   // Saqqarah, Dahchour, Méroé
        {20.3596, -89.7714, 35, L::Pyramid, 800}, {17.4838, -92.0464, 35, L::Pyramid, 600}, {17.2221, -89.6234, 30, L::Pyramid, 400},   // Uxmal, Palenque, Tikal
        {35.6815, 10.1040, 75, L::Islamic, 1500, 0xD8BE92}, {36.4339, 48.7967, 35, L::Islamic, 300}, {39.7758, 64.4147, 90, L::Islamic, 500},   // Kairouan, Soltaniyeh, Boukhara
        {28.5933, 77.2507, 50, L::Islamic, 800, 0xA85A42, 0xECE6DA}, {27.1795, 78.0211, 230, L::Fortress, 400, 0xA5563E},   // tombeau de Humayun, fort d'Agra
        {19.8876, 86.0945, 50, L::Khmer, 200}, {24.8530, 79.9197, 30, L::Khmer, 150, 0xB89870}, {10.7828, 79.1318, 60, L::Khmer, 200, 0xB08A66}, {12.6164, 80.1993, 25, L::Khmer, 60}, {24.6960, 84.9914, 30, L::Khmer, 150},   // Konarak, Khajuraho, Thanjavur, Mahabalipuram, Bodh-Gaya
        {13.4350, 103.8893, 90, L::Khmer}, {13.4619, 103.8715, 110, L::Khmer}, {15.7640, 108.1240, 120, L::Khmer, 20, 0xA0664A},   // Ta Prohm, Preah Khan, Mi Son
        {16.4698, 107.5773, 200, L::Imperial, 100, 0, 0xD29A34}, {39.9998, 116.2737, 45, L::Imperial, 100, 0, 0xC8963C}, {37.5794, 126.9910, 150, L::Imperial, 60, 0, 0x5A605E}, {35.7900, 129.3320, 90, L::Imperial, 60, 0, 0x5A605E},   // Hué, palais d'Été, Changdeokgung, Bulguksa
        {29.6578, 91.1169, 130, L::Fortress, 400, 0xE6DED0, 0x8A3A2C},   // Potala
        {36.7581, 139.5989, 90, L::Pagoda, 60}, {34.8893, 135.8077, 35, L::Pagoda, 60, 0xA8442E}, {34.6830, 135.8315, 50, L::Pagoda, 60, 0x6E4A34}};   // Nikko, Byodo-in, Kofuku-ji
    const double shrink = 6371000.0 * qCos(latRad);
    for (const auto& s : kSites) {
        const double north = (latRad - s.lat * kDeg) * 6371000.0, east = (lonRad - s.lon * kDeg) * shrink;
        if (north * north + east * east < s.radius * s.radius && area >= s.area && (height >= 6 || s.kind == L::Ruin || s.kind == L::Khmer || s.kind == L::Imperial || s.glass)) return &s;
    }
    return nullptr;
}

/**
 * @details Saint-Pierre : nef de 46,2 m et 136,6 m en tout ; Florence : 114,5 m en tout, 54,9 m de diamètre, tambour jusqu'à 53,9 m (Wikipédia, National Geographic). Saint-Paul de
 * Londres et le Capitole : de mémoire, à vérifier.
 */
const DomeSite* domeSites(int& count) {
    static const DomeSite kDomes[] = {
        {41.90222, 12.45333, 26.0, 46.2, 136.6, Landmark::Basilica, 0, 0},
        {43.77313, 11.25694, 27.4, 42.0, 114.5, Landmark::Duomo, 0, 0},
        {51.51380, -0.09835, 18.5, 33.0, 111.0, Landmark::Basilica, 0xDEDCD4, 0},
        {38.88981, -77.00908, 15.5, 27.0, 88.0, Landmark::Basilica, 0xF0EFEA, 0xEEEDE8}};
    count = int(sizeof kDomes / sizeof kDomes[0]);
    return kDomes;
}

Heritage heritageOf(double latRad, double lonRad) {
    const double lat = latRad / kDeg, lon = lonRad / kDeg;
    const auto in = [&](double w, double s, double e, double n) { return lon >= w && lon <= e && lat >= s && lat <= n; };
    if (in(128, 30, 146, 46) && !(lon < 129.6 && lat > 34.8)) return Heritage::Japan;
    if (in(97, 21.5, 131, 54) || in(103, 8, 110, 23.5) || in(119, 21, 123, 26)) return Heritage::China;   // avec la Corée et le Viêt Nam
    if (in(68, 5, 97, 31) || in(92, -11, 120, 21.5)) return Heritage::SouthAsia;
    if (in(-18, 12, 68, 36) || in(26, 36, 80, 42.5)) return Heritage::MiddleEast;
    if (in(-82, -30, -62, 3)) return Heritage::Andes;
    if (in(-107, 12, -83, 24)) return Heritage::MesoAmerica;
    if (in(-25, 35, 60, 72)) return Heritage::Europe;
    return Heritage::Other;
}

/** @details Valeurs de la BD TOPO : une nature remarquable l'emporte sur l'usage. */
BuildingUse buildingUse(const QByteArray& usage, const QByteArray& nature) {
    static const struct { const char* text; BuildingUse use; } kNames[] = {
        {"Eglise", BuildingUse::Religious}, {"Église", BuildingUse::Religious}, {"Chapelle", BuildingUse::Religious}, {"Château", BuildingUse::Monument}, {"Monument", BuildingUse::Monument}, {"Arc de triomphe", BuildingUse::Monument},
        {"Tour, donjon", BuildingUse::Monument}, {"Arène ou théâtre antique", BuildingUse::Monument}, {"Serre", BuildingUse::Greenhouse}, {"Silo", BuildingUse::Industry}, {"Tribune", BuildingUse::Sport},
        {"Résidentiel", BuildingUse::Home}, {"Commercial et services", BuildingUse::Office}, {"Industriel", BuildingUse::Industry}, {"Agricole", BuildingUse::Farm}, {"Religieux", BuildingUse::Religious},
        {"Sportif", BuildingUse::Sport}, {"Annexe", BuildingUse::Annex}};
    for (const QByteArray* value : {&nature, &usage})
        for (const auto& n : kNames)
            if (*value == QByteArray(n.text)) return n.use;
    return BuildingUse::Unknown;
}

WallMaterial wallMaterial(const QByteArray& code) {
    for (char c : code)   // le premier chiffre qui dit quelque chose
        switch (c) {
            case '1': case '2': return WallMaterial::Stone;   // pierre, meulière
            case '3': return WallMaterial::Concrete;
            case '4': return WallMaterial::Brick;
            case '5': return WallMaterial::Block;
            case '6': return WallMaterial::Wood;
            case '9': return WallMaterial::Other;
            default: break;
        }
    return WallMaterial::Unknown;
}

RoofMaterial roofMaterial(const QByteArray& code) {
    for (char c : code)
        switch (c) {
            case '1': return RoofMaterial::Tile;
            case '2': return RoofMaterial::Slate;
            case '3': return RoofMaterial::Zinc;
            case '4': return RoofMaterial::Concrete;
            case '9': return RoofMaterial::Other;
            default: break;
        }
    return RoofMaterial::Unknown;
}

} // namespace gf
