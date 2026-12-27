#include "FileTransfer.h"
#include "INetwork.h"
#include "../config/Constants.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QtEndian>

namespace bc {

QString imageExtension(const QString &path) {
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    const QByteArray format = reader.format().toLower();
    static const QList<QByteArray> allowed{"png", "jpg", "jpeg", "bmp", "gif", "webp"};
    if (!allowed.contains(format) || !reader.canRead()) return {};
    return format == "jpeg" ? QStringLiteral("jpg") : QString::fromLatin1(format);
}

static bool isWave(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = f.read(12);
    return head.startsWith("RIFF") && head.endsWith("WAVE") && head.size() == 12;
}

// ===================================================================== FileSendTask
FileSendTask::FileSendTask(const QString &transferId, const QString &filepath, const QString &senderId,
                           const QString &host, int port, QObject *parent, const QString &relayTransferId)
    : QObject(parent), m_transferId(transferId), m_path(filepath), m_senderId(senderId), m_host(host),
      m_relayId(relayTransferId), m_port(port) {
    QFileInfo fi(filepath);
    m_total = fi.exists() ? fi.size() : 0;
    m_sock = new QTcpSocket(this);
    connect(m_sock, &QTcpSocket::connected, this, &FileSendTask::onConnected);
    connect(m_sock, &QTcpSocket::bytesWritten, this, &FileSendTask::onBytesWritten);
    connect(m_sock, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!m_done && !m_canceled) emit error(m_transferId, m_sock->errorString());
    });
}

FileSendTask::~FileSendTask() {
    if (m_file.isOpen()) m_file.close();
}

void FileSendTask::start() { m_sock->connectToHost(m_host, quint16(m_port)); }
void FileSendTask::pause() { m_paused = true; }
void FileSendTask::resume() {
    if (m_paused) { m_paused = false; pump(); }
}
void FileSendTask::cancel() {
    m_canceled = true;
    m_sock->abort();
    if (m_file.isOpen()) m_file.close();
    emit canceled(m_transferId);
}

void FileSendTask::onConnected() {
    if (!m_relayId.isEmpty())
        m_sock->write(toLine({{"role", "send"}, {"transfer_id", m_relayId}}));
    const QByteArray header = QJsonDocument(QJsonObject{
        {"transfer_id", m_transferId},
        {"filename", QFileInfo(m_path).fileName()},
        {"size", double(m_total)},
        {"sender_id", m_senderId},
    }).toJson(QJsonDocument::Compact);
    char lenBuf[4];
    qToBigEndian<quint32>(quint32(header.size()), lenBuf);
    m_sock->write(lenBuf, 4);
    m_sock->write(header);
    m_file.setFileName(m_path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        emit error(m_transferId, QStringLiteral("Ne mogu da otvorim fajl: %1").arg(m_file.errorString()));
        m_sock->abort();
        return;
    }
    pump();
}

void FileSendTask::pump() {
    if (m_paused || m_canceled || !m_file.isOpen() || m_done) return;
    const QByteArray chunk = m_file.read(FILE_CHUNK_SIZE);
    if (chunk.isEmpty()) {
        m_file.close();
        m_done = true;
        emit finished(m_transferId);
        m_sock->disconnectFromHost();
        return;
    }
    m_sock->write(chunk);
}

void FileSendTask::onBytesWritten(qint64 n) {
    m_sent += n;
    emit progress(m_transferId, m_sent, m_total);
    if (!m_paused && !m_canceled && m_sock->bytesToWrite() < qint64(FILE_CHUNK_SIZE) * 2) pump();
}

// ===================================================================== FileReceiveServer
FileReceiveServer::FileReceiveServer(const QString &downloadDir, QObject *parent)
    : QObject(parent), m_dir(downloadDir) {
    QDir().mkpath(m_dir);
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &FileReceiveServer::onNewConnection);
}

FileReceiveServer::~FileReceiveServer() {
    qDeleteAll(m_sessions);
}

int FileReceiveServer::start() {
    if (!m_server->listen(QHostAddress::AnyIPv4, TCP_FILE_PORT)) m_server->listen(QHostAddress::AnyIPv4, 0);
    return m_server->serverPort();
}

