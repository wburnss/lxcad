// The keyring through libsecret's secret-tool (Linux).
#include "keyring.h"

#include <QProcess>
#include <QRegularExpression>

namespace Keyring {

void load(QObject *context, const QString &service,
          const std::function<void(const QString &, const QString &, bool)> &done) {
    // `secret-tool search` prints the attributes and the secret of the saved login.
    auto *process = new QProcess(context);
    QObject::connect(process, &QProcess::finished, context, [process, done](int code) {
        process->deleteLater();
        if (code != 0) {
            done(QString(), QString(), false);
            return;
        }
        const QString text = QString::fromUtf8(process->readAllStandardOutput() + process->readAllStandardError());
        static const QRegularExpression userLine(QStringLiteral("^attribute\\.user = (.*)$"), QRegularExpression::MultilineOption);
        static const QRegularExpression secretLine(QStringLiteral("^secret = (.*)$"), QRegularExpression::MultilineOption);
        done(userLine.match(text).captured(1).trimmed(), secretLine.match(text).captured(1), false);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        done(QString(), QString(), true);
    });
    process->start(QStringLiteral("secret-tool"), {QStringLiteral("search"), QStringLiteral("--unlock"), QStringLiteral("service"), service});
}

void store(QObject *context, const QString &service, const QString &label, const QString &user, const QString &password,
           const std::function<void(bool)> &done) {
    auto *process = new QProcess(context);
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QObject::connect(process, &QProcess::finished, context, [done](int code) { done(code == 0); });
    QObject::connect(process, &QProcess::errorOccurred, context, [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        done(false);
    });
    process->start(QStringLiteral("secret-tool"),
                   {QStringLiteral("store"), QStringLiteral("--label"), label, QStringLiteral("service"), service,
                    QStringLiteral("user"), user});
    // On its standard input, never its command line.
    process->write(password.toUtf8());
    process->closeWriteChannel();
}

void clear(QObject *context, const QString &service) {
    auto *process = new QProcess(context);
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->start(QStringLiteral("secret-tool"), {QStringLiteral("clear"), QStringLiteral("service"), service});
}

} // namespace Keyring
