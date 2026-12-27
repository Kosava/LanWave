#include "VoiceRecorder.h"

#include <QAudioDevice>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QTemporaryDir>
#include <QUrl>

namespace bc {

VoiceRecorder::VoiceRecorder(QObject *parent) : QObject(parent) {
    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(1000);
    connect(m_tickTimer, &QTimer::timeout, this, [this] { emit tick(++m_elapsed); });

    m_maxTimer = new QTimer(this);
    m_maxTimer->setSingleShot(true);
    m_maxTimer->setInterval(MAX_DURATION_MS);
    connect(m_maxTimer, &QTimer::timeout, this, &VoiceRecorder::stop);
}

VoiceRecorder::~VoiceRecorder() = default;

void VoiceRecorder::onRecorderError() {
    if (m_recorder->error() != QMediaRecorder::NoError)
        emit recordingError(m_recorder->errorString().isEmpty() ? QStringLiteral("Greška pri snimanju.")
                                                                 : m_recorder->errorString());
}

bool VoiceRecorder::hasMicrophone() const { return !QMediaDevices::audioInputs().isEmpty(); }

bool VoiceRecorder::isRecording() const { return m_recorder && m_recorder->recorderState() == QMediaRecorder::RecordingState; }

void VoiceRecorder::start() {
    if (isRecording()) return;
    if (!hasMicrophone()) {
        emit recordingError(QStringLiteral("Mikrofon nije pronađen na ovom sistemu."));
        return;
    }
    if (!m_recorder) {
        m_session = new QMediaCaptureSession(this);
        m_audioInput = new QAudioInput(this);
        m_session->setAudioInput(m_audioInput);
        m_recorder = new QMediaRecorder(this);
        m_session->setRecorder(m_recorder);

        QMediaFormat fmt;
        fmt.setFileFormat(QMediaFormat::Wave);
        fmt.setAudioCodec(QMediaFormat::AudioCodec::Wave);
        m_recorder->setMediaFormat(fmt);
        m_recorder->setQuality(QMediaRecorder::NormalQuality);
        connect(m_recorder, &QMediaRecorder::errorChanged, this, &VoiceRecorder::onRecorderError);
    }
    auto *tmp = new QTemporaryDir(QDir::tempPath() + QStringLiteral("/lanwave_voice_XXXXXX"));
    tmp->setAutoRemove(false);   // fajl živi dok ga ne pošaljemo/obrišemo
    m_currentPath = tmp->path() + QStringLiteral("/voice_%1.wav").arg(QDateTime::currentMSecsSinceEpoch());
    delete tmp;
    m_recorder->setOutputLocation(QUrl::fromLocalFile(m_currentPath));
    m_elapsed = 0;
    m_recorder->record();
    m_tickTimer->start();
    m_maxTimer->start();
    emit recordingStarted();
}

void VoiceRecorder::stop() {
    if (!isRecording()) return;
    m_recorder->stop();
    m_tickTimer->stop();
    m_maxTimer->stop();
    const int durationMs = int(m_recorder->duration());
    const QString path = m_currentPath;
    m_currentPath.clear();

    if (durationMs < MIN_DURATION_MS || path.isEmpty() || !QFile::exists(path)) {
        if (!path.isEmpty()) QFile::remove(path);
        emit recordingError(QStringLiteral("Snimak je prekratak - otkazano."));
        return;
    }
    emit recordingStopped(path, durationMs);
}

void VoiceRecorder::cancel() {
    if (isRecording()) m_recorder->stop();
    m_tickTimer->stop();
    m_maxTimer->stop();
    if (!m_currentPath.isEmpty()) QFile::remove(m_currentPath);
    m_currentPath.clear();
}

} // namespace bc
