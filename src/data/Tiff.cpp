/**
 * @file
 * @brief Lecteur GeoTIFF intégré.
 *
 * Gère TIFF et BigTIFF, les tuiles et les bandes, les aperçus internes, l'absence de compression, LZW et Deflate,
 * les prédicteurs 1 à 3, les entiers et les flottants.
 */
#include "Raster.h"
#include <QCoreApplication>
#include <QCache>
#include <QFile>
#include <QMap>
#include <algorithm>
#include <cstring>

namespace gf {
namespace {

/** @brief Taille du cache de blocs décodés, par fichier (octets). */
constexpr qsizetype kBlockCacheBytes = qsizetype(96) << 20;
/**
 * @brief Accès aux octets sans signe.
 *
 * @details Simple conversion de type : QByteArray expose des caractères signés, alors que le format TIFF se lit en
 * octets sans signe.
 *
 * @param b tableau d'octets
 * @return l'adresse du premier octet
 */
const quint8* raw(const QByteArray& b) { return reinterpret_cast<const quint8*>(b.constData()); }

/** @brief Taille maximale d'un bloc décodé (octets). */
constexpr quint64 kMaxBlockBytes = quint64(256) << 20;

/** @brief Description d'une image du fichier (répertoire TIFF). */
struct Ifd {
    quint32 w = 0, h = 0, blockW = 0, blockH = 0, bits = 1, spp = 1, format = 1;
    quint32 compression = 1, photometric = 1, planar = 1, predictor = 1, subfile = 0;
    bool tiled = false, alpha = false;
    QList<quint64> offsets, sizes;
    QList<quint16> palette;
};

/** @brief Fichier GeoTIFF ouvert. */
class TiffFile final : public RasterFile {
public:
    /**
     * @brief Lit les répertoires et le géoréférencement.
     *
     * @param o informations complémentaires
     * @param[out] error raison de l'échec
     * @return faux si le fichier n'est pas géré
     */
    bool open(const RasterOptions& o, QString& error);
    /** @brief Donne le contenu du fichier au lieu de son chemin, à appeler avant open(). */
    void setData(const QByteArray& data) { m_data = data; }
    /**
     * @brief Lit une fenêtre d'un niveau de résolution.
     *
     * @param level niveau, 0 pour la pleine résolution
     * @param x première colonne
     * @param y première ligne
     * @param w largeur (pixels)
     * @param h hauteur (pixels)
     * @param[out] out valeurs, canaux entrelacés
     * @return faux si la fenêtre dépasse du niveau ou si la lecture échoue
     */
    bool read(int level, int x, int y, int w, int h, float* out) override;

private:
    /** @brief Étiquettes d'un répertoire, converties en double. */
    using Tags = QMap<int, QList<double>>;
    using Block = QByteArray;   // partage implicite : une copie ne duplique pas les données
    /**
     * @brief Lit une zone du fichier.
     *
     * @param off position (octets)
     * @param n taille (octets)
     * @param[out] out octets lus
     * @return faux si la zone dépasse du fichier
     */
    bool bytes(quint64 off, quint64 n, QByteArray& out);
    /**
     * @brief Lit un entier dans l'ordre des octets du fichier.
     *
     * @details Assemble les octets un par un avec des décalages, dans un sens ou dans l'autre selon la signature
     * du fichier. Fonctionne sans contrainte d'alignement.
     *
     * @param p adresse du premier octet
     * @param n taille (octets)
     * @return la valeur
     */
    quint64 uintAt(const quint8* p, int n) const {
        quint64 v = 0;
        for (int i = 0; i < n; ++i) v |= quint64(p[i]) << (8 * (m_big ? n - 1 - i : i));
        return v;
    }
    /**
     * @brief Lit un répertoire TIFF.
     *
     * @param off position du répertoire
     * @param[out] tags étiquettes utiles
     * @param[out] ascii texte de l'étiquette « pas de donnée »
     * @param[out] next position du répertoire suivant, ou 0
     * @return faux si le répertoire est corrompu
     */
    bool parseIfd(quint64 off, Tags& tags, QByteArray& ascii, quint64& next);
    /**
     * @brief Vérifie et interprète les étiquettes d'un répertoire.
     *
     * @param t étiquettes
     * @param[out] d description de l'image
     * @param[out] error raison du refus
     * @return faux si l'image n'est pas gérée
     */
    static bool toIfd(const Tags& t, Ifd& d, QString& error);
    /**
     * @brief Bloc décodé, pris dans le cache si possible.
     *
     * @param level niveau de résolution
     * @param index indice du bloc
     * @return les octets du bloc, ou un tableau vide en cas d'échec
     */
    Block block(int level, quint32 index);
    /**
     * @brief Lit et décompresse un bloc.
     *
     * @param d description de l'image
     * @param index indice du bloc
     * @return les octets du bloc, dans l'ordre de la machine, ou un tableau vide en cas d'échec
     */
    Block decode(const Ifd& d, quint32 index);
    /**
     * @brief Convertit une valeur en flottant.
     *
     * @param p adresse de la valeur
     * @param bits taille (bits)
     * @param format 1 entier sans signe, 2 entier signé, 3 flottant
     * @return la valeur
     */
    static float sample(const quint8* p, quint32 bits, quint32 format);

