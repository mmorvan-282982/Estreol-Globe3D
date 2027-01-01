/**
 * @file
 * @brief Implémentation du panneau « Données ».
 */
#include "DataPanel.h"
#include "GlobeWidget.h"
#include <QAbstractItemModel>
#include <QCheckBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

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
    const double km = gf::activationRange(level) / 1000.0;
    return QCoreApplication::translate("DataPanel", "à moins de %1 km environ (zoom %2)").arg(km, 0, 'g', 2).arg(level);
}

/**
 * @brief Construit le panneau.
 *
 * @details Assemble les deux sections, puis suit l'état des serveurs signalé par la vue. La liste reste vide jusqu'au
 * premier appel à rebuild().
 *
 * @param globe vue pilotée, qui devient le parent
 */
DataPanel::DataPanel(GlobeWidget* globe) : OverlayPanel(globe, nullptr, tr("Données"), QStringLiteral("donnees/opacite")) {
    setSections({buildList(), buildScene()});
    connect(globe, &GlobeWidget::sourceStatus, this, &DataPanel::setStatus);
    connect(globe, &GlobeWidget::reliefChanged, this, [this] {
        rebuildRelief();
        emit visibilityChanged();
    });
}

/**
 * @brief Construit la section de la liste et de ses commandes.
 *
 * @details La liste accepte le glisser-déposer interne. Un déplacement modifie le modèle en plusieurs étapes : l'ordre
 * n'est donc relu qu'au retour à la boucle d'évènements, une fois la liste stable. Cocher une ligne agit aussitôt sur la
 * vue.
 *
 * @return la section créée
 */
QWidget* DataPanel::buildList() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto* title = new QLabel(tr("Couches (la première est au-dessus)"));
    title->setWordWrap(true);
    v->addWidget(title);

    auto* best = new QCheckBox(tr("Meilleure résolution automatique"));
    best->setChecked(m_globe->settings().bestLayer);
    best->setToolTip(tr("À chaque endroit, la photo du sol la plus fine parmi les couches cochées passe devant. Décoché : seul l'ordre de la liste compte."));
    connect(best, &QCheckBox::toggled, this, [this](bool on) { m_globe->settings().bestLayer = on; m_globe->update(); });
    v->addWidget(best);
    m_list = new QListWidget;
    m_list->setMinimumHeight(240);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setToolTip(tr("Coche pour afficher, glisse pour changer l'ordre"));
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (m_loading) return;
        m_globe->setLayerVisible(item->data(Qt::UserRole).toInt(), item->checkState() == Qt::Checked);
        showCount();
        emit visibilityChanged();
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this] { showSelected(); });
    const auto later = [this] { QTimer::singleShot(0, this, [this] { syncOrder(); }); };
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, later);
    connect(m_list->model(), &QAbstractItemModel::rowsInserted, this, later);
    v->addWidget(m_list);
    m_count = new QLabel;
    m_count->setWordWrap(true);
    v->addWidget(m_count);

    auto* arrows = new QHBoxLayout;
    auto* up = new QPushButton(tr("▲ Monter"));
    auto* down = new QPushButton(tr("▼ Descendre"));
    connect(up, &QPushButton::clicked, this, [this] { moveSelected(-1); });
    connect(down, &QPushButton::clicked, this, [this] { moveSelected(1); });
    arrows->addWidget(up);
    arrows->addWidget(down);
    v->addLayout(arrows);

    m_transparencyText = new QLabel;
    m_transparencyText->setWordWrap(true);
    v->addWidget(m_transparencyText);
    m_transparency = new QSlider(Qt::Horizontal);
    m_transparency->setRange(0, 100);
    connect(m_transparency, &QSlider::valueChanged, this, [this](int percent) {
        QListWidgetItem* item = m_list->currentItem();
        if (!item) return;
        m_globe->setOpacity(item->data(Qt::UserRole).toInt(), 1.f - float(percent) / 100.f);
        describe(item);
        showSelected();
    });
    v->addWidget(m_transparency);

    auto* add = new QPushButton(tr("Ajouter une image..."));
    connect(add, &QPushButton::clicked, this, [this] { emit addRequested(gf::LayerType::Imagery); });
    v->addWidget(add);
    return box;
}

