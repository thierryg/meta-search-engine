#include "core/TorService.h"

#include "core/Files.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef MSE_WITH_TOR
#include <dlfcn.h>
#include <mse_tor.h>
#endif

namespace mse {
namespace {

constexpr int kMaxProcesses = 8;
constexpr int kAnswerLimit = 5000; // Milliseconds.

/// Text between quotes, with the escapes of the configuration of Tor.
QByteArray quoted(const QByteArray& text)
{
    QByteArray result = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            result += '\\';
        }
        result += c;
    }
    return result + '"';
}

#ifdef MSE_WITH_TOR
class LibraryBackend final : public TorBackend
{
public:
    int start(const QString& configuration) override { return mse_tor_start(QFile::encodeName(configuration).constData()); }
    void join() override { mse_tor_join(); }
};
#endif

/// Countries of the addresses, next to the library. Empty without them.
QByteArray countryFile()
{
#ifdef MSE_WITH_TOR
    Dl_info library{};
    if (::dladdr(reinterpret_cast<const void*>(&mse_tor_start), &library) != 0) {
        const QString path = QFileInfo(QFile::decodeName(library.dli_fname)).canonicalPath() + QStringLiteral("/tor-data/geoip");
        return QFileInfo::exists(path) && QFileInfo::exists(path + u'6') ? QFile::encodeName(path) : QByteArray();
    }
#endif
    return {};
}

} // namespace

std::unique_ptr<TorBackend> createTorBackend()
{
#ifdef MSE_WITH_TOR
    return std::make_unique<LibraryBackend>();
#else
    return nullptr;
#endif
}

TorService::TorService(std::unique_ptr<TorBackend> backend, QString directory, OptionsProvider options)
    : m_backend(std::move(backend)), m_directory(std::move(directory)), m_options(std::move(options))
{
}

TorService::~TorService()
{
    close();
}

Status TorService::start()
{
    const QMutexLocker lock(&m_mutex);
    if (!m_backend) {
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without Tor"));
    }
    if (m_closed) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    if (m_control >= 0) {
        if (std::exchange(m_paused, false)) {
            const auto resumed = ask("SETCONF DisableNetwork=0");
            return resumed ? Status{} : std::unexpected(resumed.error());
        }
        return {};
    }
    // Tor locks its data. A second process of this program uses another directory.
    const QString common = m_directory;
    for (int number = 2; !m_lock; ++number) {
        if (!QDir().mkpath(m_directory)) {
            return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(m_directory));
        }
        auto file = std::make_unique<QLockFile>(m_directory + QStringLiteral("/lock"));
        file->setStaleLockTime(0);
        if (file->tryLock()) {
            m_lock = std::move(file);
        } else if (number > kMaxProcesses) {
            return fail(ErrorCode::Unavailable, QStringLiteral("Too many processes of this program use Tor"));
        } else {
            m_directory = common + u'-' + QString::number(number);
        }
    }
    QFile::remove(m_directory + QStringLiteral("/log"));
    if (const auto written = writeConfiguration(); !written) {
        return std::unexpected(written.error());
    }
    m_control = m_backend->start(m_directory + QStringLiteral("/torrc"));
    if (m_control < 0) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Tor did not start: see the file log in %1").arg(m_directory));
    }
    ::fcntl(m_control, F_SETFD, FD_CLOEXEC);
    return {};
}

Result<bool> TorService::writeConfiguration()
{
    const QByteArray directory = QFile::encodeName(m_directory);
    QByteArray configuration = "DataDirectory " + quoted(directory + "/data") +
                               "\nSocksPort 127.0.0.1:auto\nClientOnly 1\n"
                               // The debugger stays usable, and the signals belong to the application.
                               "DisableDebuggerAttachment 0\n__DisableSignalHandlers 1\nAvoidDiskWrites 1\n"
                               "Log " + quoted("notice file " + directory + "/log") + '\n';
    if (const QByteArray countries = countryFile(); !countries.isEmpty()) {
        configuration += "GeoIPFile " + quoted(countries) + "\nGeoIPv6File " + quoted(countries + '6') + '\n';
    }
    if (m_options) {
        configuration += m_options().join(u'\n').toUtf8() + '\n';
    }
    if (configuration == std::exchange(m_configuration, configuration)) {
        return false;
    }
    const auto written = writeFile(m_directory + QStringLiteral("/torrc"), configuration);
    return written ? Result<bool>(true) : std::unexpected(written.error());
}

void TorService::applyOptions()
{
    const QMutexLocker lock(&m_mutex);
    if (m_control < 0 || m_closed) {
        return;
    }
    const auto changed = writeConfiguration();
    if (!changed) {
        qWarning("Tor: %s", qPrintable(changed.error().message));
    } else if (*changed) {
        if (const auto done = ask("SIGNAL RELOAD"); !done) {
            qWarning("Tor: %s", qPrintable(done.error().message));
        } else if (m_paused) {
            static_cast<void>(ask("SETCONF DisableNetwork=1"));
        }
    }
}

