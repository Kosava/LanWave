// Snimanje kratkih glasovnih poruka (WAV) sa podrazumevanog mikrofona.
#pragma once
#include <QAudioInput>
#include <QMediaCaptureSession>
#include <QMediaRecorder>
#include <QObject>
#include <QTimer>
#include <memory>

namespace bc {

class VoiceRecorder : public QObject {
    Q_OBJECT
public:
    static constexpr int MAX_DURATION_MS = 120000;
    static constexpr int MIN_DURATION_MS = 500;

    explicit VoiceRecorder(QObject *parent = nullptr);
    ~VoiceRecorder() override;

    bool hasMicrophone() const;
    bool isRecording() const;

public slots:
    void start();
    void stop();
    void cancel();

signals:
    void recordingStarted();
    void recordingStopped(const QString &path, int durationMs);
    void recordingError(const QString &message);
    void tick(int elapsedSeconds);

private:
    void onRecorderError();

    QMediaCaptureSession *m_session = nullptr;
    QAudioInput *m_audioInput = nullptr;
    QMediaRecorder *m_recorder = nullptr;
    QString m_currentPath;
    int m_elapsed = 0;
    QTimer *m_tickTimer;
    QTimer *m_maxTimer;
};

} // namespace bc
