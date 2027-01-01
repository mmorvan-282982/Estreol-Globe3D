/**
 * @file
 * @brief Implémentation des listes de couches.
 */
#include "LayerModel.h"
#include "GlobeView.h"
#include "LayerCatalog.h"

/**
 * @brief Précise à partir de quel zoom une couche s'affiche.
 *
 * @details Donne le niveau de zoom et la distance de vue correspondante, arrondie à deux chiffres.
 *
 * @param level premier niveau affiché
 * @return un texte, vide pour une couche visible à tout zoom
 */
static QString activationText(int level) {
    if (level < 10) return {};
    return LayerModel::tr("à moins de %1 km environ (zoom %2)").arg(gf::activationRange(level) / 1000.0, 0, 'g', 2).arg(level);
}

LayerModel::LayerModel(GlobeView* globe, Kind kind, QObject* parent) : QAbstractListModel(parent), m_globe(globe), m_kind(kind) {}

int LayerModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QHash<int, QByteArray> LayerModel::roleNames() const {
    return {{NameRole, QByteArrayLiteral("name")}, {NoteRole, QByteArrayLiteral("note")}, {WarningRole, QByteArrayLiteral("warning")},
            {TipRole, QByteArrayLiteral("tip")}, {ShownRole, QByteArrayLiteral("shown")}, {TransparencyRole, QByteArrayLiteral("transparency")}};
}

/**
 * @details Un seul relief est montré coché, même si plusieurs le sont dans le catalogue : c'est le premier que le moteur utilise. Les bâtiments et la
 * végétation ne sont jamais servis en dessous de gf::kBuildingCell, quel que soit le catalogue.
 */
QVariant LayerModel::data(const QModelIndex& index, int role) const {
    if (index.row() < 0 || index.row() >= count()) return {};
    const int layer = m_rows.at(index.row());
    const LayerSource& s = m_globe->sources().at(layer);
    switch (role) {
        case NameRole: {
            const QString name = layerText(s.desc.name);
            return m_kind == Kind::Relief && s.local ? name + tr(" (+ local)") : name;
        }
        case NoteRole: {
            if (m_kind == Kind::Relief || (m_kind == Kind::Drape && s.local)) return QString();
            const bool cells = s.desc.type == gf::LayerType::Buildings || s.desc.type == gf::LayerType::Vegetation;
            return activationText(cells ? qMax(int(s.desc.minLevel), int(gf::kBuildingCell)) : int(s.desc.minLevel));
        }
        case WarningRole: return m_down.contains(layer) ? m_globe->lastError(layer) : QString();
        case TipRole: {
            if (m_kind != Kind::Drape) return layerText(s.attribution);
            const QString tip = s.local ? s.local->describe() : tr("Niveaux de zoom %1 à %2").arg(s.desc.minLevel).arg(s.desc.maxLevel);
            return s.attribution.isEmpty() ? tip : tip + QStringLiteral("\n") + layerText(s.attribution);
        }
        case ShownRole:
            if (m_kind == Kind::Relief)
                for (int i = 0; i < index.row(); ++i)
                    if (m_globe->sources().at(m_rows.at(i)).desc.visible) return false;
            return s.desc.visible;
        case TransparencyRole: return qRound((1.f - s.desc.opacity) * 100.f);
        default: return {};
    }
}

QString LayerModel::summary() const {
    if (m_rows.isEmpty()) return tr("Aucune couche : ouvre un catalogue.");
    int shown = 0;
    for (int layer : m_rows) shown += m_globe->sources().at(layer).desc.visible;
    return tr("%1 couches, %2 affichées").arg(count()).arg(shown);
}

/**
 * @details Les images suivent l'ordre de dessin à l'envers, pour que celle du dessus soit sur la première ligne. Les pannes sont oubliées, car les indices
 * peuvent avoir changé de sens.
 */
void LayerModel::rebuild() {
    beginResetModel();
    m_down.clear();
    m_rows.clear();
    if (m_kind == Kind::Drape) {
        const QList<int>& order = m_globe->order();
        for (qsizetype i = order.size(); i-- > 0;) m_rows.append(order.at(i));
    } else {
        const QList<LayerSource>& sources = m_globe->sources();
        for (int i = 0; i < int(sources.size()); ++i) {
            const gf::LayerType type = sources.at(i).desc.type;
            const bool relief = type == gf::LayerType::Elevation;
            const bool structure = type == gf::LayerType::Buildings || type == gf::LayerType::Vegetation || type == gf::LayerType::Rivers
                                || type == gf::LayerType::Roads || type == gf::LayerType::Detail;
            if (m_kind == Kind::Relief ? relief : structure) m_rows.append(i);
        }
    }
    endResetModel();
    emit summaryChanged();
}

void LayerModel::refresh() {
    if (!m_rows.isEmpty()) emit dataChanged(index(0), index(count() - 1));
    emit summaryChanged();
}

void LayerModel::setStatus(int layer, bool available) {
    if (available) m_down.remove(layer);
    else m_down.insert(layer);
    const int row = int(m_rows.indexOf(layer));
    if (row >= 0) emit dataChanged(index(row), index(row), {WarningRole});
}

/**
 * @details Cocher un relief décoche les autres, car deux terrains ne peuvent pas se superposer ; tout décocher donne un globe lisse. Toutes les lignes sont
 * donc relues.
 */
void LayerModel::setShown(int row, bool on) {
    if (row < 0 || row >= count()) return;
    if (m_kind == Kind::Relief) m_globe->setRelief(on ? m_rows.at(row) : -1);
    else m_globe->setLayerVisible(m_rows.at(row), on);
    refresh();
    emit visibilityChanged();
}

void LayerModel::setTransparency(int row, int percent) {
    if (row < 0 || row >= count()) return;
    m_globe->setOpacity(m_rows.at(row), 1.f - float(qBound(0, percent, 100)) / 100.f);
    emit dataChanged(index(row), index(row), {TransparencyRole});
}

/**
 * @details Qt compte la destination avant le retrait de la ligne : descendre d'un rang se demande donc avec deux rangs de plus. L'ordre est transmis de bas en
 * haut, puisque la dernière ligne est dessinée en premier.
 */
void LayerModel::move(int from, int to) {
    if (m_kind != Kind::Drape || from < 0 || to < 0 || from >= count() || to >= count() || from == to) return;
    beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
    m_rows.move(from, to);
    endMoveRows();
    QList<int> order;
    for (qsizetype i = m_rows.size(); i-- > 0;) order.append(m_rows.at(i));
    m_globe->setOrder(order);
}

int LayerModel::transparencyAt(int row) const { return data(index(row), TransparencyRole).toInt(); }

QString LayerModel::nameAt(int row) const { return data(index(row), NameRole).toString(); }
