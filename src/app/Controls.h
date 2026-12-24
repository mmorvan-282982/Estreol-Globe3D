/**
 * @file
 * @brief Contrôles d'interface communs aux panneaux.
 */
#pragma once
#include <QSlider>
#include <functional>

/**
 * @brief Curseur horizontal à valeurs réelles.
 *
 * @param lo valeur minimale
 * @param hi valeur maximale
 * @param value valeur initiale
 * @param apply fonction appelée à chaque changement
 * @return le curseur ; il appartient ensuite au widget qui le reçoit
 */
inline QSlider* realSlider(double lo, double hi, double value, std::function<void(float)> apply) {
    auto* s = new QSlider(Qt::Horizontal);
    s->setRange(0, 1000);
    s->setValue(qRound((value - lo) / (hi - lo) * 1000.0));
    QObject::connect(s, &QSlider::valueChanged, s, [=](int v) { apply(float(lo + (hi - lo) * v / 1000.0)); });
    return s;
}
