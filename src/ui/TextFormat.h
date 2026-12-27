// Obrada teksta poruka: emotikoni, linkovi, lite-markdown, citati, @everyone,
// zamena emoji glifova nacrtanim smajlijima. Čiste funkcije (bez UI zavisnosti)
// - koriste se i za prikaz i za testove; izvoz (TXT/HTML) NE koristi renderSmileys.
#pragma once
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace bc {
namespace textfmt {

extern const QList<QPair<QString, QStringList>> EMOJI_CATEGORIES;   // redosled bitan
extern const QHash<QString, QString> GLYPH_TO_SMILEY_KIND;
extern const QList<QPair<QString, QString>> SLASH_COMMANDS;         // (komanda, i18n ključ)

QString htmlEscape(const QString &s);              // kao Python html.escape(quote=True)
QString convertEmoticons(const QString &text);     // ":)" -> "🙂"
QString linkifyLine(const QString &line);
QString applyLiteMarkdown(const QString &escaped);
QString highlightEveryone(const QString &html);
QString processLine(const QString &line);
QString renderBodyWithQuotes(const QString &text);
QString renderSmileys(const QString &html);        // samo za prikaz u QTextBrowser-u
QString normalizeQtText(QString s);                // U+2028/2029 -> '\n'
QString notificationPreview(const QString &text);
QString formatDurationMs(int ms);                  // "m:ss"
bool textMentionsEveryone(const QString &text);

} // namespace textfmt
} // namespace bc
