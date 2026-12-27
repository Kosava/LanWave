#include "TextFormat.h"
#include "Smileys.h"

#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <algorithm>

namespace bc {
namespace textfmt {

const QList<QPair<QString, QStringList>> EMOJI_CATEGORIES = {
    {"Smajlići", {"🙂", "😀", "😂", "😅", "😉", "😍", "😘", "😜", "😎", "🤔",
                  "😐", "😢", "😭", "😡", "😱", "🤯", "🥳", "🥺", "😴", "🤪"}},
    {"Gestovi", {"👍", "👎", "👌", "✌️", "🤞", "👏", "🙌", "🙏", "💪", "🤝", "👋", "🤙"}},
    {"Srca", {"❤️", "🧡", "💛", "💚", "💙", "💜", "🖤", "🤍", "💕", "💔"}},
    {"Simboli", {"🔥", "🎉", "✨", "⭐", "🎶", "⚡", "🍀", "🌙", "☀️", "📎", "🔔", "✅", "❌"}},
    {"Životinje", {"🐶", "🐱", "🐭", "🐹", "🐰", "🦊", "🐻", "🐼", "🐨", "🐯",
                   "🦁", "🐮", "🐷", "🐸", "🐵", "🐔", "🐧", "🐦", "🦆", "🦉",
                   "🐺", "🐗", "🐴", "🦄", "🐝", "🦋", "🐢", "🐍", "🐙", "🦀",
                   "🐟", "🐬", "🐳", "🦈", "🐘", "🦒", "🐪", "🦘"}},
    {"Hrana i piće", {"🍎", "🍌", "🍉", "🍇", "🍓", "🍒", "🍑", "🍍", "🥝", "🍅",
                      "🥑", "🌽", "🥕", "🥔", "🍞", "🧀", "🍗", "🍔", "🍟", "🍕",
                      "🌭", "🌮", "🌯", "🍝", "🍜", "🍣", "🍪", "🍩", "🍰", "🍫",
                      "🍿", "🍺", "☕", "🍷", "🥤"}},
    {"Priroda", {"🌵", "🌲", "🌳", "🌴", "🌱", "🌿", "☘️", "🍁", "🍂", "🍃",
                 "🌺", "🌻", "🌼", "🌷", "🌹", "🌸", "🍄", "🌾", "🌊", "🌈",
                 "⛅", "☁️", "⛄", "❄️", "💧"}},
    {"Predmeti", {"💡", "🔑", "🔒", "📱", "💻", "⌚", "📷", "🎮", "🎧", "📚",
                  "✏️", "📌", "📅", "🎁", "💰", "💎", "🔧", "🔨", "📦"}},
    {"Putovanja", {"🚗", "🚕", "🚌", "🚓", "🚑", "🚒", "🚲", "✈️", "🚀", "🚢",
                   "⛵", "🚂", "🗺️", "🏖️", "🏔️", "🏕️", "🗽", "🏰", "🎡"}},
};

const QHash<QString, QString> GLYPH_TO_SMILEY_KIND = {
    {"🙂", "smile"}, {"😀", "grin"}, {"😢", "sad"}, {"😉", "wink"},
    {"😛", "tongue"}, {"😮", "surprised"}, {"❤️", "heart"}, {"😆", "laugh"},
    {"😐", "neutral"}, {"😎", "cool"}, {"😘", "kiss"}, {"😕", "unsure"},
    {"😂", "laugh_cry"}, {"😅", "sweat"}, {"😍", "heart_eyes"},
    {"😜", "zany"}, {"🤪", "zany"}, {"🤔", "thinking"}, {"😭", "crying"},
    {"😡", "angry"}, {"😱", "shocked"}, {"🤯", "mind_blown"}, {"🥳", "party"},
    {"🥺", "pleading"}, {"😴", "sleepy"},
    {"🧡", "heart_orange"}, {"💛", "heart_yellow"}, {"💚", "heart_green"},
    {"💙", "heart_blue"}, {"💜", "heart_purple"}, {"🖤", "heart_black"},
    {"🤍", "heart_white"},
};

const QList<QPair<QString, QString>> SLASH_COMMANDS = {
    {"/help", "chat.cmd_help"}, {"/clear", "chat.cmd_clear"}, {"/nick", "chat.cmd_nick"},
    {"/join", "chat.cmd_join"}, {"/msg", "chat.cmd_msg"},     {"/me", "chat.cmd_me"},
    {"/whois", "chat.cmd_whois"}, {"/ping", "chat.cmd_ping"}, {"/buzz", "chat.cmd_buzz"},
};

namespace {

const QHash<QString, QString> &emoticonMap() {
    static const QHash<QString, QString> m = {
        {":)", "🙂"}, {":-)", "🙂"}, {":d", "😀"}, {":-d", "😀"},
        {":(", "😢"}, {":-(", "😢"}, {";)", "😉"}, {";-)", "😉"},
        {":p", "😛"}, {":-p", "😛"}, {":o", "😮"}, {":-o", "😮"},
        {"<3", "❤️"}, {":'(", "😢"}, {"xd", "😆"}, {":|", "😐"},
        {"b)", "😎"}, {":*", "😘"}, {":/", "😕"},
    };
    return m;
}

QRegularExpression emoticonRegex() {
    QStringList keys = emoticonMap().keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
        return a.size() != b.size() ? a.size() > b.size() : a < b;
    });
    QStringList esc;
    for (const QString &k : keys) esc << QRegularExpression::escape(k);
    return QRegularExpression(QStringLiteral("(?<!\\S)(") + esc.join('|') + QStringLiteral(")(?!\\S)"),
                              QRegularExpression::CaseInsensitiveOption);
}

QRegularExpression smileyGlyphRegex() {
    QStringList glyphs = GLYPH_TO_SMILEY_KIND.keys();
    std::sort(glyphs.begin(), glyphs.end(), [](const QString &a, const QString &b) {
        return a.size() != b.size() ? a.size() > b.size() : a < b;
    });
    QStringList esc;
    for (const QString &g : glyphs) esc << QRegularExpression::escape(g);
    return QRegularExpression(esc.join('|'));
}

template <typename Fn>
QString replaceAll(const QString &text, const QRegularExpression &re, Fn fn) {
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        out += fn(m);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    return out;
}

} // namespace

