/**
 * @file
 * @brief Écriture des blocs RIFF d'un fichier AVI.
 */
#include "AviWriter.h"
#include <QtEndian>
#include <utility>

namespace gf {
namespace {
/** @brief Tampon d'écriture petit-boutiste, comme l'exige le format RIFF. */
struct Bytes {
    QByteArray b;
    /**
     * @brief Ajoute un entier.
     *
     * @param v valeur
     */
    template <class T> void put(T v) { v = qToLittleEndian(v); b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    /**
     * @brief Ajoute un identifiant de bloc.
     *
     * @param t quatre caractères
     */
    void tag(const char* t) { b.append(t, 4); }
    /**
     * @brief Ajoute un entier de 32 bits.
     *
     * @param v valeur
     */
    void u32(quint32 v) { put(v); }
    /**
     * @brief Ajoute un entier de 16 bits.
     *
     * @param v valeur
     */
    void u16(int v) { put(quint16(v)); }
};
}

void AviWriter::header() {
    const quint32 n = quint32(m_index.size()), w = quint32(m_w), h = quint32(m_h);
    const quint32 moviBytes = m_movi ? quint32(m_pos - m_movi) : 4;            // « movi » + images
    const quint32 indexBytes = 8 + n * 16;
    Bytes o;
    o.tag("RIFF"); o.u32(4 + 200 + 8 + moviBytes + indexBytes); o.tag("AVI ");
    o.tag("LIST"); o.u32(192); o.tag("hdrl");
    o.tag("avih"); o.u32(56);
    o.u32(1000000u / quint32(m_fps)); o.u32(m_largest * quint32(m_fps)); o.u32(0); o.u32(0x10);   // index présent
    o.u32(n); o.u32(0); o.u32(1); o.u32(m_largest); o.u32(w); o.u32(h);
    for (int i = 0; i < 4; ++i) o.u32(0);
    o.tag("LIST"); o.u32(116); o.tag("strl");
    o.tag("strh"); o.u32(56); o.tag("vids"); o.tag("MJPG");
    o.u32(0); o.u32(0); o.u32(0); o.u32(1); o.u32(quint32(m_fps)); o.u32(0); o.u32(n); o.u32(m_largest); o.u32(0xffffffffu); o.u32(0);
    o.u16(0); o.u16(0); o.u16(m_w); o.u16(m_h);
    o.tag("strf"); o.u32(40); o.u32(40); o.u32(w); o.u32(h); o.u16(1); o.u16(24); o.tag("MJPG"); o.u32(w * h * 3);
    for (int i = 0; i < 4; ++i) o.u32(0);
    o.tag("LIST"); o.u32(moviBytes); o.tag("movi");
    m_ok = m_file.write(o.b) == o.b.size() && m_ok;
    if (!m_movi) { m_pos = o.b.size(); m_movi = m_pos - 4; }
}

bool AviWriter::open(const QString& path, int width, int height, int fps) {
    close();
    m_index.clear();
    m_pos = m_movi = 0;
    m_largest = 0;
    m_w = width; m_h = height; m_fps = qMax(1, fps);
    if (width < 1 || height < 1 || width > 65535 || height > 65535) return false;
    m_file.setFileName(path);
    m_ok = m_file.open(QIODevice::WriteOnly);
    if (m_ok) header();
    return m_ok;
}

bool AviWriter::addFrame(const QByteArray& jpeg) {
    if (!m_file.isOpen() || jpeg.isEmpty() || jpeg.size() > (1 << 28)) return false;
    Bytes o;
    o.tag("00dc"); o.u32(quint32(jpeg.size()));
    m_index.append({quint32(m_pos - m_movi), quint32(jpeg.size())});
    const bool odd = jpeg.size() & 1;
    m_ok = m_ok && m_file.write(o.b) == 8 && m_file.write(jpeg) == jpeg.size() && (!odd || m_file.write("", 1) == 1);
    m_pos += 8 + jpeg.size() + (odd ? 1 : 0);
    m_largest = qMax(m_largest, quint32(jpeg.size()));
    return m_ok;
}

bool AviWriter::close() {
    if (!m_file.isOpen()) return true;
    Bytes o;
    o.tag("idx1"); o.u32(quint32(m_index.size() * 16));
    for (const Entry& e : std::as_const(m_index)) { o.tag("00dc"); o.u32(0x10); o.u32(e.offset); o.u32(e.size); }
    m_ok = m_file.write(o.b) == o.b.size() && m_file.seek(0) && m_ok;
    header();
    m_ok = m_file.flush() && m_ok;
    m_file.close();
    return m_ok;
}

} // namespace gf
