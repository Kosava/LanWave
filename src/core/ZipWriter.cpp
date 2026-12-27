#include "ZipWriter.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <array>

namespace bc {

namespace {

const std::array<quint32, 256> &crcTable() {
    static const auto t = [] {
        std::array<quint32, 256> a{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            a[i] = c;
        }
        return a;
    }();
    return t;
}

void put16(QByteArray &b, quint16 v) { b.append(char(v & 0xFF)).append(char(v >> 8)); }
void put32(QByteArray &b, quint32 v) {
    for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xFF));
}

struct Entry {
    QByteArray name;
    quint32 crc = 0;
    quint32 size = 0;
    quint32 offset = 0;
    quint16 dosTime = 0, dosDate = 0;
};

void dosDateTime(const QDateTime &dt, quint16 *t, quint16 *d) {
    const QDate date = dt.date().year() < 1980 ? QDate(1980, 1, 1) : dt.date();
    const QTime time = dt.time();
    *t = quint16((time.hour() << 11) | (time.minute() << 5) | (time.second() / 2));
    *d = quint16(((date.year() - 1980) << 9) | (date.month() << 5) | date.day());
}

} // namespace

bool zipFolder(const QString &folderPath, const QString &zipPath, QString *error) {
    auto fail = [&](const QString &m) {
        if (error) *error = m;
        return false;
    };
    const QDir root(folderPath);
    if (!root.exists()) return fail(QStringLiteral("Folder ne postoji: %1").arg(folderPath));

    QFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(QStringLiteral("Ne mogu da napravim %1: %2").arg(zipPath, out.errorString()));

    QList<Entry> entries;
    quint64 pos = 0;
    const auto &table = crcTable();

    QDirIterator it(root.absolutePath(), QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile in(path);
        if (!in.open(QIODevice::ReadOnly)) return fail(QStringLiteral("Ne mogu da čitam %1").arg(path));
        if (in.size() >= 0xFFFFFFFFLL || pos + quint64(in.size()) >= 0xFFFFFFFFull)
            return fail(QStringLiteral("Folder je prevelik za ZIP (limit 4 GiB): %1").arg(path));

        // 1. prolaz: CRC32
        quint32 crc = 0xFFFFFFFFu;
        while (!in.atEnd()) {
            const QByteArray chunk = in.read(1 << 20);
            for (uchar c : chunk) crc = table[(crc ^ c) & 0xFF] ^ (crc >> 8);
        }
        crc ^= 0xFFFFFFFFu;
        in.seek(0);

        Entry e;
        e.name = root.relativeFilePath(path).toUtf8();
        e.crc = crc;
        e.size = quint32(in.size());
        e.offset = quint32(pos);
        dosDateTime(QFileInfo(path).lastModified(), &e.dosTime, &e.dosDate);

        QByteArray h;
        put32(h, 0x04034b50);
        put16(h, 20);        // version needed
        put16(h, 0x0800);    // flags: UTF-8 imena
        put16(h, 0);         // stored
        put16(h, e.dosTime);
        put16(h, e.dosDate);
        put32(h, e.crc);
        put32(h, e.size);
        put32(h, e.size);
        put16(h, quint16(e.name.size()));
        put16(h, 0);
        h.append(e.name);
        if (out.write(h) != h.size()) return fail(out.errorString());
        pos += h.size();

        // 2. prolaz: sadržaj
        while (!in.atEnd()) {
            const QByteArray chunk = in.read(1 << 20);
            if (out.write(chunk) != chunk.size()) return fail(out.errorString());
            pos += chunk.size();
        }
        entries.append(e);
    }

    const quint32 cdStart = quint32(pos);
    quint64 cdSize = 0;
    for (const Entry &e : std::as_const(entries)) {
        QByteArray c;
        put32(c, 0x02014b50);
        put16(c, 20); put16(c, 20);
        put16(c, 0x0800);
        put16(c, 0);
        put16(c, e.dosTime); put16(c, e.dosDate);
        put32(c, e.crc); put32(c, e.size); put32(c, e.size);
        put16(c, quint16(e.name.size()));
        put16(c, 0); put16(c, 0); put16(c, 0); put16(c, 0);
        put32(c, 0);
        put32(c, e.offset);
        c.append(e.name);
        if (out.write(c) != c.size()) return fail(out.errorString());
        cdSize += c.size();
    }
    if (entries.size() > 0xFFFF) return fail(QStringLiteral("Previše fajlova za ZIP"));
    QByteArray end;
    put32(end, 0x06054b50);
    put16(end, 0); put16(end, 0);
    put16(end, quint16(entries.size())); put16(end, quint16(entries.size()));
    put32(end, quint32(cdSize));
    put32(end, cdStart);
    put16(end, 0);
    if (out.write(end) != end.size()) return fail(out.errorString());
    out.close();
    return true;
}

} // namespace bc
