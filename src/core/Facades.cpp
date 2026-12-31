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
        {"pierre classique", 3.4f, 4.6f}, {"bardeaux de bois", 3.0f, 2.9f}, {"brique américaine", 2.5f, 3.2f}, {"maison japonaise", 3.2f, 2.8f}, {"immeuble japonais", 3.4f, 2.9f}, {"commerce", 4.5f, 4.2f}};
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
    switch (t.use) {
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
    if (t.floors > 0 && style != S::Church && style != S::Metal && height / t.floors > 2.2 && height / t.floors < 5.5) out.storeys = t.floors;
    out.shops = style == S::Shop || (out.storeys >= 3 && (style == S::Haussmann || style == S::Brownstone || style == S::JapanFlats ? chance(seed, 3) < 0.55 : flats && chance(seed, 3) < 0.22));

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
    switch (style) {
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
        cover = style == S::Haussmann ? RoofMaterial::Zinc : flats || style == S::Metal || style == S::Shop ? RoofMaterial::Concrete : land == Land::Brittany || land == Land::Britain || land == Land::Japan ? RoofMaterial::Slate : america ? RoofMaterial::Other : RoofMaterial::Tile;
    if (cover == RoofMaterial::Tile) { if (land == Land::South || land == Land::Italy || land == Land::Iberia) tint(out.roof, kCanal, seed, 20); else tint(out.roof, kTile, seed, 20); }
    else if (cover == RoofMaterial::Slate) tint(out.roof, kSlate, seed, 20);
    else if (cover == RoofMaterial::Zinc) tint(out.roof, kZinc, seed, 20);
    else if (cover == RoofMaterial::Concrete) tint(out.roof, kFlat, seed, 20);
    else tint(out.roof, kShingle, seed, 20);
    return out;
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
