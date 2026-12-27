// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Secrets.h"

#undef signals
#include <libsecret/secret.h>

namespace secrets {

static const SecretSchema *anySchema()
{
    static const SecretSchema s = {"io.github.homelabineer.ReoStation", SECRET_SCHEMA_DONT_MATCH_NAME,
                                   {{"host", SECRET_SCHEMA_ATTRIBUTE_STRING}, {"user", SECRET_SCHEMA_ATTRIBUTE_STRING},
                                    {"service", SECRET_SCHEMA_ATTRIBUTE_STRING}, {"type", SECRET_SCHEMA_ATTRIBUTE_STRING},
                                    {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}},
                                   0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    return &s;
}

static GHashTable *table(const Attributes &a)
{
    GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (auto it = a.begin(); it != a.end(); ++it)
        g_hash_table_insert(t, g_strdup(it.key().toUtf8().constData()), g_strdup(it.value().toUtf8().constData()));
    return t;
}

static void take(GError *e, QString *error)
{
    if (!e)
        return;
    if (error)
        *error = QString::fromUtf8(e->message);
    g_error_free(e);
}

Attributes forDevice(const QString &host, const QString &user)
{
    return {{QStringLiteral("service"), QStringLiteral("reostation")}, {QStringLiteral("host"), host}, {QStringLiteral("user"), user}};
}

QString lookup(const Attributes &a, QString *error)
{
    GHashTable *t = table(a);
    GError *e = nullptr;
    gchar *s = secret_password_lookupv_sync(anySchema(), t, nullptr, &e);
    g_hash_table_unref(t);
    take(e, error);
    const QString out = QString::fromUtf8(s);
    secret_password_free(s);
    return out;
}

bool store(const Attributes &a, const QString &label, const QString &password, QString *error)
{
    GHashTable *t = table(a);
    GError *e = nullptr;
    const bool ok = secret_password_storev_sync(anySchema(), t, SECRET_COLLECTION_DEFAULT, label.toUtf8().constData(),
                                                password.toUtf8().constData(), nullptr, &e);
    g_hash_table_unref(t);
    take(e, error);
    return ok;
}

} // namespace secrets