void FileReceiveServer::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        s->setParent(this);
        registerSession(s);
    }
}

void FileReceiveServer::registerSession(QTcpSocket *s) {
    m_sessions.insert(s, new Session);
    connect(s, &QTcpSocket::readyRead, this, [this, s] { onReadyRead(s); });
    connect(s, &QTcpSocket::disconnected, this, [this, s] {
        if (Session *sess = m_sessions.take(s)) {
            const QString tid = sess->transferId;
            delete sess;
            if (!tid.isEmpty()) {
                const QString msg = QStringLiteral("Veza je prekinuta pre završetka prenosa.");
                emit transferFailed(tid, msg);
                emit error(tid, msg);
            }
        }
        s->deleteLater();
    });
}

// Ime fajla od nepoverljivog pošiljaoca: bez putanje, bez znakova nevažećih na Windowsu
// (uključujući ':' - NTFS alternativni tokovi), bez rezervisanih imena (CON, NUL, ...).
static QString safeFileName(const QString &raw) {
    QString n = raw;
    n.replace(QLatin1Char('\\'), QLatin1Char('/'));
    n = n.section(QLatin1Char('/'), -1);
    for (QChar &ch : n)
        if (ch.unicode() < 32 || QStringLiteral("<>:\"|?*").contains(ch)) ch = QLatin1Char('_');
    while (n.endsWith(QLatin1Char('.')) || n.endsWith(QLatin1Char(' '))) n.chop(1);
    n = n.trimmed();
    if (n.isEmpty() || n == QLatin1String("..")) return QStringLiteral("fajl");
    static const QStringList reserved{"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6",
                                      "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6",
                                      "LPT7", "LPT8", "LPT9"};
    if (reserved.contains(n.section(QLatin1Char('.'), 0, 0).toUpper())) n.prepend(QLatin1Char('_'));
    if (n.size() > 200) n = n.left(200);
    return n;
}

// Nikad ne prepisuje postojeći fajl: "ime (1).ext", "ime (2).ext", ...
static QString uniquePath(const QString &dir, const QString &name) {
    const QDir d(dir);
    if (!QFileInfo::exists(d.filePath(name))) return d.filePath(name);
    const QFileInfo fi(name);
    const QString base = fi.completeBaseName(), ext = fi.suffix();
    for (int i = 1; i < 10000; ++i) {
        const QString cand = ext.isEmpty() ? QStringLiteral("%1 (%2)").arg(base).arg(i)
                                           : QStringLiteral("%1 (%2).%3").arg(base).arg(i).arg(ext);
        if (!QFileInfo::exists(d.filePath(cand))) return d.filePath(cand);
    }
    return {};
}

void FileReceiveServer::connectViaRelay(const QString &host, int port, const QString &transferId) {
    auto *s = new QTcpSocket(this);
    registerSession(s);
    connect(s, &QTcpSocket::connected, this, [s, transferId] {
        s->write(toLine({{"role", "recv"}, {"transfer_id", transferId}}));
    });
    s->connectToHost(host, quint16(port));
}

void FileReceiveServer::fail(QTcpSocket *s, const QString &tid, const QString &msg) {
    Session *sess = m_sessions.take(s);
    const QString acceptedId = sess ? sess->transferId : QString();
    delete sess;
    s->abort();
    if (!acceptedId.isEmpty()) emit transferFailed(acceptedId, msg);
    emit error(tid.isEmpty() ? QStringLiteral("?") : tid, msg);
}

