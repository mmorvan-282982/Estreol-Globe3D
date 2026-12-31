/**
 * @file
 * @brief État des couches entre deux lancements.
 */
#include "AppConfig.h"
#include <QSet>

/**
 * @brief Relève l'état des couches.
 *
 * @details Les reliefs n'ont pas d'ordre de dessin et viennent en premier. Les couches sont désignées par leur nom, car
 * leur numéro change dès que le catalogue est modifié.
 *
 * @param sources couches
 * @param order ordre de dessin des images et de l'eau
 * @return les reliefs, puis les autres couches dans leur ordre de dessin
 */
QList<LayerState> layerStates(const QList<LayerSource>& sources, const QList<int>& order) {
    QList<int> all;
    for (int i = 0; i < int(sources.size()); ++i)
        if (!gf::isDrape(sources.at(i).desc.type)) all.append(i);
    all.append(order);
    QList<LayerState> out;
    for (int i : all) out.append(LayerState{sources.at(i).desc.name, sources.at(i).desc.visible, sources.at(i).desc.opacity});
    return out;
}

/**
 * @brief Rend aux couches l'état enregistré.
 *
 * @details Chaque état est associé à la première couche de même nom encore libre. Un état dont la couche a disparu est
 * ignoré. Une couche nouvelle garde son état d'origine et se place juste au-dessus de celle qui la précède dans le
 * catalogue. Si plusieurs reliefs sont cochés, seul le premier le reste.
 *
 * @param[in,out] sources couches du catalogue
 * @param saved état enregistré
 * @return l'ordre de dessin à appliquer
 */
QList<int> applyLayerStates(QList<LayerSource>& sources, const QList<LayerState>& saved) {
    QList<int> order;
    QSet<int> known;
    bool reliefChanged = false;
    for (const LayerState& state : saved)
        for (int i = 0; i < int(sources.size()); ++i) {
            gf::LayerDesc& d = sources[i].desc;
            if (known.contains(i) || d.name != state.name) continue;
            known.insert(i);
            d.visible = state.visible;
            d.opacity = qBound(0.f, state.opacity, 1.f);
            if (d.type == gf::LayerType::Elevation) reliefChanged = true;
            else if (gf::isDrape(d.type)) order.append(i);
            break;
        }
    int below = -1;   // couche précédente du catalogue
    for (int i = 0; i < int(sources.size()); ++i) {
        gf::LayerDesc& d = sources[i].desc;
        if (d.type == gf::LayerType::Elevation) {
            if (!known.contains(i) && reliefChanged) d.visible = false;   // le choix enregistré l'emporte
            continue;
        }
        if (!gf::isDrape(d.type)) continue;   // relief fin et bâtiments n'ont pas de rang
        if (!known.contains(i)) {
            qsizetype place = 0;
            for (qsizetype k = 0; k < order.size(); ++k)
                if (order.at(k) == below) place = k + 1;
            order.insert(place, i);
        }
        below = i;
    }
    bool relief = false;
    for (LayerSource& s : sources)
        if (s.desc.type == gf::LayerType::Elevation) {
            s.desc.visible = s.desc.visible && !relief;
            relief |= s.desc.visible;
        }
    return order;
}
