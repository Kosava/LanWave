// Prenos fajla kroz šifrovanu vezu: [4B BE dužina][JSON header][sirovi bajtovi], pa potvrda primaoca {"ok":true}.
#pragma once
#include <QFile>
#include <QTemporaryFile>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSslSocket>

namespace bc {

constexpr int HEADER_LEN_BYTES = 4;
constexpr quint32 MAX_HEADER_BYTES = 64 * 1024;

// Nastavak podržane slike prema stvarnom sadržaju ("png", "jpg"...) ili prazno.
QString imageExtension(const QString &path);

class FileSendTask : public QObject {
    Q_OBJECT
public:
    // Preuzima soket (INetwork::openFileStream); šalje kad veza postane šifrovana.
    FileSendTask(const QString &transferId, const QString &filepath, QSslSocket *socket, QObject *parent = nullptr);

    void start();
    void pause();
    void resume();
    void cancel();
    QString transferId() const { return m_transferId; }

signals:
    void progress(const QString &transferId, qint64 sent, qint64 total);
    void finished(const QString &transferId);
    void error(const QString &transferId, const QString &message);
    void canceled(const QString &transferId);

private:
    void sendHeader();
    void pump();
    void onReply();
    void fail(const QString &message);

    QString m_transferId, m_path;
    bool m_paused = false, m_started = false, m_done = false;
    QFile m_file;
    qint64 m_total = 0;
    QByteArray m_reply;
    QPointer<QSslSocket> m_sock;
};

class FileReceiver : public QObject {
    Q_OBJECT
public:
    explicit FileReceiver(const QString &downloadDir, QObject *parent = nullptr);
    ~FileReceiver() override;

    QString downloadDir() const { return m_dir; }
    // Primaju se samo transferi koje je korisnik prihvatio (ili auto-prihvatio), i to od istog uređaja
    // koji ih je ponudio. Svaki expect() važi za jedan transfer. Veličina mora da bude ista kao u ponudi,
    // a slika i glas moraju to zaista i da budu.
    enum class Kind { File, Image, Voice };
    void expect(const QString &transferId, const QString &senderId, qint64 size = -1, Kind kind = Kind::File) {
        m_expected.insert(transferId, {senderId, size, kind});
    }
    void accept(QSslSocket *socket, const QString &senderId);   // INetwork::fileStreamReceived

signals:
    void transferFailed(const QString &transferId, const QString &message);
    void transferStarted(const QString &transferId, const QString &filename, qint64 size);
    void progress(const QString &transferId, qint64 received, qint64 total);
    void finished(const QString &transferId, const QString &savedPath);
    void error(const QString &transferId, const QString &message);

private:
    struct Session {
        enum Stage { HeaderLen, Header, Body } stage = HeaderLen;
        QByteArray buffer;
        quint32 headerLen = 0;
        QString transferId, senderId;
        qint64 size = 0;
        qint64 received = 0;
        QString fileName;
        Kind kind = Kind::File;
        QTemporaryFile file;
    };
    struct Expected { QString senderId; qint64 size = -1; Kind kind = Kind::File; };
    QHash<QString, Expected> m_expected;
    void onReadyRead(QSslSocket *s);
    void fail(QSslSocket *s, const QString &tid, const QString &msg);
    void finishSession(QSslSocket *s);

    QString m_dir;
    QHash<QSslSocket *, Session *> m_sessions;
};

} // namespace bc