void FileReceiveServer::finishSession(QTcpSocket *s) {
    Session *sess = m_sessions.value(s);
    if (!sess) return;
    const QString tid = sess->transferId;
    const bool flushed = sess->file.flush();
    if (flushed && sess->kind != Kind::File) {
        const QString ext = sess->kind == Kind::Voice ? (isWave(sess->file.fileName()) ? QStringLiteral("wav") : QString())
                                                      : imageExtension(sess->file.fileName());
        if (ext.isEmpty()) {
            fail(s, tid, QStringLiteral("Sadržaj ne odgovara najavljenoj vrsti fajla - odbijeno"));
            return;
        }
        QString suffix = QFileInfo(sess->fileName).suffix().toLower();
        if (suffix == QLatin1String("jpeg")) suffix = QStringLiteral("jpg");
        if (suffix != ext) sess->fileName += QLatin1Char('.') + ext;
    }
    const QString path = uniquePath(m_dir, sess->fileName);
    if (path.isEmpty() || !flushed || !sess->file.rename(path)) {
        fail(s, tid, QStringLiteral("Ne mogu da sačuvam fajl: %1").arg(
            path.isEmpty() ? QStringLiteral("Nema slobodnog imena") : sess->file.errorString()));
        return;
    }
    sess->file.setAutoRemove(false);
    delete m_sessions.take(s);
    emit finished(tid, path);
    s->disconnectFromHost();
}

void FileReceiveServer::onReadyRead(QTcpSocket *s) {
    Session *sess = m_sessions.value(s, nullptr);
    if (!sess) return;
    sess->buffer += s->readAll();

    if (sess->stage == Session::HeaderLen) {
        if (sess->buffer.size() < HEADER_LEN_BYTES) return;
        sess->headerLen = qFromBigEndian<quint32>(sess->buffer.constData());
        if (sess->headerLen > MAX_HEADER_BYTES) {
            fail(s, QString(), QStringLiteral("Header transfera je nerealno veliki - konekcija prekinuta"));
            return;
        }
        sess->buffer.remove(0, HEADER_LEN_BYTES);
        sess->stage = Session::Header;
    }

    if (sess->stage == Session::Header) {
        if (sess->buffer.size() < qsizetype(sess->headerLen)) return;
        const QByteArray raw = sess->buffer.left(sess->headerLen);
        sess->buffer.remove(0, sess->headerLen);
        QJsonObject header;
        if (!parseJsonObject(raw, &header)) {
            fail(s, QString(), QStringLiteral("Neispravan header transfera"));
            return;
        }
        const QString tid = header.value("transfer_id").toString();
        const QString rawName = header.value("filename").toString();
        const qint64 size = header.value("size").toInteger(-1);
        if (tid.isEmpty() || rawName.trimmed().isEmpty() || size < 0) {
            fail(s, tid, QStringLiteral("Nekompletan ili neispravan header transfera"));
            return;
        }
        const bool known = m_expected.contains(tid);
        const Expected expected = m_expected.take(tid);
        if (m_requireExpected && !known) {
            fail(s, tid, QStringLiteral("Nepoznat ili neodobren transfer - odbijeno"));
            return;
        }
        sess->transferId = tid;
        if (expected.size >= 0 && size != expected.size) {
            fail(s, tid, QStringLiteral("Veličina fajla se ne slaže sa ponudom - odbijeno"));
            return;
        }
        sess->kind = expected.kind;
        sess->size = size;
        sess->fileName = safeFileName(rawName);
        sess->file.setFileTemplate(QDir(m_dir).filePath(QStringLiteral(".lanwave-XXXXXX.part")));
        if (!sess->file.open()) {
            const QString err = sess->file.errorString();
            fail(s, tid, QStringLiteral("Ne mogu da upišem fajl na disk: %1").arg(err));
            return;
        }
        emit transferStarted(tid, sess->fileName, sess->size);
        sess->stage = Session::Body;
        if (sess->size == 0) { finishSession(s); return; }
    }

    if (sess->stage == Session::Body && !sess->buffer.isEmpty()) {
        const qint64 remaining = sess->size - sess->received;
        const QByteArray data = sess->buffer.left(qsizetype(qMin<qint64>(remaining, sess->buffer.size())));
        sess->buffer.clear();
        if (sess->file.write(data) != data.size()) {
            const QString tid = sess->transferId;
            fail(s, tid, QStringLiteral("Greška pri upisu: %1").arg(sess->file.errorString()));
            return;
        }
        sess->received += data.size();
        emit progress(sess->transferId, sess->received, sess->size);
        if (sess->received >= sess->size) finishSession(s);
    }
}

} // namespace bc
