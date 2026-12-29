// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Windows keeps them in its Credential Manager, encrypted for the person who is signed in.
#include "Secrets.h"

#include <QStringList>
#include <qt_windows.h>
#include <wincred.h>

namespace secrets {

static QString target(const Attributes &a)
{
    QStringList parts{QStringLiteral("ReoStation")};
    for (auto it = a.begin(); it != a.end(); ++it) // a map, so always in the same order
        parts << it.key() + u'=' + it.value();
    return parts.join(u'/');
}

static void explain(QString *error)
{
    if (error)
        *error = qt_error_string(int(GetLastError())).trimmed();
}

Attributes forDevice(const QString &host, const QString &user)
{
    return {{QStringLiteral("service"), QStringLiteral("reostation")}, {QStringLiteral("host"), host}, {QStringLiteral("user"), user}};
}

QString lookup(const Attributes &a, QString *error)
{
    CREDENTIALW *c = nullptr;
    if (!CredReadW(reinterpret_cast<LPCWSTR>(target(a).utf16()), CRED_TYPE_GENERIC, 0, &c)) {
        if (GetLastError() != ERROR_NOT_FOUND)
            explain(error);
        return {};
    }
    const QString out = QString::fromUtf8(reinterpret_cast<const char *>(c->CredentialBlob), qsizetype(c->CredentialBlobSize));
    SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
    CredFree(c);
    return out;
}

bool store(const Attributes &a, const QString &label, const QString &password, QString *error)
{
    const QString name = target(a), user = a.value(QStringLiteral("user"));
    QByteArray secret = password.toUtf8();
    CREDENTIALW c = {};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = reinterpret_cast<LPWSTR>(const_cast<ushort *>(name.utf16()));
    c.Comment = reinterpret_cast<LPWSTR>(const_cast<ushort *>(label.utf16()));
    c.UserName = reinterpret_cast<LPWSTR>(const_cast<ushort *>(user.utf16()));
    c.CredentialBlob = reinterpret_cast<LPBYTE>(secret.data());
    c.CredentialBlobSize = DWORD(secret.size());
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const bool ok = CredWriteW(&c, 0);
    if (!ok)
        explain(error);
    SecureZeroMemory(secret.data(), size_t(secret.size()));
    return ok;
}

} // namespace secrets
