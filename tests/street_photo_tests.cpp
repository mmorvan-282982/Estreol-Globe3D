/**
 * @file
 * @brief Wikimedia Commons camera-location metadata regression test.
 */
#include "Check.h"
#include "app/StreetPhotos.h"
#include <QCoreApplication>
#include <cmath>

class StreetPhotosTestAccess {
public:
    static int parse(const QByteArray& pages, const QByteArray& facts, const gf::BuildingMesh& mesh, gf::StreetPhoto& photo) {
        const auto found = StreetPhotos::parseCommons(pages, facts, mesh);
        if (found.isEmpty()) return 0;
        photo = found.first().photo;
        return int(found.size());
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    constexpr double targetLat = -13.1630, targetLon = -72.5450;
    constexpr double viewLat = -13.1629, viewLon = -72.5448;
    gf::BuildingMesh mesh;
    mesh.center = gf::toEcef({targetLat * gf::kDeg, targetLon * gf::kDeg, 0});
    mesh.up = gf::geodeticUp(targetLat * gf::kDeg, targetLon * gf::kDeg);

    const QByteArray pages = R"json({
      "query":{"pages":{"1":{
        "title":"File:Landmark.jpg",
        "coordinates":[{"lat":-13.1630,"lon":-72.5450}],
        "imageinfo":[{
          "mime":"image/jpeg","thumburl":"https://upload.wikimedia.org/example.jpg","width":3000,"height":2000,
          "extmetadata":{"LicenseShortName":{"value":"CC BY-SA 4.0"},"Artist":{"value":"Example"}},
          "metadata":[
            {"name":"FocalLengthIn35mmFilm","value":"50/1"},
            {"name":"GPSImgDirection","value":"180/1"}
          ]
        }]
      }}}
    })json";
    const QByteArray facts = R"json({
      "entities":{"M1":{"statements":{"P1259":[{
        "mainsnak":{"datavalue":{"value":{"latitude":-13.1629,"longitude":-72.5448}}},
        "qualifiers":{"P7787":[{"datavalue":{"value":{"amount":"+90"}}}]}
      }]}}}
    })json";

    gf::StreetPhoto photo;
    CHECK(StreetPhotosTestAccess::parse(pages, facts, mesh, photo) == 1);
    double east = 0, north = 0;
    gf::localPosition(mesh, viewLat * gf::kDeg, viewLon * gf::kDeg, east, north);
    CHECK(qAbs(photo.east - east) < 0.01 && qAbs(photo.north - north) < 0.01);
    CHECK(qAbs(photo.azimuth - 90 * gf::kDeg) < 1e-8);
    CHECK(qAbs(photo.headingError - 12 * gf::kDeg) < 1e-8);
    CHECK(photo.accuracy == 4);
    return report();
}