/**
 * @brief Construit la section du relief et du ciel, qui n'ont ni ordre ni transparence.
 *
 * @details Le relief déforme le terrain au lieu de s'y superposer, et le ciel est toujours dessiné autour du globe : ils
 * n'ont donc ni ordre ni transparence. Un seul relief est affiché à la fois : en cocher un décoche l'autre, et
 * tout décocher donne un globe lisse.
 *
 * @return la section créée
 */
QWidget* DataPanel::buildScene() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto* title = new QLabel(tr("Relief et ciel"));
    title->setObjectName(QStringLiteral("titre"));
    v->addWidget(title);
    m_relief = new QListWidget;
    m_relief->setWordWrap(true);
    m_relief->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_relief->setFixedHeight(84);
    m_relief->setToolTip(tr("Coche le relief à afficher ; sans relief coché, le globe est lisse"));
    // La liste est reconstruite en réponse : on attend que la case ait fini de traiter le clic.
    connect(m_relief, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (m_loading) return;
        const int layer = item->checkState() == Qt::Checked ? item->data(Qt::UserRole).toInt() : -1;
        QTimer::singleShot(0, this, [this, layer] { m_globe->setRelief(layer); });
    });
    v->addWidget(m_relief);
    auto* fine = new QLabel(tr("Bâtiments 3D, végétation et relief fin"));
    fine->setObjectName(QStringLiteral("titre"));
    v->addWidget(fine);
    m_structures = new QListWidget;
    m_structures->setWordWrap(true);
    m_structures->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_structures->setFixedHeight(168);
    m_structures->setToolTip(tr("Ces données ne sont téléchargées et affichées qu'à partir du zoom indiqué"));
    connect(m_structures, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (m_loading) return;
        const int layer = item->data(Qt::UserRole).toInt();
        const bool on = item->checkState() == Qt::Checked;
        QTimer::singleShot(0, this, [this, layer, on] {
            m_globe->setLayerVisible(layer, on);
            emit visibilityChanged();
        });
    });
    v->addWidget(m_structures);
    auto check = [this, v](const QString& text, bool& target) {
        auto* c = new QCheckBox(text);
        c->setChecked(target);
        connect(c, &QCheckBox::toggled, this, [this, &target](bool on) { target = on; m_globe->update(); });
        v->addWidget(c);
    };
    check(tr("Étoiles"), m_globe->settings().stars);
    check(tr("Atmosphère"), m_globe->settings().atmosphere);
    auto* add = new QPushButton(tr("Ajouter un relief..."));
    connect(add, &QPushButton::clicked, this, [this] { emit addRequested(gf::LayerType::Elevation); });
    v->addWidget(add);
    return box;
}

/**
 * @brief Reconstruit la liste à partir des sources de la vue.
 *
 * @details Parcourt l'ordre de dessin à l'envers, pour que la couche du dessus soit sur la première ligne. Chaque ligne
 * garde l'indice de sa couche, qui reste valable quel que soit l'ordre affiché. L'état des serveurs est oublié, car les
 * indices peuvent avoir changé de sens.
 */
void DataPanel::rebuild() {
    m_loading = true;
    m_down.clear();
    m_list->clear();
    const QList<LayerSource>& sources = m_globe->sources();
    const QList<int>& order = m_globe->order();
    for (qsizetype i = order.size(); i-- > 0;) {
        const int layer = order.at(i);
        auto* item = new QListWidgetItem;
        item->setData(Qt::UserRole, layer);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
        item->setCheckState(sources.at(layer).desc.visible ? Qt::Checked : Qt::Unchecked);
        describe(item);
        m_list->addItem(item);
    }
    rebuildRelief();
    rebuildStructures();
    m_loading = false;
    m_list->setCurrentRow(0);
    showSelected();
    showCount();
}

/**
 * @brief Reconstruit la liste des reliefs fins, des bâtiments et de la végétation.
 *
 * @details Chaque ligne a sa case et rappelle le zoom à partir duquel la couche s'active ; une panne est signalée dessous.
 */
