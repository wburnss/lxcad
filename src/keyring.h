#pragma once

#include <QObject>
#include <QString>

#include <functional>

// The system's keyring, for one saved login under a service name: libsecret
// (secret-tool) on Linux, the Keychain on macOS. The password goes straight
// between the keyring and the caller, never into a file.
namespace Keyring {
// The saved user and password, or empty ones, given to `done` (later, on the
// event loop). `missing` is set when there is no keyring to ask.
void load(QObject *context, const QString &service,
          const std::function<void(const QString &user, const QString &password, bool missing)> &done);
// Saves the login; `done` gets whether the keyring kept it.
void store(QObject *context, const QString &service, const QString &label, const QString &user, const QString &password,
           const std::function<void(bool ok)> &done);
// Forgets it.
void clear(QObject *context, const QString &service);
} // namespace Keyring
