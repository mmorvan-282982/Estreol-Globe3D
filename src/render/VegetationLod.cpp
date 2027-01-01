/**
 * @file
 * @brief Regroupement spatial stable des instances végétales éloignées.
 */
#include "VegetationLod.h"
#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>
#include <vector>

namespace gf {

static_assert(sizeof(VegetationInstance) == 36);

qsizetype clusterVegetationInstances(QList<VegetationInstance>& instances, const Vec3d& camera, double pixelsPerMeter, double maxPixels, double cellSize) {
    if (instances.size() < 2 || pixelsPerMeter <= 0 || maxPixels < 0 || cellSize <= 0) return 0;

    using Cell = std::tuple<qint64, qint64, qint64>;
    struct Candidate { Cell cell; VegetationInstance instance; };
    std::vector<Candidate> far;
    far.reserve(size_t(instances.size()));
    QList<VegetationInstance> result;
    result.reserve(instances.size());

    for (const VegetationInstance& instance : std::as_const(instances)) {
        const Vec3d p{instance.pos[0], instance.pos[1], instance.pos[2]};
        if (instance.height * pixelsPerMeter / qMax(0.5, length(p)) > maxPixels) {
            result.append(instance);
            continue;
        }
        const Vec3d world = camera + p;
        far.push_back({Cell{qint64(std::floor(world.x / cellSize)), qint64(std::floor(world.y / cellSize)), qint64(std::floor(world.z / cellSize))}, instance});
    }

    std::stable_sort(far.begin(), far.end(), [](const Candidate& a, const Candidate& b) { return a.cell < b.cell; });
    for (size_t first = 0; first < far.size();) {
        size_t end = first + 1;
        while (end < far.size() && far[end].cell == far[first].cell) ++end;
        if (end - first < 2) {
            for (size_t i = first; i < end; ++i) result.append(far[i].instance);
            first = end;
            continue;
        }

        VegetationInstance cluster = far[first].instance;
        Vec3d center{0, 0, 0};
        double height = 0, width = 0, tint[3] = {0, 0, 0}, slope[2] = {0, 0}, turnX = 0, turnY = 0;
        for (size_t i = first; i < end; ++i) {
            const VegetationInstance& item = far[i].instance;
            const Vec3d p{item.pos[0], item.pos[1], item.pos[2]};
            center = center + p;
            for (int k = 0; k < 3; ++k) tint[k] += item.tint[k];
            for (int k = 0; k < 2; ++k) slope[k] += item.slope[k];
            turnX += qCos(item.turn);
            turnY += qSin(item.turn);
        }
        const double count = double(end - first);
        center = center * (1.0 / count);
        const Vec3d up = normalize(camera + center);
        for (size_t i = first; i < end; ++i) {
            const VegetationInstance& item = far[i].instance;
            const Vec3d p{item.pos[0], item.pos[1], item.pos[2]}, delta = p - center;
            const Vec3d horizontal = delta - up * dot(delta, up);
            width = qMax(width, 2 * (length(horizontal) + item.width * 0.5));
            height = qMax(height, dot(delta, up) + item.height);
        }
        cluster.pos[0] = float(center.x);
        cluster.pos[1] = float(center.y);
        cluster.pos[2] = float(center.z);
        cluster.width = float(width);
        cluster.height = float(qMax(0.1, height));
        cluster.turn = float(qAtan2(turnY, turnX));
        for (int k = 0; k < 3; ++k) cluster.tint[k] = quint8(qBound(0, qRound(tint[k] / count), 255));
        for (int k = 0; k < 2; ++k) cluster.slope[k] = float(slope[k] / count);
        result.append(cluster);
        first = end;
    }

    const qsizetype removed = instances.size() - result.size();
    instances.swap(result);
    return removed;
}

} // namespace gf
