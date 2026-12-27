// Zvuk jednog poziva: WebRTC veza (libdatachannel), Opus, mikrofon i zvučnik.
// Bez STUN/TURN servera: radi samo unutar lokalne mreže.
#pragma once
#include <QObject>
#include <QString>
#include <memory>

namespace bc {

class CallMedia : public QObject {
    Q_OBJECT
public:
    struct Stats { quint64 received = 0, lost = 0; double toneHz = 0; };

    static bool available();       // false ako je LanWave izgrađen bez podrške za pozive
    explicit CallMedia(QObject *parent = nullptr);
    ~CallMedia() override;

    void createOffer();                        // -> localDescription
    bool createAnswer(const QString &offer);   // -> localDescription; false = opis nije ispravan
    bool setAnswer(const QString &answer);
    void setMuted(bool muted);
    bool hasMicrophone() const;
    Stats stats() const;

    static bool testTone;          // za testove: ton umesto zvučne kartice

signals:
    void localDescription(const QString &sdp);
    void connected();
    void failed();

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace bc
