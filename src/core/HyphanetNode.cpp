#include "core/HyphanetNode.h"

#include "core/FcpClient.h"
#include "core/Files.h"
#include "core/LocalPort.h"

#include <QDir>
#include <QFile>
#include <QSet>

#include <thread>

#ifdef MSE_WITH_HYPHANET
#include <QCoreApplication>
#include <QProcess>
#include <QStandardPaths>

#include <future>

#include <signal.h>
#include <sys/prctl.h>
#endif

namespace mse {
namespace {

#ifdef MSE_WITH_HYPHANET
/// Folder of the node: next to the libraries of the engines, or in the build directory.
QString nodeFolder()
{
    const QString program = QCoreApplication::applicationDirPath();
    for (const char* folder : {"/" MSE_HYPHANET_FOLDER, "/../engines/hyphanet"}) {
        if (const QDir found(program + QLatin1String(folder)); found.exists(QStringLiteral("seednodes.fref"))) {
            return found.canonicalPath();
        }
    }
    return {};
}

/// The official node is a Java program, so it has its own process. One thread starts it, watches it
/// with FCP and stops it.
class ProcessBackend final : public HyphanetBackend
{
public:
    ~ProcessBackend() override { stop(); }

    Status start(const QString& directory, quint16 controlPort) override
    {
        stop();
        const QString folder = nodeFolder();
        if (folder.isEmpty()) {
            return fail(ErrorCode::NotFound, QStringLiteral("The files of the Hyphanet node are missing. Install the program again"));
        }
        const QString java = QStandardPaths::findExecutable(QStringLiteral("java"));
        if (java.isEmpty()) {
            return fail(ErrorCode::NotFound, QStringLiteral("Hyphanet needs Java. Install it, for example with the package default-jre-headless"));
        }
        // The addresses of the first nodes come with each version of the node.
        const QString seeds = directory + QStringLiteral("/seednodes.fref");
        const auto known = readFile(folder + QStringLiteral("/seednodes.fref"));
        if (!known) {
            return std::unexpected(known.error());
        }
        if (const auto written = writeFile(seeds, *known); !written) {
            return written;
        }
        std::promise<Status> started;
        auto result = started.get_future();
        m_thread = std::jthread([this, java, arguments = argumentsFor(folder), directory, controlPort, started = std::move(started)](const std::stop_token& stop) mutable {
            run(java, arguments, directory, controlPort, started, stop);
        });
        return result.get();
    }

    State state() override
    {
        const QMutexLocker lock(&m_mutex);
        return m_state;
    }

    void stop() override
    {
        m_thread.request_stop();
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }

private:
    static QStringList argumentsFor(const QString& folder)
    {
        // The libraries repeat some classes: those of the node must be found first.
        QStringList jars{folder + QStringLiteral("/freenet.jar")};
        for (const auto& name : QDir(folder).entryList({QStringLiteral("*.jar")}, QDir::Files, QDir::Name)) {
            if (name != QLatin1String("freenet.jar")) {
                jars.append(folder + u'/' + name);
            }
        }
        // The options are those of the official package.
        return {QStringLiteral("-Xmx512m"), QStringLiteral("-Xss512k"), QStringLiteral("-Djava.awt.headless=true"),
                QStringLiteral("-Djava.net.preferIPv4Stack=false"), QStringLiteral("-Djava.io.tmpdir=tmp"),
                QStringLiteral("--add-opens=java.base/java.lang=ALL-UNNAMED"), QStringLiteral("--add-opens=java.base/java.util=ALL-UNNAMED"),
                QStringLiteral("--add-opens=java.base/java.io=ALL-UNNAMED"),
                QStringLiteral("-cp"), jars.join(u':'), QStringLiteral("freenet.node.NodeStarter"), QStringLiteral("freenet.ini")};
    }

    void run(const QString& java, const QStringList& arguments, const QString& directory, quint16 controlPort, std::promise<Status>& started, const std::stop_token& stop)
    {
        QProcess process;
        process.setWorkingDirectory(directory);
        process.setStandardInputFile(QProcess::nullDevice());
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.setStandardOutputFile(directory + QStringLiteral("/node.log"));
        // The node must not survive a crash of the program. The kernel sends this signal at the end
        // of the thread that started the process, and this one lives as long as the node.
        process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
        process.start(java, arguments);
        if (!process.waitForStarted(10000)) {
            started.set_value(fail(ErrorCode::Unavailable, QStringLiteral("%1 cannot start: %2").arg(java, process.errorString())));
            return;
        }
        publish({.running = true});
        started.set_value({});
        FcpClient control;
        auto next = std::chrono::steady_clock::now();
        while (!stop.stop_requested() && !process.waitForFinished(200) && process.state() != QProcess::NotRunning) {
            if (std::chrono::steady_clock::now() < next) {
                continue;
            }
            // The port opens some seconds after the process, and a busy node can miss an answer.
            if (control.isOpen() || control.open(controlPort, stop)) {
                if (const auto now = control.state(stop)) {
                    publish({true, now->peers, now->received, now->sent});
                }
            }
            next = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        }
        control.close();
        if (process.state() != QProcess::NotRunning) {
            process.terminate(); // The node then saves its data.
            if (!process.waitForFinished(20000)) {
                process.kill();
                process.waitForFinished(2000);
            }
        }
        publish({});
    }

    void publish(const State& state)
    {
        const QMutexLocker lock(&m_mutex);
        m_state = state;
    }

