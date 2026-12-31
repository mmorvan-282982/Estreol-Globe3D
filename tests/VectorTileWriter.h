/**
 * @file
 * @brief Écriture de tuiles vectorielles minimales, pour les tests.
 */
#pragma once
#include "data/VectorTile.h"
#include <cstring>

/** @brief Fabrique une tuile avec une couche de polygones. */
class VectorTileWriter {
public:
    /** @brief Attribut d'un élément : un nombre, ou un texte. */
    struct Tag {
        const char* key;
        double value = 0;
        const char* text = nullptr;   ///< Prioritaire sur le nombre s'il est donné
    };
    /**
     * @brief Ajoute un polygone.
     *
     * @details Code les contours en écarts zigzag, puis les attributs sous forme de couples d'indices.
     *
     * @param rings contours : l'extérieur horaire à l'écran, les trous antihoraires
     * @param tags attributs
     */
    void polygon(const QList<QList<gf::RingPoint>>& rings, const QList<Tag>& tags) {
        QByteArray geometry, pairs, feature;
        int x = 0, y = 0;
        const auto move = [&](const gf::RingPoint& p) {
            const int nx = int(p.x), ny = int(p.y);
            varint(geometry, zigzag(nx - x));
            varint(geometry, zigzag(ny - y));
            x = nx;
            y = ny;
        };
        for (const QList<gf::RingPoint>& r : rings) {
            varint(geometry, 1 | (1 << 3));
            move(r[0]);
            varint(geometry, 2 | (quint64(r.size() - 1) << 3));
            for (qsizetype i = 1; i < r.size(); ++i) move(r[i]);
            varint(geometry, 7 | (1 << 3));
        }
        attributes(pairs, tags);
        field(feature, 2, pairs);
        varint(feature, 3 << 3);
        varint(feature, 3);
        field(feature, 4, geometry);
        field(m_features, 2, feature);
    }
    /**
     * @brief Ajoute une ligne brisée.
     *
     * @param points sommets
     * @param tags attributs
     */
    void line(const QList<gf::RingPoint>& points, const QList<Tag>& tags) {
        QByteArray geometry, pairs, feature;
        int x = 0, y = 0;
        for (qsizetype i = 0; i < points.size(); ++i) {
            if (i < 2) varint(geometry, i ? 2 | (quint64(points.size() - 1) << 3) : 1 | (1 << 3));
            varint(geometry, zigzag(int(points[i].x) - x));
            varint(geometry, zigzag(int(points[i].y) - y));
            x = int(points[i].x);
            y = int(points[i].y);
        }
        attributes(pairs, tags);
        field(feature, 2, pairs);
        varint(feature, 3 << 3);
        varint(feature, 2);
        field(feature, 4, geometry);
        field(m_features, 2, feature);
    }
    /**
     * @brief Termine la tuile.
     *
     * @details Place les noms et les valeurs après les éléments, ordre permis par le format et utilisé par les serveurs.
     *
     * @param name nom de la couche
     * @return la tuile
     */
    QByteArray tile(const char* name) const {
        QByteArray layer, out;
        field(layer, 1, QByteArray(name));
        layer.append(m_features).append(m_attributes);
        varint(layer, 5 << 3);
        varint(layer, 4096);
        field(out, 3, layer);
        return out;
    }

private:
    /** @brief Écrit les attributs d'un élément et leurs couples d'indices. */
    void attributes(QByteArray& pairs, const QList<Tag>& tags) {
        for (const Tag& t : tags) {
            varint(pairs, quint64(m_count));
            varint(pairs, quint64(m_count++));
            field(m_attributes, 3, QByteArray(t.key));
            QByteArray value(9, char((3 << 3) | 1));
            std::memcpy(value.data() + 1, &t.value, 8);
            if (t.text) { value = {}; field(value, 1, QByteArray(t.text)); }
            field(m_attributes, 4, value);
        }
    }
    static quint64 zigzag(int v) { return v < 0 ? quint64(-qint64(v)) * 2 - 1 : quint64(v) * 2; }   ///< Entier signé vers non signé
    /**
     * @brief Écrit un entier de longueur variable.
     *
     * @details Sept bits par octet, du poids faible au poids fort.
     *
     * @param[in,out] out destination
     * @param v valeur
     */
    static void varint(QByteArray& out, quint64 v) {
        for (; v > 127; v >>= 7) out.append(char(v | 128));
        out.append(char(v));
    }
    /**
     * @brief Écrit un champ de longueur explicite.
     *
     * @details Étiquette, longueur, puis contenu.
     *
     * @param[in,out] out destination
     * @param number numéro du champ
     * @param bytes contenu
     */
    static void field(QByteArray& out, int number, const QByteArray& bytes) {
        varint(out, quint64(number << 3 | 2));
        varint(out, quint64(bytes.size()));
        out.append(bytes);
    }
    QByteArray m_features, m_attributes;   ///< Éléments, puis noms et valeurs
    int m_count = 0;   ///< Nombre d'attributs
};
