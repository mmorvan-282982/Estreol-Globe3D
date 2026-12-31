/**
 * @file
 * @brief Lecture des tuiles vectorielles : format Protocol Buffers et géométries, communs aux bâtiments et à la végétation.
 */
#pragma once
#include "VectorTile.h"
#include <cstring>

namespace gf {

/** @brief Lecteur de messages Protocol Buffers ; passe en erreur au moindre débordement. */
struct Pbf {
    const quint8* p; const quint8* end;   ///< Position courante et fin
    bool bad = false;   ///< Vrai après une lecture impossible
    quint32 field = 0, wire = 0;   ///< Numéro et type du champ courant

    /**
     * @brief Lit un entier de longueur variable.
     *
     * @details Chaque octet porte 7 bits, le bit de poids fort annonce une suite.
     *
     * @return la valeur, 0 en cas d'erreur
     */
    quint64 varint() {
        quint64 v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= end) break;
            const quint8 b = *p++;
            v |= quint64(b & 127) << shift;
            if (!(b & 128)) return v;
        }
        bad = true;
        return 0;
    }
    /**
     * @brief Passe au champ suivant.
     *
     * @details Lit l'étiquette, qui réunit le numéro du champ et son type.
     *
     * @return faux à la fin ou en cas d'erreur
     */
    bool next() {
        if (bad || p >= end) return false;
        const quint64 tag = varint();
        field = quint32(tag >> 3);
        wire = quint32(tag & 7);
        return !bad;
    }
    /**
     * @brief Ouvre un champ de longueur explicite.
     *
     * @details Avance après le champ et rend un lecteur limité à son contenu.
     *
     * @return un lecteur du contenu, vide en cas d'erreur
     */
    Pbf bytes() {
        const quint64 n = varint();
        if (bad || n > quint64(end - p)) { bad = true; return {p, p}; }
        const Pbf inner{p, p + n};
        p += n;
        return inner;
    }
    /**
     * @brief Saute le champ courant.
     *
     * @details La taille à sauter dépend du type ; un type inconnu est une erreur.
     */
    void skip() {
        const qsizetype n = wire == 1 ? 8 : wire == 5 ? 4 : 0;
        if (wire == 0) varint();
        else if (wire == 2) bytes();
        else if (n && end - p >= n) p += n;
        else bad = true;
    }
    /**
     * @brief Compare le contenu à un nom.
     *
     * @details Compare la longueur, puis les octets.
     *
     * @param name nom cherché
     * @return vrai s'ils sont égaux et non vides
     */
    bool is(const QByteArray& name) const {
        return !name.isEmpty() && end - p == name.size() && std::memcmp(p, name.constData(), size_t(name.size())) == 0;
    }
};

/**
 * @brief Décompresse une réponse gzip que le réseau n'a pas déjà décompressée.
 *
 * @param in réponse complète
 * @return les octets décompressés, ou un tableau vide en cas d'erreur
 */
QByteArray gunzip(const QByteArray& in);
/**
 * @brief Lit les contours d'un élément.
 *
 * @param g champ de géométrie
 * @param[out] rings contours d'au moins trois points
 * @return faux si la géométrie est illisible
 */
bool readRings(Pbf g, QList<QList<RingPoint>>& rings);

} // namespace gf
