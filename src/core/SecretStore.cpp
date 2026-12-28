// The headers of GLib use "signals" as a name, which is a keyword of Qt.
#undef signals
#include <libsecret/secret.h>
#define signals Q_SIGNALS

#include "core/SecretStore.h"

#include <QJsonDocument>

namespace mse {
namespace {

const SecretSchema* schema()
{
    static const SecretSchema instance = [] {
        SecretSchema s{};
        s.name = "io.github.thierryg.meta-search-engine";
        s.flags = SECRET_SCHEMA_NONE;
        s.attributes[0] = {"account", SECRET_SCHEMA_ATTRIBUTE_STRING};
        // The same value for every entry: a deletion needs at least one attribute.
        s.attributes[1] = {"application", SECRET_SCHEMA_ATTRIBUTE_STRING};
        return s;
    }();
    return &instance;
}

constexpr const char* kApplication = "meta-search-engine";

Error takeError(GError* error)
{
    Error result{ErrorCode::Unavailable,
                 QStringLiteral("Password storage: %1").arg(QString::fromUtf8(error->message))};
    g_error_free(error);
    return result;
}

/// Secret Service of the desktop session.
class DesktopSecretStore final : public SecretStore
{
public:
    Result<Credentials> read(const QString& key) override
    {
        GError* error = nullptr;
        gchar* text = secret_password_lookup_sync(schema(), nullptr, &error, "account",
                                                  key.toUtf8().constData(), nullptr);
        if (error) {
            return std::unexpected(takeError(error));
        }
        const auto object = QJsonDocument::fromJson(QByteArray(text)).object();
        secret_password_free(text);
        return Credentials{object[QStringLiteral("user")].toString(),
                           object[QStringLiteral("password")].toString()};
    }

    Status write(const QString& key, const Credentials& credentials) override
    {
        GError* error = nullptr;
        const QByteArray account = key.toUtf8();
        if (credentials.isEmpty()) {
            secret_password_clear_sync(schema(), nullptr, &error, "account", account.constData(), nullptr);
        } else {
            const QByteArray label = "Meta Search Engine: " + account;
            const QByteArray value = QJsonDocument(QJsonObject{{QStringLiteral("user"), credentials.user},
                                                               {QStringLiteral("password"), credentials.password}})
                                         .toJson(QJsonDocument::Compact);
            secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, label.constData(), value.constData(),
                                       nullptr, &error, "account", account.constData(), "application", kApplication, nullptr);
        }
        if (error) {
            return std::unexpected(takeError(error));
        }
        return {};
    }

    Status clear() override
    {
        GError* error = nullptr;
        secret_password_clear_sync(schema(), nullptr, &error, "application", kApplication, nullptr);
        if (error) {
            return std::unexpected(takeError(error));
        }
        return {};
    }

    bool isPersistent() const override { return true; }
};

} // namespace

QString SecretStore::keyFor(const Source& source)
{
    return QStringLiteral("source:%1@%2").arg(source.id, source.host());
}

std::unique_ptr<SecretStore> SecretStore::create()
{
    GError* error = nullptr;
    SecretService* service = secret_service_get_sync(SECRET_SERVICE_NONE, nullptr, &error);
    if (error) {
        g_error_free(error);
        return std::make_unique<MemorySecretStore>();
    }
    g_object_unref(service);
    return std::make_unique<DesktopSecretStore>();
}

Result<Credentials> MemorySecretStore::read(const QString& key)
{
    const QMutexLocker lock(&m_mutex);
    return m_entries.value(key);
}

Status MemorySecretStore::write(const QString& key, const Credentials& credentials)
{
    const QMutexLocker lock(&m_mutex);
    if (credentials.isEmpty()) {
        m_entries.remove(key);
    } else {
        m_entries[key] = credentials;
    }
    return {};
}

Status MemorySecretStore::clear()
{
    const QMutexLocker lock(&m_mutex);
    m_entries.clear();
    return {};
}

} // namespace mse