void DataPanel::rebuildStructures() {
    const bool before = m_loading;
    m_loading = true;
    m_structures->clear();
    const QList<LayerSource>& sources = m_globe->sources();
    for (int i = 0; i < int(sources.size()); ++i) {
        const LayerSource& s = sources.at(i);
        const bool buildings = s.desc.type == gf::LayerType::Buildings;
        const bool plants = s.desc.type == gf::LayerType::Vegetation, rivers = s.desc.type == gf::LayerType::Rivers || s.desc.type == gf::LayerType::Roads;
        if (!buildings && !plants && !rivers && s.desc.type != gf::LayerType::Detail) continue;
        QString text = layerText(s.desc.name) + QStringLiteral("\n") + activationText(buildings || plants ? qMax(s.desc.minLevel, gf::kBuildingCell) : s.desc.minLevel);
        if (m_down.contains(i)) text += tr("\n⚠ %1").arg(m_globe->lastError(i));
        auto* item = new QListWidgetItem;
        item->setData(Qt::UserRole, i);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(s.desc.visible ? Qt::Checked : Qt::Unchecked);
        item->setText(text);
        item->setToolTip(layerText(s.attribution));
        m_structures->addItem(item);
    }
    m_loading = before;
}

/**
 * @brief Reconstruit la liste des reliefs d'après les sources de la vue.
 *
 * @details Ajoute une ligne à cocher par relief, avec l'indice de sa couche. Seul le premier relief visible est coché,
 * car c'est lui que le moteur utilise. L'indicateur de chargement évite que cette mise à jour soit prise pour un clic.
 */
void DataPanel::rebuildRelief() {
    const bool before = m_loading;
    m_loading = true;
    m_relief->clear();
    const QList<LayerSource>& sources = m_globe->sources();
    bool found = false;
    for (int i = 0; i < int(sources.size()); ++i) {
        const LayerSource& s = sources.at(i);
        if (s.desc.type != gf::LayerType::Elevation) continue;
        QString text = layerText(s.desc.name);
        if (s.local) text += tr(" (+ local)");
        if (m_down.contains(i)) text += tr("\n⚠ %1").arg(m_globe->lastError(i));
        const bool shown = s.desc.visible && !found;
        found |= shown;
        auto* item = new QListWidgetItem;
        item->setData(Qt::UserRole, i);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(shown ? Qt::Checked : Qt::Unchecked);
        item->setText(text);
        item->setToolTip(layerText(s.attribution));
        m_relief->addItem(item);
    }
    m_loading = before;
}

/**
 * @brief Affiche le nombre de couches et de couches affichées.
 *
 * @details Compte les lignes de la liste et les cases cochées. Une liste vide est signalée en clair, avec la marche à
 * suivre, au lieu de laisser un cadre sans explication.
 */
void DataPanel::showCount() {
    int shown = 0;
    for (int row = 0; row < m_list->count(); ++row) shown += m_list->item(row)->checkState() == Qt::Checked;
    m_count->setText(m_list->count() ? tr("%1 couches, %2 affichées").arg(m_list->count()).arg(shown)
                                     : tr("Aucune couche : ouvre un catalogue depuis le menu Fichier."));
}

/**
 * @brief Met à jour le texte et l'infobulle d'une ligne.
 *
 * @details Le texte réunit le nom, la transparence si elle n'est pas nulle, et une alerte si le serveur ne répond pas.
 * L'infobulle donne les niveaux de zoom ou le résumé des fichiers locaux, et la mention de la source. L'indicateur de
 * chargement évite que ce changement soit pris pour un clic sur la case.
 *
 * @param item ligne de la liste
 */
