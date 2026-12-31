/**
 * @file
 * @brief Partage de la hauteur d'une colonne de panneaux.
 */
#pragma once
#include <QList>
#include <QtGlobal>

/**
 * @brief Répartit une hauteur entre des panneaux empilés.
 *
 * @details Chaque panneau reçoit au plus ce qu'il demande. Les plus modestes sont servis en premier, puis la place
 * restante est partagée à égalité entre les autres : un petit panneau n'est jamais rogné au profit d'un grand, et la
 * somme ne dépasse pas la hauteur disponible.
 *
 * @param available hauteur disponible (pixels)
 * @param wanted hauteur souhaitée par chaque panneau (pixels)
 * @return la hauteur accordée à chaque panneau, dans le même ordre
 */
inline QList<int> shareHeight(int available, const QList<int>& wanted) {
    QList<int> given(wanted.size(), -1);
    int left = qMax(0, available);
    for (qsizetype served = 0; served < wanted.size(); ++served) {
        qsizetype smallest = -1;
        for (qsizetype i = 0; i < wanted.size(); ++i)
            if (given.at(i) < 0 && (smallest < 0 || wanted.at(i) < wanted.at(smallest))) smallest = i;
        given[smallest] = qMin(wanted.at(smallest), left / int(wanted.size() - served));
        left -= given.at(smallest);
    }
    return given;
}
