#include "core/I2pService.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <array>
#include <thread>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef MSE_WITH_I2P
#include <dlfcn.h>
#include <mse_i2p.h>
#endif

namespace mse {
namespace {

#ifdef MSE_WITH_I2P
class LibraryBackend final : public I2pBackend
{
public:
    Status start(const QString& directory, const QStringList& options, quint16 proxyPort) override
    {
        // The certificates are next to the library, wherever the program is installed.
        Dl_info library{};
        QString folder;
        if (::dladdr(reinterpret_cast<const void*>(&mse_i2p_start), &library) != 0) {
            folder = QFileInfo(QFile::decodeName(library.dli_fname)).canonicalPath() + QStringLiteral("/i2p-certificates");
        }
        std::array<char, 256> problem{};
        const int result = mse_i2p_start(QFile::encodeName(directory).constData(), QFile::encodeName(folder).constData(), options.join(u'\n').toUtf8().constData(), proxyPort, problem.data(), int(problem.size()));
        return result == 0 ? Status{} : fail(ErrorCode::Unavailable, QStringLiteral("I2P did not start: %1").arg(QString::fromUtf8(problem.data())));
    }

    State state() override
    {
        mse_i2p_status now{};
        mse_i2p_get_status(&now);
        return {now.running != 0, now.routers, now.inbound, now.outbound, now.ready != 0, now.received, now.sent};
    }

    void stop() override { mse_i2p_stop(); }
};
#endif

/// A port of this computer that nothing uses now.
quint16 freePort()
{
    const int descriptor = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    auto* raw = reinterpret_cast<sockaddr*>(&address);
    const bool found = descriptor >= 0 && ::bind(descriptor, raw, size) == 0 && ::getsockname(descriptor, raw, &size) == 0;
    if (descriptor >= 0) {
        ::close(descriptor);
    }
    return found ? ntohs(address.sin_port) : quint16(0);
}

} // namespace

std::unique_ptr<I2pBackend> createI2pBackend()
{
#ifdef MSE_WITH_I2P
    return std::make_unique<LibraryBackend>();
#else
    return nullptr;
#endif
}

I2pService::I2pService(std::unique_ptr<I2pBackend> backend, QString directory, OptionsProvider options)
    : m_backend(std::move(backend)), m_directory(std::move(directory)), m_options(std::move(options))
{
}

I2pService::~I2pService()
{
    close();
}

Status I2pService::start()
{
    m_wanted = true;
    const QMutexLocker lock(&m_mutex);
    if (!m_backend) {
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without I2P"));
    }
    if (m_closed) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    if (m_port != 0) {
        return {};
    }
    if (m_left) {
        return fail(ErrorCode::Unavailable, QStringLiteral("I2P was stopped. Restart the program to use it again"));
    }
    if (!QDir().mkpath(m_directory)) {
        return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(m_directory));
    }
    auto file = std::make_unique<QLockFile>(m_directory + QStringLiteral("/lock"));
    file->setStaleLockTime(0);
    if (!file->tryLock()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Another process of this program already uses I2P"));
    }
    const quint16 port = freePort();
    if (port == 0) {
        return fail(ErrorCode::Unavailable, QStringLiteral("No local port is free"));
    }
    if (const auto started = m_backend->start(m_directory, m_options ? m_options() : QStringList(), port); !started) {
        return started;
    }
    m_lock = std::move(file);
    m_port = port;
    return {};
}

I2pService::State I2pService::state()
{
    // During the start, the answer is "not running" instead of a wait.
    if (!m_mutex.tryLock()) {
        return {};
    }
    const State now = m_port != 0 ? m_backend->state() : State{};
    m_mutex.unlock();
    return now;
}

Result<quint16> I2pService::port(const std::stop_token& stop)
{
    if (const auto started = start(); !started) {
        return std::unexpected(started.error());
    }
    const auto limit = std::chrono::steady_clock::now() + m_patience;
    State now;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < limit) {
        {
            const QMutexLocker lock(&m_mutex);
            now = m_port != 0 ? m_backend->state() : State{};
            if (!now.running) {
                return fail(ErrorCode::Unavailable, QStringLiteral("I2P stopped"));
            }
            if (now.ready) {
                return m_port;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
    }
    return fail(ErrorCode::Timeout, QStringLiteral("I2P is not connected yet (%1 known computers). The first connection takes some minutes").arg(now.routers));
}

void I2pService::pause()
{
    if (!m_wanted.exchange(false)) {
        return;
    }
    m_stopping.start([this] {
        const QMutexLocker lock(&m_mutex);
        if (!m_wanted && std::exchange(m_port, quint16(0)) != 0) {
            m_backend->stop();
            m_left = true;
            m_lock.reset();
        }
    });
}

void I2pService::close()
{
    const QMutexLocker lock(&m_mutex);
    m_closed = true;
    if (std::exchange(m_port, quint16(0)) != 0) {
        m_backend->stop();
    }
}

} // namespace mse