QString htmlEscape(const QString &s) {
    QString out;
    out.reserve(s.size() + 8);
    for (const QChar c : s) {
        switch (c.unicode()) {
        case '&': out += QLatin1String("&amp;"); break;
        case '<': out += QLatin1String("&lt;"); break;
        case '>': out += QLatin1String("&gt;"); break;
        case '"': out += QLatin1String("&quot;"); break;
        case '\'': out += QLatin1String("&#x27;"); break;
        default: out += c;
        }
    }
    return out;
}

QString convertEmoticons(const QString &text) {
    static const QRegularExpression re = emoticonRegex();
    return replaceAll(text, re, [](const QRegularExpressionMatch &m) {
        const QString g = m.captured(1);
        return emoticonMap().value(g.toLower(), g);
    });
}

QString linkifyLine(const QString &line) {
    static const QRegularExpression url(QStringLiteral("((?:https?://|www\\.)[^\\s<>\"')\\]]+)"),
                                      QRegularExpression::CaseInsensitiveOption);
    QString out;
    qsizetype last = 0;
    auto it = url.globalMatch(line);
    while (it.hasNext()) {
        const auto m = it.next();
        out += htmlEscape(line.mid(last, m.capturedStart() - last));
        QString part = m.captured(1);
        // Zvezdice i interpunkcija na kraju pripadaju tekstu, ne adresi.
        while (!part.isEmpty() && QStringLiteral("*.,;:!?").contains(part.back())) part.chop(1);
        const QString href = part.startsWith(QLatin1String("http"), Qt::CaseInsensitive) ? part : "http://" + part;
        out += QStringLiteral("<a href=\"%1\" style=\"color:#3f6fb0; text-decoration:underline;\">%2</a>")
                   .arg(htmlEscape(href), htmlEscape(part));
        last = m.capturedStart() + part.size();
    }
    out += htmlEscape(line.mid(last));
    return out;
}

QString applyLiteMarkdown(const QString &textIn) {
    static const QString codeStyle =
        "background-color: rgba(148,164,184,0.25); padding:1px 6px; border-radius:4px; "
        "font-family:'Consolas','Courier New',monospace;";
    static const QRegularExpression code("`([^`\\n]+?)`");
    static const QRegularExpression bold("\\*\\*(.+?)\\*\\*");
    static const QRegularExpression italic("(?<!\\*)\\*(?!\\*)(.+?)(?<!\\*)\\*(?!\\*)");
    static const QRegularExpression ph(QStringLiteral("\\x{0}CODE(\\d+)\\x{0}"));

    QStringList spans;
    QString text = replaceAll(textIn, code, [&](const QRegularExpressionMatch &m) {
        spans << m.captured(1);
        return QString(QChar(0)) + "CODE" + QString::number(spans.size() - 1) + QChar(0);
    });
    text = replaceAll(text, bold, [](const QRegularExpressionMatch &m) { return "<b>" + m.captured(1) + "</b>"; });
    text = replaceAll(text, italic, [](const QRegularExpressionMatch &m) { return "<i>" + m.captured(1) + "</i>"; });
    text = replaceAll(text, ph, [&](const QRegularExpressionMatch &m) {
        return QStringLiteral("<code style=\"%1\">%2</code>").arg(codeStyle, spans.value(m.captured(1).toInt()));
    });
    return text;
}