    QMutex m_mutex; ///< Protects m_state.
    State m_state;
    std::jthread m_thread;
};
#endif

constexpr quint16 kWebPort = 8888; ///< Usual ports of Hyphanet, so that its links stay valid.
constexpr quint16 kControlPort = 9481;

} // namespace

std::unique_ptr<HyphanetBackend> createHyphanetBackend()
{
#ifdef MSE_WITH_HYPHANET
    return std::make_unique<ProcessBackend>();
#else
    return nullptr;
#endif
}

QByteArray mergeNodeConfiguration(const QByteArray& existing, const QStringList& options)
{
    QSet<QByteArray> replaced;
    QByteArray text;
    for (const auto& option : options) {
        const QByteArray line = option.toUtf8();
        replaced.insert(line.left(line.indexOf('=')));
        text += line + '\n';
    }
    for (const auto& raw : existing.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (const qsizetype equal = line.indexOf('='); equal > 0 && !replaced.contains(line.left(equal))) {
            text += line + '\n';
        }
    }
    return text + "End\n";
}

HyphanetNode::HyphanetNode(std::unique_ptr<HyphanetBackend> backend, QString directory, OptionsProvider options)
    : m_backend(std::move(backend)), m_directory(std::move(directory)), m_options(std::move(options))
{
}

HyphanetNode::~HyphanetNode()
{
    close();
}

Status HyphanetNode::prepare(quint16 webPort, quint16 controlPort) const
{
    if (!QDir().mkpath(m_directory + QStringLiteral("/tmp"))) {
        return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(m_directory));
    }
    const QString file = m_directory + QStringLiteral("/freenet.ini");
    QByteArray existing;
    if (QFile::exists(file)) {
        auto content = readFile(file);
        if (!content) {
            return std::unexpected(content.error()); // An empty file would give another identity to the node.
        }
        existing = std::move(*content);
    }
    QStringList options = m_options ? m_options() : QStringList();
    // Only this computer reaches the interfaces, and the questions of the first start are answered here.
    for (const auto& section : {QStringLiteral("fproxy"), QStringLiteral("fcp")}) {
        options += {section + QStringLiteral(".enabled=true"), section + QStringLiteral(".ssl=false"), section + QStringLiteral(".bindTo=127.0.0.1"),
                    section + QStringLiteral(".allowedHosts=127.0.0.1"), section + QStringLiteral(".allowedHostsFullAccess=127.0.0.1")};
    }
    options += {QStringLiteral("fproxy.port=%1").arg(webPort), QStringLiteral("fcp.port=%1").arg(controlPort), QStringLiteral("fproxy.hasCompletedWizard=true"),
                // The user has no friend to add by hand: the seed nodes give the first contacts.
                QStringLiteral("node.opennet.enabled=true"), QStringLiteral("security-levels.networkThreatLevel=NORMAL"),
                // The versions come with this program, which verifies them.
                QStringLiteral("node.updater.enabled=false"), QStringLiteral("node.updater.autoupdate=false")};
    return writeFile(file, mergeNodeConfiguration(existing, options));
}

Status HyphanetNode::start()
{
    m_wanted = true;
    const QMutexLocker lock(&m_mutex);
    if (!m_backend) {
        return fail(ErrorCode::Unavailable, QStringLiteral("This program was compiled without Hyphanet"));
    }
    if (m_closed) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    if (m_port != 0) {
        if (m_backend->state().running) {
            return {};
        }
        leave(); // The node stopped alone: it can start again.
    }
    if (!QDir().mkpath(m_directory)) {
        return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(m_directory));
    }
    auto file = std::make_unique<QLockFile>(m_directory + QStringLiteral("/lock"));
    file->setStaleLockTime(0);
    if (!file->tryLock()) {
        return fail(ErrorCode::Unavailable, QStringLiteral("Another process of this program already uses Hyphanet"));
    }
    const quint16 webPort = freeLocalPort(kWebPort);
    const quint16 controlPort = freeLocalPort(kControlPort);
    if (webPort == 0 || controlPort == 0 || webPort == controlPort) {
        return fail(ErrorCode::Unavailable, QStringLiteral("No local port is free"));
    }
    if (const auto prepared = prepare(webPort, controlPort); !prepared) {
        return prepared;
    }
    if (const auto started = m_backend->start(m_directory, controlPort); !started) {
        return started;
    }
    m_lock = std::move(file);
    m_port = webPort;
    return {};
}

HyphanetNode::State HyphanetNode::state()
{
    // During the start and the stop, the answer is "not running" instead of a wait.
    if (!m_mutex.tryLock()) {
        return {};
    }
    const State now = m_port != 0 ? m_backend->state() : State{};
    m_mutex.unlock();
    return now;
}

Result<quint16> HyphanetNode::port(const std::stop_token& stop)
{
    if (const auto started = start(); !started) {
        return std::unexpected(started.error());
    }
    const auto limit = std::chrono::steady_clock::now() + m_patience;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < limit) {
        {
            const QMutexLocker lock(&m_mutex);
            const State now = m_port != 0 ? m_backend->state() : State{};
            if (!now.running) {
                return fail(ErrorCode::Unavailable, QStringLiteral("Hyphanet stopped: see the file node.log in %1").arg(m_directory));
            }
            if (now.isReady()) {
                return m_port;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, QStringLiteral("Cancelled"));
    }
    return fail(ErrorCode::Timeout, QStringLiteral("Hyphanet is not connected yet. The first connection takes some minutes"));
}

void HyphanetNode::leave()
{
    if (std::exchange(m_port, quint16(0)) != 0) {
        m_backend->stop();
        m_lock.reset();
    }
}

void HyphanetNode::pause()
{
    if (!m_wanted.exchange(false)) {
        return;
    }
    m_stopping.start([this] {
        const QMutexLocker lock(&m_mutex);
        if (!m_wanted) {
            leave();
        }
    });
}

void HyphanetNode::close()
{
    const QMutexLocker lock(&m_mutex);
    m_closed = true;
    leave();
}

} // namespace mse
