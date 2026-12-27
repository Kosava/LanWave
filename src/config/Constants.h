// Globalne konstante aplikacije: verzija, mrežni portovi, tajmauti, tipovi poruka.
#pragma once
#include <QString>
#include <QMap>

namespace bc {

inline const QString APP_NAME = QStringLiteral("LanWave");
inline const QString APP_VERSION = QStringLiteral(LANWAVE_VERSION_STR);
inline const QString ORG_NAME = QStringLiteral("LanWave");

// --- P2P (serverless) portovi ---
constexpr int UDP_DISCOVERY_PORT = 53000;
constexpr int TCP_MESSAGE_PORT = 53001;

// --- Dedicated server mode ---
constexpr int DEFAULT_SERVER_PORT = 53010;
constexpr int TCP_FILE_RELAY_PORT = 53011;

// --- Tajmauti / intervali ---
constexpr int DISCOVERY_BROADCAST_INTERVAL_MS = 5000;
constexpr int DISCOVERY_TIMEOUT_S = 20;
constexpr int PING_TIMEOUT_MS = 4000;
constexpr int HEARTBEAT_INTERVAL_MS = 10000;   // server mod: klijent javlja da je živ
constexpr int HEARTBEAT_TIMEOUT_MS = 30000;    // bez ijedne poruke -> veza je mrtva
constexpr int ACK_TIMEOUT_MS = 10000;          // bez potvrde prijema -> pošalji ponovo
constexpr int ACK_MAX_ATTEMPTS = 5;
constexpr int HANDSHAKE_TIMEOUT_MS = 10000;    // TLS veza koja se ne uspostavi
constexpr int CALL_RING_TIMEOUT_MS = 45000;
constexpr int CALL_CONNECT_TIMEOUT_MS = 20000;  // od prihvatanja do zvuka
constexpr int MAX_AVATAR_CHARS = 512 * 1024;
constexpr int LOGIN_TIMEOUT_MS = 10000;        // veza koja se ne prijavi (HELLO)
constexpr int FILE_CHUNK_SIZE = 65536;

constexpr qint64 MAX_AUTO_ACCEPT_IMAGE_BYTES = 20LL * 1024 * 1024;
constexpr qint64 MAX_AUTO_ACCEPT_VOICE_BYTES = 10LL * 1024 * 1024;
constexpr qint64 MAX_MESSAGE_LINE_BYTES = 8LL * 1024 * 1024;
constexpr int AVATAR_MAX_DIM = 128;

// --- Statusi ---
inline const QString STATUS_ONLINE = QStringLiteral("online");
inline const QString STATUS_AWAY = QStringLiteral("away");
inline const QString STATUS_BUSY = QStringLiteral("busy");
inline const QString STATUS_OFFLINE = QStringLiteral("offline");

inline QString statusColor(const QString &status) {
    if (status == STATUS_ONLINE) return QStringLiteral("#43A047");
    if (status == STATUS_AWAY) return QStringLiteral("#E53935");
    if (status == STATUS_BUSY) return QStringLiteral("#FDD835");
    return QStringLiteral("#9E9E9E");
}

inline QString statusLabel(const QString &status) {
    if (status == STATUS_ONLINE) return QStringLiteral("Online");
    if (status == STATUS_AWAY) return QStringLiteral("Away");
    if (status == STATUS_BUSY) return QStringLiteral("Busy");
    if (status == STATUS_OFFLINE) return QStringLiteral("Offline");
    return status;
}

// --- Tipovi mrežnih poruka ---
inline const QString MSG_HELLO = QStringLiteral("hello");
inline const QString MSG_BYE = QStringLiteral("bye");
inline const QString MSG_CHAT = QStringLiteral("chat");
inline const QString MSG_PRIVATE = QStringLiteral("private");
inline const QString MSG_PING = QStringLiteral("ping");
inline const QString MSG_PONG = QStringLiteral("pong");
inline const QString MSG_BUZZ = QStringLiteral("buzz");
inline const QString MSG_FILE_OFFER = QStringLiteral("file_offer");
inline const QString MSG_FILE_ACCEPT = QStringLiteral("file_accept");
inline const QString MSG_FILE_REJECT = QStringLiteral("file_reject");
inline const QString MSG_BOARD_POST = QStringLiteral("board_post");
inline const QString MSG_BOARD_SYNC = QStringLiteral("board_sync");
inline const QString MSG_STATUS_UPDATE = QStringLiteral("status");
inline const QString MSG_AVATAR = QStringLiteral("avatar");
inline const QString MSG_REACTION = QStringLiteral("reaction");
inline const QString MSG_PIN = QStringLiteral("pin");
inline const QString MSG_EDIT = QStringLiteral("edit");
inline const QString MSG_DELETE = QStringLiteral("delete");
inline const QString MSG_RECEIPT = QStringLiteral("receipt");
inline const QString MSG_TYPING = QStringLiteral("typing");
inline const QString MSG_ROSTER = QStringLiteral("roster");
inline const QString MSG_HEARTBEAT = QStringLiteral("heartbeat");
inline const QString MSG_TUNNEL = QStringLiteral("tunnel");
inline const QString MSG_CALL_OFFER = QStringLiteral("call_offer");
inline const QString MSG_CALL_RINGING = QStringLiteral("call_ringing");
inline const QString MSG_CALL_ANSWER = QStringLiteral("call_answer");
inline const QString MSG_CALL_END = QStringLiteral("call_end");
inline const QString MSG_ACK = QStringLiteral("ack");
inline const QString MSG_ERROR = QStringLiteral("error");

inline const QString MAIN_CHANNEL = QStringLiteral("Main Channel");

} // namespace bc
