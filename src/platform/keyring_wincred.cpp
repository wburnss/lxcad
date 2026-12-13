// The keyring as Windows' Credential Manager: one generic credential, named
// after the service, holding the user and the password.
#include "keyring.h"

#include <QTimer>

#include <windows.h>
#include <wincred.h>

namespace Keyring {

void load(QObject *context, const QString &service,
          const std::function<void(const QString &, const QString &, bool)> &done) {
    QString user, password;
    PCREDENTIALW cred = nullptr;
    if (CredReadW(reinterpret_cast<LPCWSTR>(service.utf16()), CRED_TYPE_GENERIC, 0, &cred) && cred) {
        if (cred->UserName)
            user = QString::fromWCharArray(cred->UserName);
        password = QString::fromUtf8(reinterpret_cast<const char *>(cred->CredentialBlob), int(cred->CredentialBlobSize));
        CredFree(cred);
    }
    // Answered on the event loop, as the other keyrings do.
    QTimer::singleShot(0, context, [done, user, password] { done(user, password, false); });
}

void store(QObject *context, const QString &service, const QString &label, const QString &user, const QString &password,
           const std::function<void(bool)> &done) {
    QByteArray secret = password.toUtf8();
    std::wstring target = service.toStdWString(), comment = label.toStdWString(), name = user.toStdWString();
    CREDENTIALW cred = {};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = target.data();
    cred.Comment = comment.data();
    cred.UserName = name.data();
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(secret.data());
    cred.CredentialBlobSize = DWORD(secret.size());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const bool ok = CredWriteW(&cred, 0);
    secret.fill('\0');
    QTimer::singleShot(0, context, [done, ok] { done(ok); });
}

void clear(QObject *context, const QString &service) {
    Q_UNUSED(context);
    CredDeleteW(reinterpret_cast<LPCWSTR>(service.utf16()), CRED_TYPE_GENERIC, 0);
}

} // namespace Keyring
