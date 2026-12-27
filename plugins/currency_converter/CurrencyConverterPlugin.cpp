#include "IPlugin.h"

#include <QMap>
#include <QRegularExpression>
#include <functional>

class CurrencyConverterPlugin : public QObject, public bc::IPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LANWAVE_PLUGIN_IID)
    Q_INTERFACES(bc::IPlugin)
public:
    QString name() const override { return QStringLiteral("Pretvarač valuta"); }
    QString description() const override {
        return QStringLiteral("Otkucaj '!convert 100 eur rsd' za offline konverziju po fiksnom kursu.");
    }
    QString author() const override { return QStringLiteral("LanWave"); }

    void onMessageReceived(const QString &channel, const QString &, const QString &text) override {
        handle(text, [this, channel](const QString &r) { if (app()) app()->sendChatMessage(channel, r); });
    }
    void onPrivateMessage(const QString &senderId, const QString &text) override {
        handle(text, [this, senderId](const QString &r) { if (app()) app()->sendPrivateMessage(senderId, r); });
    }

private:
    static const QMap<QString, double> &rates() {
        static const QMap<QString, double> r{{"AUD", 0.61}, {"CAD", 0.68}, {"CHF", 1.04}, {"EUR", 1.0},
                                             {"GBP", 1.17}, {"JPY", 0.0061}, {"RSD", 0.00853}, {"USD", 0.92}};
        return r;
    }
    void handle(const QString &text, const std::function<void(const QString &)> &respond) {
        static const QRegularExpression re(QStringLiteral(R"(^!convert\s+([\d.,]+)\s+([a-zA-Z]{3})\s+([a-zA-Z]{3})\s*$)"),
                                           QRegularExpression::CaseInsensitiveOption);
        const auto m = re.match(text.trimmed());
        if (!m.hasMatch()) return;
        const QString from = m.captured(2).toUpper(), to = m.captured(3).toUpper();
        bool ok = false;
        QString amountStr = m.captured(1);
        amountStr.replace(',', '.');
        const double amount = amountStr.toDouble(&ok);
        if (!ok) return;
        if (!rates().contains(from) || !rates().contains(to)) {
            respond(QStringLiteral("[Pretvarač valuta] Nepoznata valuta. Podržano: %1").arg(rates().keys().join(", ")));
            return;
        }
        const double result = amount * rates().value(from) / rates().value(to);
        respond(QStringLiteral("[Pretvarač valuta] %1 %2 ≈ %3 %4 (fiksni offline kurs)")
                    .arg(amount, 0, 'g', 6).arg(from).arg(result, 0, 'f', 2).arg(to));
    }
};

#include "CurrencyConverterPlugin.moc"