    QFile m_file;
    QByteArray m_data;   ///< Contenu, si le fichier vient du réseau
    QMutex m_fileLock, m_cacheLock;
    quint64 m_size = 0;
    bool m_big = false, m_bigTiff = false;
    QList<Ifd> m_ifds;
    QCache<quint64, Block> m_cache{kBlockCacheBytes};   // les blocs les plus anciens sortent d'eux-mêmes
};

/**
 * @brief Lit une zone du fichier.
 *
 * @details Vérifie d'abord que la zone est dans le fichier, sans risque de débordement, puis se positionne et lit
 * sous verrou, car plusieurs threads partagent le même descripteur.
 *
 * @param off position (octets)
 * @param n taille (octets)
 * @param[out] out octets lus
 * @return faux si la zone dépasse du fichier
 */
bool TiffFile::bytes(quint64 off, quint64 n, QByteArray& out) {
    if (off > m_size || n > m_size - off) return false;
    if (!n) { out.clear(); return true; }
    if (!m_data.isEmpty()) { out = m_data.mid(qsizetype(off), qsizetype(n)); return true; }
    QMutexLocker g(&m_fileLock);
    if (!m_file.seek(qint64(off))) return false;
    out = m_file.read(qint64(n));
    return quint64(out.size()) == n;
}

/**
 * @brief Lit un répertoire TIFF.
 *
 * @details Lit le nombre d'étiquettes, puis chacune d'elles. Une valeur courte se trouve dans l'étiquette
 * elle-même, une valeur longue à la position qu'elle indique. Les étiquettes utiles sont converties en double
 * selon leur type ; les autres sont ignorées. Les tailles sont bornées pour résister à un fichier corrompu.
 *
 * @param off position du répertoire
 * @param[out] tags étiquettes utiles
 * @param[out] ascii texte de l'étiquette « pas de donnée »
 * @param[out] next position du répertoire suivant, ou 0
 * @return faux si le répertoire est corrompu
 */
bool TiffFile::parseIfd(quint64 off, Tags& tags, QByteArray& ascii, quint64& next) {
    const int cs = m_bigTiff ? 8 : 2, es = m_bigTiff ? 20 : 12, os = m_bigTiff ? 8 : 4;
    QByteArray b, v;
    if (!bytes(off, quint64(cs), b)) return false;
    const quint64 count = uintAt(raw(b), cs);
    if (count > 4096 || !bytes(off + quint64(cs), count * quint64(es) + quint64(os), b)) return false;
    next = uintAt(raw(b) + count * quint64(es), os);
    static const int sizes[] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4, 0, 0, 8, 8, 8};
    for (quint64 i = 0; i < count; ++i) {
        const quint8* e = raw(b) + i * quint64(es);
        const int tag = int(uintAt(e, 2)), type = int(uintAt(e + 2, 2));
        const quint64 n = uintAt(e + 4, os);
        if (type < 1 || type > 18 || !sizes[type]) continue;
        const quint64 sz = quint64(sizes[type]);
        if (n > m_size / sz) return false;
        const quint8* p = e + 4 + os;
        if (n * sz > quint64(os)) {
            if (!bytes(uintAt(p, os), n * sz, v)) return false;
            p = raw(v);
        }
        if (tag == 42113 && type == 2) { ascii = QByteArray(reinterpret_cast<const char*>(p), qsizetype(n)); continue; }
        if (tag > 700 && tag != 33550 && tag != 33922 && tag != 34264 && tag != 34735) continue;
        QList<double>& d = tags[tag];
        d.resize(qsizetype(n));
        for (quint64 k = 0; k < n; ++k, p += sz) {
            const quint64 u = uintAt(p, int(sz));
            if (type == 12) std::memcpy(&d[k], &u, 8);
            else if (type == 11) { const quint32 u4 = quint32(u); float f; std::memcpy(&f, &u4, 4); d[k] = double(f); }
            else if (type == 5) { const double q = double(uintAt(p + 4, 4)); d[k] = q != 0 ? double(uintAt(p, 4)) / q : 0; }
            else d[k] = double(u);
        }
    }
    return true;
}

/**
 * @brief Vérifie et interprète les étiquettes d'un répertoire.
 *
 * @details Extrait les dimensions, l'organisation en tuiles ou en bandes, la compression et le type des valeurs,
 * avec les valeurs par défaut du format. Refuse ensuite ce qui n'est pas géré et vérifie que la table des blocs
 * est complète et que leur taille reste raisonnable.
 *
 * @param t étiquettes
 * @param[out] d description de l'image
 * @param[out] error raison du refus
 * @return faux si l'image n'est pas gérée
 */
bool TiffFile::toIfd(const Tags& t, Ifd& d, QString& error) {
    auto num = [&](int tag, double def) { const auto i = t.find(tag); return i == t.end() || i->isEmpty() ? def : i->at(0); };
    auto list = [&](int tag) {
        QList<quint64> r;
        const auto i = t.find(tag);
        if (i != t.end()) for (double v : *i) r.push_back(quint64(v));
        return r;
    };
    d.w = quint32(num(256, 0)); d.h = quint32(num(257, 0));
    d.bits = quint32(num(258, 1)); d.compression = quint32(num(259, 1)); d.photometric = quint32(num(262, 1));
    d.spp = quint32(num(277, 1)); d.planar = quint32(num(284, 1)); d.predictor = quint32(num(317, 1));
    d.format = quint32(num(339, 1)); d.subfile = quint32(num(254, 0));
    d.tiled = t.contains(322);
    if (d.tiled) {
        d.blockW = quint32(num(322, 0)); d.blockH = quint32(num(323, 0));
        d.offsets = list(324); d.sizes = list(325);
    } else {
        d.blockW = d.w; d.blockH = qMin(d.h, quint32(qMin(num(278, 4294967295.0), 4294967295.0)));
        d.offsets = list(273); d.sizes = list(279);
    }
    if (!d.w || !d.h || d.w > 1u << 30 || d.h > 1u << 30 || !d.blockW || !d.blockH || !d.spp || d.spp > 64) { error = QCoreApplication::translate("Engine", "structure TIFF invalide"); return false; }
    const auto bps = t.find(258);
    if (bps != t.end()) for (double b : *bps) if (b != d.bits) { error = QCoreApplication::translate("Engine", "profondeurs de canaux différentes"); return false; }
    if (d.bits != 8 && d.bits != 16 && d.bits != 32 && d.bits != 64) { error = QCoreApplication::translate("Engine", "%1 bits par canal non géré").arg(d.bits); return false; }
    if (d.format < 1 || d.format > 3 || (d.format == 3 && d.bits < 32)) { error = QCoreApplication::translate("Engine", "type de valeurs non géré"); return false; }
    if (d.compression != 1 && d.compression != 5 && d.compression != 8 && d.compression != 32946) {
        error = QCoreApplication::translate("Engine", "compression TIFF %1 non gérée par le lecteur intégré").arg(d.compression); return false;
    }
    if (d.predictor < 1 || d.predictor > 3 || (d.predictor == 3 && d.format != 3)) { error = QCoreApplication::translate("Engine", "prédicteur TIFF non géré"); return false; }
    const quint64 nx = (quint64(d.w) + d.blockW - 1) / d.blockW, ny = (quint64(d.h) + d.blockH - 1) / d.blockH;
    const quint64 need = nx * ny * (d.planar == 2 ? d.spp : 1);
    if (quint64(d.offsets.size()) < need || quint64(d.sizes.size()) < need) { error = QCoreApplication::translate("Engine", "table de blocs incomplète"); return false; }
    const quint64 raw = quint64(d.blockW) * d.blockH * (d.bits / 8) * (d.planar == 2 ? 1 : d.spp);
    if (raw > kMaxBlockBytes) { error = QCoreApplication::translate("Engine", "blocs trop grands (réécrire le fichier en tuiles)"); return false; }
    if (d.photometric == 3) for (quint64 v : list(320)) d.palette.push_back(quint16(v));
    if (d.photometric == 3 && (d.bits != 8 || d.spp != 1 || d.palette.size() < 768)) { error = QCoreApplication::translate("Engine", "palette non gérée"); return false; }
    const auto extra = list(338);
    d.alpha = !extra.isEmpty() && (extra[0] == 1 || extra[0] == 2);
    return true;
}

/**
 * @brief Lit les répertoires et le géoréférencement.
 *
 * @details Lit la signature, qui donne l'ordre des octets et distingue TIFF de BigTIFF, puis suit la chaîne des
 * répertoires. Le premier est l'image principale ; les suivants sont gardés s'ils sont des aperçus de même format,
 * de plus en plus petits. Le géoréférencement vient d'une matrice, ou d'un point de calage et d'une échelle ; un
 * décalage d'un demi-pixel est appliqué si les coordonnées visent le centre des pixels. Le code EPSG est lu dans
 * les clés GeoTIFF.
 *
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return faux si le fichier n'est pas géré
 */
bool TiffFile::open(const RasterOptions& o, QString& error) {
    m_file.setFileName(path);
    if (m_data.isEmpty() && !m_file.open(QIODevice::ReadOnly)) { error = QCoreApplication::translate("Engine", "fichier illisible"); return false; }
    m_size = quint64(m_data.isEmpty() ? m_file.size() : m_data.size());
    QByteArray h;
    if (!bytes(0, 8, h) || !(h.startsWith("II") || h.startsWith("MM"))) { error = QCoreApplication::translate("Engine", "ce n'est pas un fichier TIFF"); return false; }
    m_big = h[0] == 'M';
    const quint64 magic = uintAt(raw(h) + 2, 2);
    if (magic != 42 && magic != 43) { error = QCoreApplication::translate("Engine", "ce n'est pas un fichier TIFF"); return false; }
    m_bigTiff = magic == 43;
    quint64 off = uintAt(raw(h) + 4, 4);
    if (m_bigTiff) { if (!bytes(8, 8, h)) { error = QCoreApplication::translate("Engine", "BigTIFF tronqué"); return false; } off = uintAt(raw(h), 8); }

    Tags main;
    QByteArray nodataText;
    for (int i = 0; off && i < 64; ++i) {
        Tags t;
        QByteArray ascii;
        quint64 next = 0;
        if (!parseIfd(off, t, ascii, next)) { error = QCoreApplication::translate("Engine", "répertoire TIFF corrompu"); return false; }
        Ifd d;
        QString why;
        const bool ok = toIfd(t, d, why);
        if (i == 0) {
            if (!ok) { error = why; return false; }
            m_ifds.push_back(std::move(d));
            main = std::move(t);
            nodataText = ascii;
        } else if (ok && (d.subfile & 1) && !(d.subfile & 4) && d.spp == m_ifds[0].spp && d.bits == m_ifds[0].bits && d.w < m_ifds.last().w) {
            m_ifds.push_back(std::move(d));   // aperçu interne
        }
        off = next;
    }
    if (m_ifds.isEmpty()) { error = QCoreApplication::translate("Engine", "aucune image"); return false; }
    for (const Ifd& d : m_ifds) levels.push_back({int(d.w), int(d.h)});
    const Ifd& d = m_ifds[0];
    format = QStringLiteral("GeoTIFF");
    is8bit = d.bits == 8 && d.format == 1;
    colors = d.photometric == 3 || d.spp >= 3 ? 3 : 1;
    alpha = d.photometric != 3 && d.alpha && (d.spp == 2 || d.spp == 4);

    const auto readNodata = [&] {
        if (nodataText.isEmpty()) return;
        // Le texte TIFF se termine par un zéro ; la lecture ne dépend pas de la langue du système.
        const qsizetype zero = nodataText.indexOf('\0');
        nodata = (zero < 0 ? nodataText : nodataText.left(zero)).toDouble(&hasNodata);
    };
    if (!m_data.isEmpty()) { readNodata(); return true; }

    // Géoréférencement.
    const auto &scale = main[33550], &tie = main[33922], &mat = main[34264], &keys = main[34735];
    if (mat.size() >= 16) { const double g[6] = {mat[3], mat[0], mat[1], mat[7], mat[4], mat[5]}; std::copy(g, g + 6, geo); }
    else if (scale.size() >= 2 && tie.size() >= 6) {
        const double g[6] = {tie[3] - tie[0] * scale[0], scale[0], 0, tie[4] + tie[1] * scale[1], 0, -scale[1]};
        std::copy(g, g + 6, geo);
    } else { error = QCoreApplication::translate("Engine", "pas de géoréférencement dans le fichier"); return false; }
    int model = 0, code = 0;
    for (qsizetype i = 4; i + 3 < keys.size(); i += 4) {
        const int key = int(keys[i]), loc = int(keys[i + 1]), val = int(keys[i + 3]);
        if (loc) continue;
        if (key == 1024) model = val;
        if (key == 1025 && val == 2) { geo[0] -= 0.5 * (geo[1] + geo[2]); geo[3] -= 0.5 * (geo[4] + geo[5]); }   // valeurs au centre des pixels
        if (key == 2048 && !code) code = val;
        if (key == 3072) code = val;
    }
    (void)model;
    epsg = o.epsg ? o.epsg : code;
    if (!epsg || epsg == 32767) { error = QCoreApplication::translate("Engine", "système de coordonnées absent du fichier"); return false; }
    if (!Projection::fromEpsg(epsg, m_proj)) { error = QCoreApplication::translate("Engine", "EPSG:%1 non géré par le lecteur intégré").arg(epsg); return false; }
    if (o.hasNodata) { hasNodata = true; nodata = o.nodata; }
    else readNodata();
    return true;
}

/**
 * @brief Convertit une valeur en flottant.
 *
 * @details Copie les octets dans une variable du bon type, choisie selon le format et la taille, puis la convertit
 * en flottant. La copie évite les accès mal alignés.
 *
 * @param p adresse de la valeur
 * @param bits taille (bits)
 * @param format 1 entier sans signe, 2 entier signé, 3 flottant
 * @return la valeur
 */
float TiffFile::sample(const quint8* p, quint32 bits, quint32 format) {
    // Les octets sont déjà dans l'ordre de la machine (petit-boutiste).
    auto as = [p](auto v) { std::memcpy(&v, p, sizeof v); return float(v); };
    if (format == 3) return bits == 32 ? as(0.f) : as(0.0);
    if (format == 2) return bits == 8 ? as(qint8(0)) : bits == 16 ? as(qint16(0)) : bits == 32 ? as(qint32(0)) : as(qint64(0));
    return bits == 8 ? as(quint8(0)) : bits == 16 ? as(quint16(0)) : bits == 32 ? as(quint32(0)) : as(quint64(0));
}

/**
 * @brief Lit et décompresse un bloc.
 *
 * @details Lit le bloc et le décompresse dans un tampon de taille fixe. Le prédicteur est ensuite annulé : le 2
 * stocke des différences entre pixels voisins, le 3 regroupe en plus les octets des flottants par poids. Les
 * octets sont enfin remis dans l'ordre de la machine. Un bloc de taille nulle est rempli de zéros.
 *
 * @param d description de l'image
 * @param index indice du bloc
 * @return les octets du bloc, dans l'ordre de la machine, ou un tableau vide en cas d'échec
 */
TiffFile::Block TiffFile::decode(const Ifd& d, quint32 index) {
    const quint32 spp = d.planar == 2 ? 1 : d.spp, bs = d.bits / 8;
    const size_t row = qsizetype(d.blockW) * spp * bs, full = row * d.blockH;
    QByteArray out(qsizetype(full), '\0');
    quint8* px = reinterpret_cast<quint8*>(out.data());
    if (!d.sizes[index]) return out;   // bloc creux
    QByteArray in;
    if (!bytes(d.offsets[index], d.sizes[index], in)) return {};
    long got;
    if (d.compression == 1) {
        got = long(qMin(size_t(in.size()), full));
        std::memcpy(px, in.constData(), qsizetype(got));
    } else got = d.compression == 5 ? decodeLzw(raw(in), qsizetype(in.size()), px, full) : inflateZlib(raw(in), qsizetype(in.size()), px, full);
    if (got < 0) return {};

    if (d.predictor == 3) {
        // Octets regroupés par poids, le plus fort d'abord, puis différenciés.
        QByteArray line(qsizetype(row), '\0');
        quint8* tmp = reinterpret_cast<quint8*>(line.data());
        const size_t n = qsizetype(d.blockW) * spp;
        for (quint32 y = 0; y < d.blockH; ++y) {
            quint8* r = px + y * row;
            for (size_t i = spp; i < row; ++i) r[i] = quint8(r[i] + r[i - spp]);
            for (size_t i = 0; i < n; ++i)
                for (quint32 b = 0; b < bs; ++b) tmp[i * bs + (bs - 1 - b)] = r[b * n + i];
            std::memcpy(r, tmp, row);
        }
        return out;
    }
    if (m_big && bs > 1)
        for (size_t i = 0; i + bs <= full; i += bs) std::reverse(px + i, px + i + bs);
    if (d.predictor == 2) {
        auto undo = [&](auto type) {
            using T = decltype(type);
            const size_t n = qsizetype(d.blockW) * spp;
            for (quint32 y = 0; y < d.blockH; ++y) {
                quint8* r = px + y * row;
                for (size_t i = spp; i < n; ++i) {
                    T a, b;
                    std::memcpy(&a, r + i * sizeof(T), sizeof(T));
                    std::memcpy(&b, r + (i - spp) * sizeof(T), sizeof(T));
                    a = T(a + b);
                    std::memcpy(r + i * sizeof(T), &a, sizeof(T));
                }
            }
        };
        if (bs == 1) undo(quint8(0)); else if (bs == 2) undo(quint16(0)); else if (bs == 4) undo(quint32(0)); else undo(quint64(0));
    }
    return out;
}

/**
 * @brief Bloc décodé, pris dans le cache si possible.
 *
 * @details Cherche le bloc dans un cache QCache protégé par un verrou. S'il manque, le décode hors verrou pour ne
 * pas bloquer les autres threads, puis l'ajoute. Deux threads peuvent décoder le même bloc en même temps, sans
 * conséquence sur le résultat. QCache évince seul les blocs les plus anciens.
 *
 * @param level niveau de résolution
 * @param index indice du bloc
 * @return les octets du bloc, ou un tableau vide en cas d'échec
 */
TiffFile::Block TiffFile::block(int level, quint32 index) {
    const quint64 key = (quint64(level) << 32) | index;
    {
        const QMutexLocker g(&m_cacheLock);
        if (const Block* b = m_cache.object(key)) return *b;
    }
    const Block b = decode(m_ifds[level], index);   // hors verrou : c'est la partie longue
    if (b.isEmpty()) return b;
    const QMutexLocker g(&m_cacheLock);
    m_cache.insert(key, new Block(b), b.size());
    return b;
}

/**
 * @brief Lit une fenêtre d'un niveau de résolution.
 *
 * @details Parcourt les blocs qui touchent la fenêtre et copie la partie commune, canal par canal. Gère les canaux
 * entrelacés ou rangés en plans séparés, et remplace les indices d'une image à palette par leurs trois couleurs.
 *
 * @param level niveau, 0 pour la pleine résolution
 * @param x première colonne
 * @param y première ligne
 * @param w largeur (pixels)
 * @param h hauteur (pixels)
 * @param[out] out valeurs, canaux entrelacés
 * @return faux si la fenêtre dépasse du niveau ou si la lecture échoue
 */
bool TiffFile::read(int level, int x, int y, int w, int h, float* out) {
    if (level < 0 || level >= int(m_ifds.size())) return false;
    const Ifd& d = m_ifds[level];
    if (x < 0 || y < 0 || w < 1 || h < 1 || quint64(x) + quint64(w) > d.w || quint64(y) + quint64(h) > d.h) return false;
    const int nc = channels(), bw = int(d.blockW), bh = int(d.blockH);
    const quint32 nx = (d.w + d.blockW - 1) / d.blockW, ny = (d.h + d.blockH - 1) / d.blockH, bs = d.bits / 8;
    const bool planar = d.planar == 2, pal = d.photometric == 3;
    for (int by = y / bh; by <= (y + h - 1) / bh; ++by)
        for (int bx = x / bw; bx <= (x + w - 1) / bw; ++bx) {
            const quint32 index = quint32(by) * nx + quint32(bx);
            const int x0 = qMax(x, bx * bw), x1 = int(qMin(qint64(x) + w, (qint64(bx) + 1) * bw));
            const int y0 = qMax(y, by * bh), y1 = int(qMin(qint64(y) + h, (qint64(by) + 1) * bh));
            for (int c = 0; c < (pal ? 1 : nc); ++c) {
                const quint32 band = c < colors ? quint32(c) : d.spp - 1;   // l'alpha est le dernier canal
                const Block b = block(level, planar ? index + band * nx * ny : index);
                if (b.isEmpty()) return false;
                const quint32 stride = planar ? 1 : d.spp, shift = planar ? 0 : band;
                for (int py = y0; py < y1; ++py) {
                    const quint8* s = raw(b) + (qsizetype(py - by * bh) * qsizetype(bw) + qsizetype(x0 - bx * bw)) * stride * bs + shift * bs;
                    float* o = out + (qsizetype(py - y) * qsizetype(w) + qsizetype(x0 - x)) * qsizetype(nc) + c;
                    for (int px = x0; px < x1; ++px, s += stride * bs, o += nc) {
                        if (pal) for (int k = 0; k < 3; ++k) o[k] = float(d.palette[qsizetype(k) * 256 + *s] >> 8);
                        else *o = sample(s, d.bits, d.format);
                    }
                }
            }
        }
    return true;
}

} // namespace

/**
 * @brief Ouvre un GeoTIFF avec le lecteur intégré.
 *
 * @details Crée l'objet, lui donne son chemin et tente l'ouverture. En cas d'échec, l'objet est détruit
 * automatiquement.
 *
 * @param path chemin du fichier
 * @param o informations complémentaires
 * @param[out] error raison de l'échec
 * @return le fichier ouvert, ou un pointeur nul
 */
QSharedPointer<RasterFile> openTiff(const QString& path, const RasterOptions& o, QString& error) {
    auto f = QSharedPointer<TiffFile>::create();
    f->path = path;
    if (!f->open(o, error)) return nullptr;
    return f;
}

QSharedPointer<RasterFile> openTiffData(const QByteArray& bytes, QString& error) {
    if (bytes.size() < 8) { error = QCoreApplication::translate("Engine", "ce n'est pas un fichier TIFF"); return nullptr; }
    auto f = QSharedPointer<TiffFile>::create();
    f->setData(bytes);
    if (!f->open({}, error)) return nullptr;
    return f;
}

} // namespace gf
