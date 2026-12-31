/**
 * @file
 * @brief Lecture de coordonnées GPS tapées ou copiées, par exemple depuis Google Maps.
 */
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QtMath>

/**
 * @brief Lit un nombre décimal dans un texte ASCII.
 *
 * @details Avance tant que les caractères forment un nombre, avec un signe et un seul point facultatifs.
 *
 * @param s texte
 * @param[in,out] i position de départ, puis position qui suit le nombre
 * @param[out] value nombre lu
 * @return faux si aucun chiffre n'est trouvé ; la position ne change alors pas
 */
inline bool readNumber(const QByteArray& s, qsizetype& i, double& value) {
    const char* p = s.constData();
    const auto digit = [&](qsizetype k) { return k < s.size() && p[k] >= '0' && p[k] <= '9'; };
    qsizetype k = i;
    const bool negative = k < s.size() && p[k] == '-';
    if (k < s.size() && (p[k] == '-' || p[k] == '+')) ++k;
    if (!digit(k)) return false;
    double v = 0, unit = 1;
    for (; digit(k); ++k) v = v * 10 + (p[k] - '0');
    if (k < s.size() && p[k] == '.' && digit(k + 1))
        for (++k; digit(k); ++k) v += (p[k] - '0') * (unit /= 10);
    value = negative ? -v : v;
    i = k;
    return true;
}

/**
 * @brief Reconnaît une latitude et une longitude.
 *
 * @details Accepte les degrés décimaux (« 48.8584, 2.2945 » ou « 48,8584 2,2945 »), les degrés, minutes et secondes avec
 * points cardinaux (« 48°51'30"N 2°17'40"E »), et les liens Google Maps qui contiennent les coordonnées. Le texte est
 * découpé en nombres et en lettres de direction ; toute autre lettre indique un nom de lieu et fait échouer la lecture.
 * Une virgule suivie d'un chiffre est décimale s'il n'y a aucun point et s'il y en a exactement deux, sinon elle sépare.
 *
 * @param text texte saisi
 * @param[out] lat latitude (degrés)
 * @param[out] lon longitude (degrés)
 * @return faux si le texte n'est pas une paire de coordonnées valide
 */
inline bool parseCoordinates(const QString& text, double& lat, double& lon) {
    const auto valid = [&](double a, double b) {
        if (!(qAbs(a) <= 90 && qAbs(b) <= 180)) return false;
        lat = a;
        lon = b;
        return true;
    };
    QString t = text.trimmed();
    if (t.contains(QStringLiteral("://"))) {
        t.replace(QStringLiteral("%2C"), QStringLiteral(","));
        const QByteArray s = t.toUtf8();
        // Le repère du lieu (!3d...!4d...) est plus précis que le centre de la carte (@...).
        const struct { const char *first, *second; } forms[] = {{"!3d", "!4d"}, {"query=", ","}, {"?q=", ","}, {"@", ","}};
        for (const auto& f : forms) {
            qsizetype i = s.indexOf(f.first);
            double a = 0, b = 0;
            if (i < 0) continue;
            i += qsizetype(qstrlen(f.first));
            if (!readNumber(s, i, a) || s.indexOf(f.second, i) != i) continue;
            i += qsizetype(qstrlen(f.second));
            if (readNumber(s, i, b)) return valid(a, b);
        }
        return false;
    }
    for (const char* mark : {"°", "º", "′", "’", "″", "”", "'", "\""}) t.replace(QString::fromUtf8(mark), QStringLiteral(" "));
    t.replace(QString::fromUtf8("−"), QStringLiteral("-"));
    QByteArray s = t.toUtf8();
    int decimalCommas = 0;
    for (qsizetype i = 0; i + 1 < s.size(); ++i) decimalCommas += s.constData()[i] == ',' && s.constData()[i + 1] >= '0' && s.constData()[i + 1] <= '9';
    const bool frenchDecimals = s.indexOf(".") < 0 && decimalCommas == 2;
    for (qsizetype i = 0; i < s.size(); ++i)
        if (s.constData()[i] == ',') s.data()[i] = frenchDecimals && i + 1 < s.size() && s.constData()[i + 1] >= '0' && s.constData()[i + 1] <= '9' ? '.' : ' ';

    QList<double> numbers;
    QByteArray sides;
    for (qsizetype i = 0; i < s.size();) {
        const char c = s.constData()[i];
        double v = 0;
        if (readNumber(s, i, v)) { numbers.append(v); continue; }
        ++i;
        if (c == ' ' || c == ';' || c == '\t') continue;
        const char upper = c >= 'a' && c <= 'z' ? char(c - 32) : c;
        if (upper != 'N' && upper != 'S' && upper != 'E' && upper != 'W' && upper != 'O') return false;
        sides.append(upper == 'O' ? 'W' : upper);   // O : ouest
    }
    const qsizetype each = numbers.size() / 2;
    if (numbers.size() % 2 || each < 1 || each > 3 || (!sides.isEmpty() && sides.size() != 2)) return false;
    double value[2];
    for (int k = 0; k < 2; ++k) {
        const double degrees = numbers.at(k * each);
        double v = qAbs(degrees), unit = 1;
        for (qsizetype j = 1; j < each; ++j) {
            const double part = numbers.at(k * each + j);
            if (part < 0 || part >= 60) return false;
            v += part * (unit /= 60);
        }
        const char side = sides.isEmpty() ? ' ' : sides.constData()[k];
        value[k] = degrees < 0 || side == 'S' || side == 'W' ? -v : v;
    }
    if (sides.isEmpty()) return valid(value[0], value[1]);
    const auto northSouth = [&](int k) { return sides.constData()[k] == 'N' || sides.constData()[k] == 'S'; };
    if (northSouth(0) == northSouth(1)) return false;
    return northSouth(0) ? valid(value[0], value[1]) : valid(value[1], value[0]);
}
