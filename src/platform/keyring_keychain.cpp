// The keyring as the macOS Keychain: one generic password, its service the
// app's and its account the user's.
#include "keyring.h"

#include <QTimer>

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace {

CFStringRef cfString(const QString &s) {
    return s.toCFString();
}

// A query for the app's item: the service, and more as given.
CFMutableDictionaryRef query(const QString &service) {
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFStringRef s = cfString(service);
    CFDictionarySetValue(q, kSecAttrService, s);
    CFRelease(s);
    return q;
}

} // namespace

namespace Keyring {

void load(QObject *context, const QString &service,
          const std::function<void(const QString &, const QString &, bool)> &done) {
    QString user, password;
    CFMutableDictionaryRef q = query(service);
    CFDictionarySetValue(q, kSecReturnAttributes, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef result = nullptr;
    if (SecItemCopyMatching(q, &result) == errSecSuccess && result && CFGetTypeID(result) == CFDictionaryGetTypeID()) {
        auto item = static_cast<CFDictionaryRef>(result);
        if (auto account = static_cast<CFStringRef>(CFDictionaryGetValue(item, kSecAttrAccount)))
            user = QString::fromCFString(account);
        if (auto data = static_cast<CFDataRef>(CFDictionaryGetValue(item, kSecValueData)))
            password = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), int(CFDataGetLength(data)));
    }
    if (result)
        CFRelease(result);
    CFRelease(q);
    // Answered on the event loop, as the other keyrings do.
    QTimer::singleShot(0, context, [done, user, password] { done(user, password, false); });
}

void store(QObject *context, const QString &service, const QString &label, const QString &user, const QString &password,
           const std::function<void(bool)> &done) {
    // One login kept: the old one goes first.
    CFMutableDictionaryRef old = query(service);
    SecItemDelete(old);
    CFRelease(old);
    CFMutableDictionaryRef q = query(service);
    CFStringRef account = cfString(user), name = cfString(label);
    const QByteArray secret = password.toUtf8();
    CFDataRef data = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(secret.constData()), secret.size());
    CFDictionarySetValue(q, kSecAttrAccount, account);
    CFDictionarySetValue(q, kSecAttrLabel, name);
    CFDictionarySetValue(q, kSecValueData, data);
    const bool ok = SecItemAdd(q, nullptr) == errSecSuccess;
    CFRelease(data);
    CFRelease(name);
    CFRelease(account);
    CFRelease(q);
    QTimer::singleShot(0, context, [done, ok] { done(ok); });
}

void clear(QObject *, const QString &service) {
    CFMutableDictionaryRef q = query(service);
    SecItemDelete(q);
    CFRelease(q);
}

} // namespace Keyring