void TorService::pause()
{
    const QMutexLocker lock(&m_mutex);
    if (m_control >= 0 && !std::exchange(m_paused, true)) {
        static_cast<void>(ask("SETCONF DisableNetwork=1"));
    }
}

Result<QByteArray> TorService::ask(const QByteArray& command)
{
    const auto lost = [this] {
        return fail(ErrorCode::Unavailable, QStringLiteral("Tor stopped: see the file log in %1").arg(m_directory));
    };
    if (m_control < 0) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Tor is not started"));
    }
    const QByteArray line = command + "\r\n";
    if (::send(m_control, line.constData(), size_t(line.size()), MSG_NOSIGNAL) != line.size()) {
        return lost();
    }
    QByteArray answer;
    char buffer[2048];
    // The last line has a space after its code: "250 OK".
    static const QRegularExpression last(QStringLiteral("(?:^|\\r\\n)(\\d{3}) [^\\r]*\\r\\n$"));
    for (;;) {
        pollfd waiting{m_control, POLLIN, 0};
        if (::poll(&waiting, 1, kAnswerLimit) <= 0) {
            return fail(ErrorCode::Timeout, QStringLiteral("Tor does not answer"));
        }
        const auto count = ::recv(m_control, buffer, sizeof buffer, 0);
        if (count <= 0) {
            return lost();
        }
        answer.append(buffer, qsizetype(count));
        if (const auto match = last.match(QString::fromLatin1(answer)); match.hasMatch()) {
            return match.captured(1) == QLatin1String("250") ? Result<QByteArray>(answer)
                                                             : fail(ErrorCode::Unavailable, QString::fromUtf8(answer).simplified());
        }
    }
}

TorService::State TorService::readState()
{
    const auto answer = m_paused ? fail(ErrorCode::Unavailable, {}) : ask("GETINFO status/bootstrap-phase");
    if (!answer) {
        return {};
    }
    static const QRegularExpression pattern(QStringLiteral("PROGRESS=(\\d+).*SUMMARY=\"([^\"]*)\""));
    const auto match = pattern.match(QString::fromUtf8(*answer));
    return {true, match.captured(1).toInt(), match.captured(2)};
}

TorService::State TorService::state()
{
    const QMutexLocker lock(&m_mutex);
    return m_control < 0 ? State{} : readState();
}

Result<quint16> TorService::port(const std::stop_token& stop)
{
    if (const auto started = start(); !started) {
        return std::unexpected(started.error());
    }
    const auto limit = std::chrono::steady_clock::now() + m_patience;
    State now;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < limit) {
        {
            const QMutexLocker lock(&m_mutex);
            now = readState();
            if (!now.running) {
                return fail(ErrorCode::Unavailable, QStringLiteral("Tor stopped: see the file log in %1").arg(m_directory));
            }
            if (now.progress == 100) {
                const auto answer = ask("GETINFO net/listeners/socks");
                static const QRegularExpression address(QStringLiteral("127\\.0\\.0\\.1:(\\d+)"));
                const auto match = address.match(QString::fromLatin1(answer.value_or(QByteArray())));
                return match.hasMatch() ? Result<quint16>(quint16(match.captured(1).toUInt()))
                                        : fail(ErrorCode::Unavailable, QStringLiteral("Tor gives no local port"));
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
    }
    return fail(ErrorCode::Timeout, QStringLiteral("Tor is not connected yet (%1 %, %2)").arg(now.progress).arg(now.summary));
}

QPair<quint64, quint64> TorService::traffic()
{
    const QMutexLocker lock(&m_mutex);
    const auto answer = m_control < 0 ? fail(ErrorCode::Unavailable, {}) : ask("GETINFO traffic/read traffic/written");
    static const QRegularExpression pattern(QStringLiteral("traffic/read=(\\d+)[\\s\\S]*traffic/written=(\\d+)"));
    const auto match = pattern.match(QString::fromLatin1(answer.value_or(QByteArray())));
    return {match.captured(1).toULongLong(), match.captured(2).toULongLong()};
}

Status TorService::renewCircuits()
{
    const QMutexLocker lock(&m_mutex);
    const auto answer = ask("SIGNAL NEWNYM");
    return answer ? Status{} : std::unexpected(answer.error());
}

void TorService::close()
{
    const QMutexLocker lock(&m_mutex);
    m_closed = true;
    if (m_control >= 0) {
        ::close(std::exchange(m_control, -1)); // Tor ends when its owner leaves.
        m_backend->join();
    }
}

} // namespace mse
