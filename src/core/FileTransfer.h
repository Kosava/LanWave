// TCP transfer fajlova: [4B BE dužina][JSON header][sirovi bajtovi].
#pragma once
#include <QFile>
#include <QTemporaryFile>
#include <QHash>
#include <QSet>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

namespace bc {

constexpr int HEADER_LEN_BYTES = 4;
constexpr quint32 MAX_HEADER_BYTES = 64 * 1024;

class FileSendTask : public QObject {
    Q_OBJECT
public:
    FileSendTask(const QString &transferId, const QString &filepath, const QString &senderId,
                 const QString &host, int port, QObject *parent = nullptr,
                 const QString &relayTransferId = QString());
    ~FileSendTask() override;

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
    void onConnected();
    void pump();
    void onBytesWritten(qint64 n);

    QString m_transferId, m_path, m_senderId, m_host, m_relayId;
    int m_port;
    bool m_paused = false, m_canceled = false, m_done = false;
    QFile m_file;
    qint64 m_sent = 0, m_total = 0;
    QTcpSocket *m_sock;
};

class FileReceiveServer : public QObject {
    Q_OBJECT
public:
    explicit FileReceiveServer(const QString &downloadDir, QObject *parent = nullptr);
    ~FileReceiveServer() override;

    int start();       // vraća stvarni port
    void connectViaRelay(const QString &host, int port, const QString &transferId);
    QString downloadDir() const { return m_dir; }
    // Bezbednost: primaju se samo transferi koje je korisnik prihvatio (ili auto-prihvatio).
    // Svaki expect() važi za jedan transfer; nepoznat transfer_id se odbija.
    void expect(const QString &transferId) { m_expected.insert(transferId); }
    void setRequireExpected(bool on) { m_requireExpected = on; }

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
        QString transferId;
        qint64 size = 0;
        qint64 received = 0;
        QString fileName;
        QTemporaryFile file;
    };
    QSet<QString> m_expected;
    bool m_requireExpected = true;
    void onNewConnection();
    void registerSession(QTcpSocket *s);
    void onReadyRead(QTcpSocket *s);
    void fail(QTcpSocket *s, const QString &tid, const QString &msg);
    void finishSession(QTcpSocket *s);

    QString m_dir;
    QTcpServer *m_server;
    QHash<QTcpSocket *, Session *> m_sessions;
};

} // namespace bc