void DataPanel::describe(QListWidgetItem* item) {
    const int layer = item->data(Qt::UserRole).toInt();
    const LayerSource& s = m_globe->sources().at(layer);
    const int percent = qRound((1.f - s.desc.opacity) * 100.f);
    QString text = layerText(s.desc.name);
    if (percent > 0) text += tr("  (transparence %1 %)").arg(percent);
    const QString activation = activationText(s.desc.minLevel);
    if (!s.local && !activation.isEmpty()) text += QStringLiteral("\n") + activation;
    if (m_down.contains(layer)) text += tr("\n⚠ %1").arg(m_globe->lastError(layer));
    QString tip = s.local ? s.local->describe() : tr("Niveaux de zoom %1 à %2").arg(s.desc.minLevel).arg(s.desc.maxLevel);
    if (!s.attribution.isEmpty()) tip += QStringLiteral("\n") + layerText(s.attribution);
    const bool before = m_loading;
    m_loading = true;
    item->setText(text);
    item->setToolTip(tip);
    m_loading = before;
}

/**
 * @brief Transmet l'ordre de la liste à la vue.
 *
 * @details Lit les lignes de bas en haut, puisque la dernière ligne est dessinée en premier. Sans effet si l'ordre n'a
 * pas changé, ou pendant un état intermédiaire où une ligne manque encore.
 */
void DataPanel::syncOrder() {
    QList<int> order;
    for (int row = m_list->count(); row-- > 0;) order.append(m_list->item(row)->data(Qt::UserRole).toInt());
    if (order.size() == m_globe->order().size() && order != m_globe->order()) m_globe->setOrder(order);
}

/**
 * @brief Déplace la couche sélectionnée.
 *
 * @details Retire la ligne et la réinsère à côté, puis la sélectionne de nouveau pour permettre des clics répétés.
 *
 * @param step -1 pour la monter d'une ligne, 1 pour la descendre
 */
void DataPanel::moveSelected(int step) {
    const int row = m_list->currentRow(), target = row + step;
    if (row < 0 || target < 0 || target >= m_list->count()) return;
    m_loading = true;
    QListWidgetItem* item = m_list->takeItem(row);
    m_list->insertItem(target, item);
    m_list->setCurrentRow(target);
    m_loading = false;
    syncOrder();
}

/**
 * @brief Adapte les commandes à la couche sélectionnée.
 *
 * @details Lit la transparence dans la source et place le curseur sans émettre de signal, pour ne pas la modifier en
 * retour. Sans sélection, le curseur est désactivé.
 */
void DataPanel::showSelected() {
    const QListWidgetItem* item = m_list->currentItem();
    m_transparency->setEnabled(item != nullptr);
    if (!item) { m_transparencyText->setText(tr("Transparence")); return; }
    const LayerSource& s = m_globe->sources().at(item->data(Qt::UserRole).toInt());
    const int percent = qRound((1.f - s.desc.opacity) * 100.f);
    const QSignalBlocker block(m_transparency);
    m_transparency->setValue(percent);
    m_transparencyText->setText(tr("Transparence de « %1 » : %2 %").arg(layerText(s.desc.name)).arg(percent));
}

/**
 * @brief Note l'état d'une source et le montre dans la liste.
 *
 * @details Met à jour l'ensemble des sources en panne, puis le texte de la ligne concernée. Les reliefs, qui ne sont
 * pas dans la liste, sont signalés dans la leur.
 *
 * @param layer indice de la couche
 * @param available vrai si la source répond
 */
void DataPanel::setStatus(int layer, bool available) {
    if (available) m_down.remove(layer);
    else m_down.insert(layer);
    rebuildRelief();
    rebuildStructures();
    for (int row = 0; row < m_list->count(); ++row)
        if (m_list->item(row)->data(Qt::UserRole).toInt() == layer) describe(m_list->item(row));
}

/**
 * @brief Mentions des sources visibles, à afficher obligatoirement.
 *
 * @details Ignore les couches masquées et les mentions identiques, fréquentes quand un fournisseur sert plusieurs
 * couches.
 *
 * @return une mention par couche visible, sans doublon
 */
QStringList DataPanel::credits() const {
    QStringList out;
    for (const LayerSource& s : m_globe->sources())
        if (s.desc.visible && !s.attribution.isEmpty() && !out.contains(layerText(s.attribution))) out << layerText(s.attribution);
    return out;
}