QString highlightEveryone(const QString &html) {
    static const QRegularExpression re("(?<![\\w<])@everyone(?!\\w)", QRegularExpression::CaseInsensitiveOption);
    return replaceAll(html, re, [](const QRegularExpressionMatch &) {
        return QStringLiteral("<b style=\"color:#c0392b; background-color: rgba(192,57,43,0.12); "
                              "padding:1px 6px; border-radius:4px;\">@everyone</b>");
    });
}

bool textMentionsEveryone(const QString &text) {
    static const QRegularExpression re("(?<![\\w<])@everyone(?!\\w)", QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

QString processLine(const QString &line) {
    // Gotovi linkovi se sklanjaju dok traje markdown, da '*' u adresi ne pokvari HTML.
    static const QRegularExpression link(QStringLiteral("<a href=.*?</a>"));
    static const QRegularExpression ph(QStringLiteral("\\x{0}LINK(\\d+)\\x{0}"));
    QStringList links;
    QString clean = line;
    clean.remove(QChar(0));   // oznake mesta ne smeju da stignu iz poruke
    const QString masked = replaceAll(linkifyLine(clean), link, [&](const QRegularExpressionMatch &m) {
        links << m.captured(0);
        return QString(QChar(0)) + "LINK" + QString::number(links.size() - 1) + QChar(0);
    });
    return replaceAll(highlightEveryone(applyLiteMarkdown(masked)), ph, [&](const QRegularExpressionMatch &m) {
        return links.value(m.captured(1).toInt());
    });
}

QString renderBodyWithQuotes(const QString &text) {
    const QStringList lines = text.split('\n');
    QStringList rendered;
    for (const QString &line : lines) {
        if (line.startsWith("> ") || line.trimmed() == ">") {
            const QString content = line.startsWith("> ") ? line.mid(2) : QString();
            rendered << "<span style=\"background-color: rgba(148,164,184,0.20); padding: 2px 8px; "
                        "border-radius: 6px; color:#5c6773; font-style:italic;\">▎ " + processLine(content) + "</span>";
        } else {
            rendered << processLine(line);
        }
    }
    return rendered.join("<br>");
}

QString renderSmileys(const QString &htmlText) {
    static const QRegularExpression custom = smileyGlyphRegex();
    static const QRegularExpression broad(
        "[\\x{1F300}-\\x{1FAFF}\\x{2600}-\\x{27BF}\\x{1F1E6}-\\x{1F1FF}\\x{2300}-\\x{23FF}\\x{2B00}-\\x{2BFF}]\\x{FE0F}?");
    const int sz = smileys::ICON_SIZE;
    QString out = replaceAll(htmlText, custom, [sz](const QRegularExpressionMatch &m) {
        const QString kind = GLYPH_TO_SMILEY_KIND.value(m.captured(0));
        return QStringLiteral("<img src=\"lwsmiley://%1\" width=\"%2\" height=\"%2\" style=\"vertical-align:middle;\">")
            .arg(kind).arg(sz);
    });
    return replaceAll(out, broad, [sz](const QRegularExpressionMatch &m) {
        return QStringLiteral("<span style=\"font-size:%1px; vertical-align:middle;\">%2</span>")
            .arg(sz).arg(m.captured(0));
    });
}

QString normalizeQtText(QString s) {
    s.replace(QChar(0x2029), QLatin1Char('\n'));
    s.replace(QChar(0x2028), QLatin1Char('\n'));
    return s;
}

QString notificationPreview(const QString &text) {
    QString preview = text.simplified();
    if (preview.size() > 140) {
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, preview);
        boundary.setPosition(140);
        if (!boundary.isAtBoundary()) boundary.toPreviousBoundary();
        preview = preview.left(boundary.position()) + QStringLiteral("…");
    }
    return preview;
}

QString formatDurationMs(int ms) {
    const int total = qMax(0, ms / 1000);
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

} // namespace textfmt
} // namespace bc
