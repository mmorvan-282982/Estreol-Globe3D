/**
 * @file
 * @brief Décompression Deflate (RFC 1950 et 1951) et LZW version TIFF.
 *
 * Les entrées ne sont pas fiables : tous les accès sont bornés.
 */
#include "Raster.h"
#include <cstring>

namespace gf {
namespace {

/** @brief Lecture bit à bit d'un flux Deflate. */
struct Bits {
    const quint8* p; const quint8* end;
    quint32 buf = 0; int count = 0; bool bad = false;
    /**
     * @brief Lit un groupe de bits, poids faible en premier.
     *
     * @details Garde les bits déjà lus dans un entier et recharge un octet à la fois quand il en manque. La fin du
     * flux lève un indicateur au lieu de lire hors du tampon.
     *
     * @param n nombre de bits
     * @return la valeur ; 0, avec bad à vrai, si le flux est épuisé
     */
    int get(int n) {
        while (count < n) {
            if (p == end) { bad = true; return 0; }
            buf |= quint32(*p++) << count;
            count += 8;
        }
        const int v = int(buf & ((1u << n) - 1));
        buf >>= n; count -= n;
        return v;
    }
};

/** @brief Table de Huffman canonique. */
struct Huffman {
    quint16 count[16] = {}, symbol[288] = {};
    /**
     * @brief Construit la table à partir des longueurs de code.
     *
     * @details Compte les codes de chaque longueur, vérifie qu'ils ne dépassent pas la capacité de l'arbre, puis
     * range les symboles par longueur et par ordre croissant. C'est la forme canonique de Deflate : les longueurs
     * suffisent à retrouver les codes.
     *
     * @param len longueur de chaque symbole
     * @param n nombre de symboles
     * @return faux si les longueurs sont incohérentes
     */
    bool build(const quint8* len, int n) {
        std::memset(count, 0, sizeof count);
        for (int i = 0; i < n; ++i) ++count[len[i]];
        count[0] = 0;
        int left = 1;
        for (int l = 1; l < 16; ++l) { left = (left << 1) - count[l]; if (left < 0) return false; }
        quint16 offs[16] = {};
        for (int l = 1; l < 15; ++l) offs[l + 1] = quint16(offs[l] + count[l]);
        for (int i = 0; i < n; ++i) if (len[i]) symbol[offs[len[i]]++] = quint16(i);
        return true;
    }
    /**
     * @brief Décode un symbole.
     *
     * @details Lit le code bit par bit. À chaque longueur, compare le code au premier code de cette longueur et au
     * nombre de codes : s'il tombe dans l'intervalle, son rang donne le symbole. Au-delà de 15 bits, le flux est
     * invalide.
     *
     * @param b flux de bits
     * @return le symbole, ou -1 si le flux est invalide
     */
    int decode(Bits& b) const {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= b.get(1);
            if (b.bad) return -1;
            const int c = count[l];
            if (code - c < first) return symbol[index + code - first];
            index += c; first = (first + c) << 1; code <<= 1;
        }
        return -1;
    }
};

} // namespace

/**
 * @brief Décompresse un flux zlib (RFC 1950 et 1951), exposé pour les tests.
 *
 * @details Vérifie l'en-tête zlib, puis traite les blocs un à un. Un bloc non compressé est recopié. Un bloc
 * compressé utilise des tables fixes, ou des tables lues dans le flux et elles-mêmes compressées. Chaque symbole
 * est ensuite soit un octet, soit une longueur suivie d'une distance, qui recopie des octets déjà produits ; cette
 * distance est vérifiée. La somme de contrôle finale n'est pas vérifiée.
 *
 * @param in données compressées
 * @param n taille des données compressées (octets)
 * @param[out] out tampon de sortie
 * @param cap taille du tampon ; la décompression s'arrête quand il est plein
 * @return le nombre d'octets produits, ou -1 si le flux est invalide
 */
