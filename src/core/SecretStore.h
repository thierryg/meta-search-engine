/// @file SecretStore.h
/// Storage of the passwords and of the API keys.
#pragma once

#include "core/Result.h"
#include "core/Source.h"

#include <QMap>
#include <QMutex>

#include <memory>

namespace mse {

/// Credentials of an account. For an API key, only `password` is used.
struct Credentials
{
    QString user;
    QString password;

    [[nodiscard]] bool isEmpty() const { return user.isEmpty() && password.isEmpty(); }
};

/// Interface of the storage. Implementations are thread-safe.
class SecretStore
{
public:
    SecretStore() = default;
    SecretStore(const SecretStore&) = delete;
    SecretStore& operator=(const SecretStore&) = delete;
    virtual ~SecretStore() = default;

    /// Empty credentials when nothing is stored.
    [[nodiscard]] virtual Result<Credentials> read(const QString& key) = 0;
    /// Empty credentials delete the entry.
    [[nodiscard]] virtual Status write(const QString& key, const Credentials& credentials) = 0;
    /// Deletes every entry of the program.
    [[nodiscard]] virtual Status clear() = 0;
    /// False when the secrets disappear with the program.
    [[nodiscard]] virtual bool isPersistent() const = 0;

    /// Key of the account of a source. It contains the host: when a catalog changes the
    /// address of a source, the new server does not receive the credentials.
    [[nodiscard]] static QString keyFor(const Source& source);

    /// The Secret Service of the desktop (GNOME Keyring, KWallet, KeePassXC) when it
    /// answers, otherwise the memory. Never a plain text file.
    [[nodiscard]] static std::unique_ptr<SecretStore> create();
};

/// Keeps the secrets until the program ends.
class MemorySecretStore final : public SecretStore
{
public:
    [[nodiscard]] Result<Credentials> read(const QString& key) override;
    [[nodiscard]] Status write(const QString& key, const Credentials& credentials) override;
    [[nodiscard]] Status clear() override;
    [[nodiscard]] bool isPersistent() const override { return false; }

private:
    QMutex m_mutex;
    QMap<QString, Credentials> m_entries;
};

} // namespace mse