long inflateZlib(const quint8* in, size_t n, quint8* out, size_t cap) {
    if (n < 2 || (in[0] & 15) != 8 || ((in[0] << 8) | in[1]) % 31 || (in[1] & 32)) return -1;
    static const quint16 lbase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const quint8 lext[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const quint16 dbase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const quint8 dext[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    static const quint8 order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    Bits b{in + 2, in + n};
    size_t o = 0;
    for (int last = 0; !last;) {
        last = b.get(1);
        const int type = b.get(2);
        if (b.bad || type == 3) return -1;
        if (type == 0) {
            b.p -= b.count / 8; b.buf = 0; b.count = 0;
            if (b.end - b.p < 4) return -1;
            const size_t len = size_t(b.p[0] | (b.p[1] << 8));
            if (len != size_t(quint16(~(b.p[2] | (b.p[3] << 8))))) return -1;
            b.p += 4;
            if (size_t(b.end - b.p) < len) return -1;
            const size_t k = qMin(len, cap - o);
            std::memcpy(out + o, b.p, k);
            o += k; b.p += len;
            if (k < len) return long(o);
            continue;
        }
        Huffman lit, dist;
        quint8 len[320] = {};
        if (type == 1) {
            for (int i = 0; i < 288; ++i) len[i] = quint8(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            lit.build(len, 288);
            std::memset(len, 5, 30);
            dist.build(len, 30);
        } else {
            const int nl = b.get(5) + 257, nd = b.get(5) + 1, nc = b.get(4) + 4;
            if (b.bad || nl > 286 || nd > 30) return -1;
            for (int i = 0; i < nc; ++i) len[order[i]] = quint8(b.get(3));
            Huffman cl;
            if (b.bad || !cl.build(len, 19)) return -1;
            std::memset(len, 0, sizeof len);
            for (int i = 0; i < nl + nd;) {
                const int s = cl.decode(b);
                if (s < 0) return -1;
                if (s < 16) { len[i++] = quint8(s); continue; }
                if (s == 16 && i == 0) return -1;
                const quint8 v = s == 16 ? len[i - 1] : 0;
                int rep = s == 16 ? 3 + b.get(2) : s == 17 ? 3 + b.get(3) : 11 + b.get(7);
                if (b.bad || i + rep > nl + nd) return -1;
                while (rep--) len[i++] = v;
            }
            if (!lit.build(len, nl) || !dist.build(len + nl, nd)) return -1;
        }
        for (;;) {
            int s = lit.decode(b);
            if (s < 0) return -1;
            if (s == 256) break;
            if (s < 256) { if (o == cap) return long(o); out[o++] = quint8(s); continue; }
            s -= 257;
            if (s >= 29) return -1;
            int l = lbase[s] + b.get(lext[s]);
            const int d = dist.decode(b);
            if (d < 0 || d >= 30) return -1;
            const size_t back = size_t(dbase[d] + b.get(dext[d]));
            if (b.bad || back > o) return -1;
            while (l--) { if (o == cap) return long(o); out[o] = out[o - back]; ++o; }
        }
    }
    return long(o);
}

/**
 * @brief Décompresse un flux LZW, variante TIFF, exposé pour les tests.
 *
 * @details Lit des codes de 9 à 12 bits, poids fort en premier. Au lieu de stocker les séquences du dictionnaire,
 * chaque entrée note la position et la longueur d'une séquence déjà écrite dans la sortie. Une nouvelle entrée
 * vaut la séquence précédente plus un octet, qui se trouve juste après elle. Le code 256 vide le dictionnaire, le
 * code 257 termine le flux. La largeur des codes augmente un cran plus tôt que dans GIF, comme le veut le format
 * TIFF.
 *
 * @param in données compressées
 * @param n taille des données compressées (octets)
 * @param[out] out tampon de sortie
 * @param cap taille du tampon ; la décompression s'arrête quand il est plein
 * @return le nombre d'octets produits, ou -1 si le flux est invalide
 */
long decodeLzw(const quint8* in, size_t n, quint8* out, size_t cap) {
    // Chaque code désigne une séquence déjà écrite dans la sortie.
    QList<quint32> starts(4097), lengths(4097);
    quint32 *pos = starts.data(), *len = lengths.data();
    quint32 buf = 0;
    int bits = 0, width = 9, next = 258, prev = -1;
    size_t o = 0, i = 0;
    for (;;) {
        while (bits < width) {
            if (i == n) return long(o);
            buf = (buf << 8) | in[i++];
            bits += 8;
        }
        const int code = int((buf >> (bits - width)) & ((1u << width) - 1));
        bits -= width;
        if (code == 257) return long(o);
        if (code == 256) { width = 9; next = 258; prev = -1; continue; }
        const size_t start = o;
        if (code < 256) {
            if (o == cap) return long(o);
            out[o++] = quint8(code);
        } else {
            size_t from, l;
            if (code < next) { from = pos[size_t(code)]; l = len[size_t(code)]; }
            else if (code == next && prev >= 0) { from = pos[4096]; l = len[4096] + 1; }   // séquence précédente + son 1er octet
            else return -1;
            for (size_t k = 0; k < l; ++k) { if (o == cap) return long(o); out[o] = out[from + k]; ++o; }
        }
        if (prev >= 0 && next < 4096) {
            // Nouvelle entrée : séquence précédente suivie du premier octet courant (contigus).
            pos[size_t(next)] = pos[4096];
            len[size_t(next)] = len[4096] + 1;
            ++next;
        }
        pos[4096] = quint32(start);
        len[4096] = quint32(o - start);
        prev = code;
        width = next >= 2047 ? 12 : next >= 1023 ? 11 : next >= 511 ? 10 : 9;
    }
}

} // namespace gf
