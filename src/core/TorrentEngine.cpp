#include "core/TorrentEngine.h"

#include "core/Bandwidth.h"

#include "core/Files.h"
#include "core/HttpDownloader.h"

#include <QDir>
#include <QRegularExpression>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSet>

#include <libtorrent/ip_filter.hpp>
#include <libtorrent/session_stats.hpp>
#include <libtorrent/address.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>

#include <array>
#include <mutex>
#include <sstream>
#include <thread>

namespace lt = libtorrent;

namespace mse {
namespace {

constexpr auto kSaveInterval = std::chrono::seconds(30);
constexpr qint64 kMaxTorrentFile = 16 * 1024 * 1024;

const QString kPrefix = QStringLiteral("torrent:");

QString idOf(const lt::info_hash_t& hashes)
{
    std::ostringstream text;
    if (hashes.has_v1()) {
        text << hashes.v1;
    } else {
        text << hashes.v2;
    }
    return kPrefix + QString::fromStdString(text.str());
}

lt::settings_pack settingsOf(const TorrentOptions& options)
{
    lt::settings_pack pack;
    const std::string port = std::to_string(options.port);
    pack.set_str(lt::settings_pack::user_agent, "meta-search-engine/" MSE_VERSION " libtorrent/" LIBTORRENT_VERSION);
    pack.set_str(lt::settings_pack::listen_interfaces, "0.0.0.0:" + port + ",[::]:" + port);
    pack.set_int(lt::settings_pack::alert_mask, lt::alert_category::error | lt::alert_category::status | lt::alert_category::storage);
    pack.set_int(lt::settings_pack::download_rate_limit, options.maxDownload * 1024);
    pack.set_int(lt::settings_pack::upload_rate_limit, options.maxUpload * 1024);
    pack.set_int(lt::settings_pack::active_downloads, options.parallel);
    pack.set_bool(lt::settings_pack::enable_dht, options.dht);
    pack.set_bool(lt::settings_pack::enable_lsd, options.lsd);
    pack.set_bool(lt::settings_pack::enable_upnp, options.openPort);
    pack.set_bool(lt::settings_pack::enable_natpmp, options.openPort);
    const int encryption = options.encrypt ? lt::settings_pack::pe_forced : lt::settings_pack::pe_enabled;
    pack.set_int(lt::settings_pack::out_enc_policy, encryption);
    pack.set_int(lt::settings_pack::in_enc_policy, encryption);
    // Else only the beginning of the connection would be encrypted.
    pack.set_int(lt::settings_pack::allowed_enc_level, options.encrypt ? lt::settings_pack::pe_rc4 : lt::settings_pack::pe_both);
    pack.set_bool(lt::settings_pack::prefer_rc4, true);
    pack.set_int(lt::settings_pack::stop_tracker_timeout, 2);
    for (const auto& [name, value] : options.native) {
        const int id = lt::setting_by_name(name.toStdString());
        bool number = false;
        const int integer = value == QLatin1String("true") ? 1 : value == QLatin1String("false") ? 0 : value.toInt(&number);
        if (id < 0) {
            qWarning("Torrents: unknown option %s", qPrintable(name));
        } else if ((id & lt::settings_pack::type_mask) == lt::settings_pack::string_type_base) {
            pack.set_str(id, value.toStdString());
        } else if ((id & lt::settings_pack::type_mask) == lt::settings_pack::bool_type_base) {
            pack.set_bool(id, integer != 0);
        } else if (number) {
            pack.set_int(id, integer);
        }
    }
    return pack;
}

/// What the resume data of libtorrent does not tell.
struct Record
{
    bool moved{false};   ///< The files are in the folder of the finished downloads.
    bool retired{false}; ///< Complete and no longer sent: only an entry of the list.
    QString name;
    QString path;
    qint64 size{-1};
};

} // namespace

QList<AddressRange> readAddressFilter(const QByteArray& text)
{
    static const QRegularExpression pattern(QStringLiteral("([0-9.]{7,15})\\s*-\\s*([0-9.]{7,15})\\s*(?:,\\s*(\\d+))?"));
    static const QRegularExpression zeros(QStringLiteral("\\b0+(?=\\d)")); // "001.002.003.000" is decimal here.
    constexpr int kAccepted = 128;
    QList<AddressRange> ranges;
    for (const auto& line : text.split('\n')) {
        if (line.startsWith('#')) {
            continue;
        }
        const auto match = pattern.match(QString::fromLatin1(line));
        if (match.hasMatch() && (match.captured(3).isEmpty() || match.captured(3).toInt() < kAccepted)) {
            ranges.append({match.captured(1).remove(zeros), match.captured(2).remove(zeros)});
        }
    }
    return ranges;
}

/// Session of libtorrent with the thread that reads its events.
class TorrentEngine::Session
{
public:
    Session(QString directory, OptionsProvider provider) : m_directory(std::move(directory)), m_provider(std::move(provider))
    {
        readRecords();
    }
    ~Session() { stop(); }

    [[nodiscard]] QString resumePath(const QString& id) const
    {
        return QStringLiteral("%1/%2.resume").arg(m_directory, id.mid(kPrefix.size()));
    }
    [[nodiscard]] QStringList savedTorrents() const
    {
        return QDir(m_directory).entryList({QStringLiteral("*.resume")}, QDir::Files);
    }
    [[nodiscard]] bool isRunning() const { return m_session != nullptr; }

    void start()
    {
        if (m_session) {
            return;
        }
        const TorrentOptions options = m_provider();
        lt::session_params parameters;
        if (const auto saved = readFile(m_directory + QStringLiteral("/session"))) {
            lt::error_code ignored;
            const auto node = lt::bdecode(lt::span<const char>(saved->constData(), saved->size()), ignored);
            if (!ignored) {
                parameters = lt::read_session_params(node, lt::session_handle::save_dht_state);
            }
        }
        parameters.settings = settingsOf(options);
        m_session = std::make_unique<lt::session>(std::move(parameters));
        applyFilter(options);
        for (const auto& name : savedTorrents()) {
            const auto content = readFile(m_directory + u'/' + name);
            lt::error_code error;
            auto torrent = lt::read_resume_data(lt::span<const char>(content ? content->constData() : "", content ? content->size() : 0), error);
            if (error) {
                qWarning("Torrents: %s: %s", qPrintable(name), error.message().c_str());
                continue;
            }
            const QString id = idOf(torrent.info_hashes);
            const QString title = QString::fromStdString(torrent.ti ? torrent.ti->name() : torrent.name);
            if (m_records.value(id).moved && !QFileInfo::exists(QDir(QFile::decodeName(torrent.save_path.c_str())).filePath(title))) {
                m_records.remove(id); // The user deleted or moved the files: do not download them again.
                QFile::remove(resumePath(id));
                continue;
            }
            if (!m_records.contains(id)) {
                m_records.insert(id, {});
            }
            m_session->async_add_torrent(std::move(torrent));
        }
        m_thread = std::jthread([this](const std::stop_token& stop) { run(stop); });
    }

    void stop()
    {
        if (!m_session) {
            return;
        }
        m_thread.request_stop();
        m_thread.join();
        m_session->pause();
        int waiting = requestSave(lt::torrent_handle::save_info_dict);
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (waiting > 0 && std::chrono::steady_clock::now() < limit) {
            waiting -= readAlerts(std::chrono::milliseconds(200));
        }
        const auto state = lt::write_session_params_buf(m_session->session_state(lt::session_handle::save_dht_state), lt::session_handle::save_dht_state);
        store(m_directory + QStringLiteral("/session"), state);
        m_session.reset();
    }

    Status add(lt::add_torrent_params torrent)
    {
        const TorrentOptions options = m_provider();
        const QString id = idOf(torrent.info_hashes);
        for (const QString& folder : {options.incomplete, m_directory}) {
            if (!QDir().mkpath(folder)) {
                return fail(ErrorCode::Io, QStringLiteral("The folder %1 cannot be created").arg(folder));
            }
        }
        torrent.save_path = QFile::encodeName(options.incomplete).toStdString();
        torrent.flags |= lt::torrent_flags::duplicate_is_error;
        torrent.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
        torrent.flags |= options.startPaused ? lt::torrent_flags::paused : lt::torrent_flags::auto_managed;
        torrent.flags |= options.dht ? lt::torrent_flags_t{} : lt::torrent_flags::disable_dht;
        torrent.flags |= options.lsd ? lt::torrent_flags_t{} : lt::torrent_flags::disable_lsd;
        torrent.flags |= options.pex ? lt::torrent_flags_t{} : lt::torrent_flags::disable_pex;
        torrent.flags |= options.sequential ? lt::torrent_flags::sequential_download : lt::torrent_flags_t{};
        torrent.storage_mode = options.preallocate ? lt::storage_mode_allocate : lt::storage_mode_sparse;
        torrent.max_connections = options.peersPerTorrent;
        torrent.max_uploads = options.uploadsPerTorrent;
        // The content of a magnet link is unknown here: it can be private only with a torrent file.
        if (!torrent.ti || !torrent.ti->priv()) {
            for (const auto& tracker : options.trackers) {
                torrent.trackers.push_back(tracker.toStdString());
            }
        }
        lt::error_code error;
        const auto handle = m_session->add_torrent(std::move(torrent), error);
        if (error == lt::errors::duplicate_torrent) {
            return fail(ErrorCode::InvalidArgument, QStringLiteral("This torrent is already in the list"));
        }
        if (error) {
            return fail(ErrorCode::Format, QString::fromStdString(error.message()));
        }
        {
            const std::unique_lock lock(m_mutex);
            m_records.insert(id, {});
            writeRecords();
        }
        handle.save_resume_data(lt::torrent_handle::save_info_dict);
        return {};
    }

    [[nodiscard]] QList<Transfer> transfers()
    {
        QList<Transfer> list;
        QMap<QString, Record> records;
        {
            const std::unique_lock lock(m_mutex);
            records = m_records;
        }
        for (auto it = records.cbegin(); it != records.cend(); ++it) {
            if (it->retired) {
                Transfer transfer;
                transfer.id = it.key();
                transfer.protocol = Protocol::Torrent;
                transfer.name = it->name;
                transfer.state = TransferState::Finished;
                transfer.size = transfer.done = it->size;
                transfer.path = it->path;
                list.append(transfer);
            }
        }
        for (const auto& status : statuses()) {
            list.append(describe(status, records.value(idOf(status.info_hashes))));
        }
        return list;
    }

    /// Runs an action on a torrent. False when it is not in the session.
    template <typename Action> bool with(const QString& id, Action action)
    {
        for (const auto& handle : handles()) {
            if (idOf(handle.info_hashes()) == id) {
                action(handle);
                return true;
            }
        }
        return false;
    }

    bool remove(const QString& id)
    {
        bool known = false;
        const bool active = with(id, [this, &id, &known](const lt::torrent_handle& handle) {
            const std::unique_lock lock(m_mutex);
            const bool keep = m_records.value(id).moved;
            m_session->remove_torrent(handle, keep ? lt::remove_flags_t{} : lt::session::delete_files);
            known = true;
        });
        const std::unique_lock lock(m_mutex);
        known = m_records.remove(id) > 0 || active;
        m_removed.insert(id); // Resume data may still arrive for it.
        QFile::remove(resumePath(id));
        writeRecords();
        return known;
    }

    [[nodiscard]] int port() const { return m_session ? int(m_session->listen_port()) : 0; }

    [[nodiscard]] Traffic traffic() const
    {
        const std::unique_lock lock(m_mutex);
        return m_traffic;
    }

    void setSpeeds(qint64 download, qint64 upload)
    {
        if (m_session) {
            const TorrentOptions options = m_provider();
            lt::settings_pack pack;
            pack.set_int(lt::settings_pack::download_rate_limit, int(strictest(download, qint64{options.maxDownload} * 1024)));
            pack.set_int(lt::settings_pack::upload_rate_limit, int(strictest(upload, qint64{options.maxUpload} * 1024)));
            m_session->apply_settings(std::move(pack));
        }
    }

    void apply()
    {
        if (m_session) {
            const TorrentOptions options = m_provider();
            m_session->apply_settings(settingsOf(options));
            applyFilter(options);
            for (const auto& handle : handles()) {
                handle.set_max_connections(options.peersPerTorrent);
                handle.set_max_uploads(options.uploadsPerTorrent);
            }
            options.allowed ? m_session->resume() : m_session->pause();
        }
    }
    void forgetRemoval(const QString& id)
    {
        const std::unique_lock lock(m_mutex);
        m_removed.remove(id);
    }

private:
    /// Refuses the addresses of the file. It is only read again when it changed.
    void applyFilter(const TorrentOptions& options)
    {
        const QDateTime modified = options.ipFilter.isEmpty() ? QDateTime() : QFileInfo(options.ipFilter).lastModified();
        if (options.ipFilter == m_filterFile && modified == m_filterDate) {
            return;
        }
        m_filterFile = options.ipFilter;
        m_filterDate = modified;
        lt::ip_filter filter;
        if (!options.ipFilter.isEmpty()) {
            const auto content = readFile(options.ipFilter, 64 * 1024 * 1024);
            for (const auto& range : readAddressFilter(content.value_or(QByteArray()))) {
                lt::error_code first, last;
                const auto begin = lt::make_address(range.first.toStdString(), first);
                const auto end = lt::make_address(range.last.toStdString(), last);
                if (!first && !last && begin.is_v4() == end.is_v4() && begin <= end) {
                    filter.add_rule(begin, end, lt::ip_filter::blocked);
                }
            }
        }
        m_session->set_ip_filter(filter);
    }

    [[nodiscard]] std::vector<lt::torrent_handle> handles() const
    {
        return m_session ? m_session->get_torrents() : std::vector<lt::torrent_handle>{};
    }

    [[nodiscard]] std::vector<lt::torrent_status> statuses() const
    {
        return m_session ? m_session->get_torrent_status([](const lt::torrent_status&) { return true; }, lt::torrent_handle::query_save_path |
                                                                                                              lt::torrent_handle::query_name)
                         : std::vector<lt::torrent_status>{};
    }

    [[nodiscard]] static QString pathOf(const lt::torrent_status& status)
    {
        return QDir(QFile::decodeName(QByteArray::fromStdString(status.save_path))).filePath(QString::fromStdString(status.name));
    }

    [[nodiscard]] static Transfer describe(const lt::torrent_status& status, const Record& record)
    {
        Transfer transfer;
        transfer.id = idOf(status.info_hashes);
        transfer.protocol = Protocol::Torrent;
        transfer.name = QString::fromStdString(status.name);
        transfer.size = status.has_metadata ? qint64(status.total_wanted) : -1;
        transfer.done = qint64(status.total_wanted_done);
        transfer.downloadSpeed = status.download_payload_rate;
        transfer.uploadSpeed = status.upload_payload_rate;
        transfer.peers = std::max(status.num_seeds, status.num_complete);
        const bool paused = (status.flags & lt::torrent_flags::paused) && !(status.flags & lt::torrent_flags::auto_managed);
        if (status.errc) {
            transfer.state = TransferState::Failed;
            transfer.error = QString::fromStdString(status.errc.message());
        } else if (record.moved) {
            transfer.path = pathOf(status);
            transfer.state = paused ? TransferState::Finished : TransferState::Seeding;
        } else if (paused) {
            transfer.state = TransferState::Paused;
        } else if (status.is_finished) {
            transfer.state = TransferState::Completing;
        } else if (status.state == lt::torrent_status::checking_files || status.state == lt::torrent_status::checking_resume_data) {
            transfer.state = TransferState::Checking;
        } else if (!status.has_metadata) {
            transfer.state = TransferState::Metadata;
        } else {
            transfer.state = (status.flags & lt::torrent_flags::paused) || status.num_peers == 0 ? TransferState::Waiting
                                                                                                 : TransferState::Downloading;
        }
        return transfer;
    }

    void run(const std::stop_token& stop)
    {
        auto lastSave = std::chrono::steady_clock::now();
        while (!stop.stop_requested()) {
            m_session->post_session_stats();
            readAlerts(std::chrono::milliseconds(500));
            moveAndRetire();
            if (const auto now = std::chrono::steady_clock::now(); now - lastSave > kSaveInterval) {
                lastSave = now;
                requestSave(lt::torrent_handle::only_if_modified | lt::torrent_handle::save_info_dict);
            }
        }
    }

    /// Moves the complete torrents, then removes from the session those that gave enough.
    void moveAndRetire()
    {
        const TorrentOptions options = m_provider();
        for (const auto& status : statuses()) {
            const QString id = idOf(status.info_hashes);
            if (!status.is_finished || !status.has_metadata || status.errc) {
                continue;
            }
            const std::unique_lock lock(m_mutex);
            const auto it = m_records.find(id);
            if (it == m_records.end()) {
                continue;
            }
            if (!it->moved) {
                if (!m_moving.contains(id)) {
                    m_moving.insert(id);
                    // A file of the user is never replaced: the torrent then has its own folder.
                    const QString name = QString::fromStdString(status.name);
                    const QString target = QFileInfo::exists(QDir(options.folder).filePath(name)) ? freePath(options.folder, name) : options.folder;
                    QDir().mkpath(target);
                    status.handle.move_storage(QFile::encodeName(target).toStdString(), lt::move_flags_t::fail_if_exist);
                }
            } else if (status.all_time_upload * 100 >= status.total_wanted * options.seedPercent ||
                       (options.seedMinutes > 0 && status.finished_duration >= std::chrono::minutes(options.seedMinutes))) {
                *it = {true, true, QString::fromStdString(status.name), pathOf(status), qint64(status.total_wanted)};
                m_removed.insert(id);
                m_session->remove_torrent(status.handle);
                QFile::remove(resumePath(id));
                writeRecords();
            }
        }
    }

    int requestSave(lt::resume_data_flags_t flags)
    {
        int count = 0;
        for (const auto& handle : handles()) {
            if (handle.is_valid()) {
                handle.save_resume_data(flags);
                ++count;
            }
        }
        return count;
    }

    /// Returns the number of answers to requestSave().
    int readAlerts(std::chrono::milliseconds wait)
    {
        int answers = 0;
        m_session->wait_for_alert(wait);
        std::vector<lt::alert*> alerts;
        m_session->pop_alerts(&alerts);
        for (lt::alert* alert : alerts) {
            if (const auto* saved = lt::alert_cast<lt::save_resume_data_alert>(alert)) {
                ++answers;
                const std::unique_lock lock(m_mutex);
                const QString id = idOf(saved->params.info_hashes);
                if (!m_removed.contains(id)) {
                    store(resumePath(id), lt::write_resume_data_buf(saved->params));
                }
            } else if (const auto* figures = lt::alert_cast<lt::session_stats_alert>(alert)) {
                static const auto index = [](const char* name) { return std::max(0, lt::find_metric_idx(name)); };
                static const std::array<int, 6> metrics{index("net.recv_bytes"), index("net.sent_bytes"), index("dht.dht_bytes_in"),
                                                        index("dht.dht_bytes_out"), index("dht.dht_messages_in"), index("dht.dht_messages_out")};
                const auto counters = figures->counters();
                const auto value = [&counters](size_t i) { return quint64(std::max<std::int64_t>(0, counters[metrics[i]])); };
                const std::unique_lock lock(m_mutex);
                m_traffic = {value(0), value(1), value(2), value(3), value(4), value(5)};
            } else if (lt::alert_cast<lt::save_resume_data_failed_alert>(alert)) {
                ++answers;
            } else if (const auto* metadata = lt::alert_cast<lt::metadata_received_alert>(alert)) {
                metadata->handle.save_resume_data(lt::torrent_handle::save_info_dict);
            } else if (const auto* moved = lt::alert_cast<lt::storage_moved_alert>(alert)) {
                setMoved(moved->handle, true);
                moved->handle.save_resume_data(lt::torrent_handle::save_info_dict);
            } else if (const auto* failed = lt::alert_cast<lt::storage_moved_failed_alert>(alert)) {
                // The data is complete and usable where it is.
                qWarning("Torrents: %s", failed->message().c_str());
                setMoved(failed->handle, true);
            }
        }
        return answers;
    }

    void setMoved(const lt::torrent_handle& handle, bool moved)
    {
        const std::unique_lock lock(m_mutex);
        const QString id = idOf(handle.info_hashes());
        m_moving.remove(id);
        if (const auto it = m_records.find(id); it != m_records.end()) {
            it->moved = moved;
            writeRecords();
        }
    }

    static void store(const QString& path, const std::vector<char>& data)
    {
        if (const auto written = writeFile(path, QByteArray(data.data(), qsizetype(data.size()))); !written) {
            qWarning("Torrents: %s", qPrintable(written.error().message));
        }
    }

    void readRecords()
    {
        const auto content = readFile(m_directory + QStringLiteral("/torrents.json"));
        for (const auto& value : QJsonDocument::fromJson(content.value_or(QByteArray())).array()) {
            const auto object = value.toObject();
            m_records.insert(object[QStringLiteral("id")].toString(),
                             {object[QStringLiteral("moved")].toBool(), object[QStringLiteral("retired")].toBool(), object[QStringLiteral("name")].toString(),
                              object[QStringLiteral("path")].toString(), object[QStringLiteral("size")].toInteger(-1)});
        }
    }

    void writeRecords() const
    {
        QJsonArray entries;
        for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
            entries.append(QJsonObject{{QStringLiteral("id"), it.key()}, {QStringLiteral("moved"), it->moved}, {QStringLiteral("retired"), it->retired},
                                       {QStringLiteral("name"), it->name}, {QStringLiteral("path"), it->path}, {QStringLiteral("size"), it->size}});
        }
        if (const auto written = writeFile(m_directory + QStringLiteral("/torrents.json"), QJsonDocument(entries).toJson()); !written) {
            qWarning("Torrents: %s", qPrintable(written.error().message));
        }
    }

    QString m_directory;
    OptionsProvider m_provider;
    std::unique_ptr<lt::session> m_session;
    mutable std::mutex m_mutex; ///< Protects the members below.
    QMap<QString, Record> m_records;
    QSet<QString> m_moving;
    QSet<QString> m_removed;
    Traffic m_traffic;
    QString m_filterFile;
    QDateTime m_filterDate;
    std::jthread m_thread;
};

TorrentEngine::TorrentEngine(HttpClient& http, OptionsProvider options, QString directory)
    : m_http(http), m_options(options), m_directory(directory), m_session(std::make_unique<Session>(std::move(directory), std::move(options)))
{
}

TorrentEngine::~TorrentEngine()
{
    close();
}

bool TorrentEngine::accepts(const QUrl& link)
{
    return link.scheme() == QLatin1String("magnet") ||
           (link.scheme().startsWith(QLatin1String("http")) &&
            (link.path().endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive) || link.fragment() == QLatin1String("torrent")));
}

Status TorrentEngine::start()
{
    if (m_closed) {
        return fail(ErrorCode::Cancelled, QStringLiteral("The program is closing"));
    }
    if (!m_options().allowed) {
        return fail(ErrorCode::Blocked, QStringLiteral("BitTorrent cannot be used while everything must go through Tor: it would show your address"));
    }
    try {
        m_session->start();
    } catch (const std::exception& error) {
        return fail(ErrorCode::Unavailable, QString::fromUtf8(error.what()));
    }
    return {};
}

Status TorrentEngine::resumeSession()
{
    const QMutexLocker lock(&m_mutex);
    return m_session->savedTorrents().isEmpty() || !m_options().allowed ? Status{} : start();
}

Status TorrentEngine::add(const QUrl& link, const QString& name)
{
    if (link.scheme() != QLatin1String("magnet")) {
        HttpRequest request;
        request.url = link;
        request.viaTor = link.host().endsWith(QLatin1String(".onion"));
        request.maxBytes = kMaxTorrentFile;
        request.timeout = std::chrono::seconds(30);
        const auto response = m_http.send(request, {});
        if (response && response->headers.value("location").startsWith("magnet:")) { // Usual with Jackett and Prowlarr.
            return add(QUrl::fromEncoded(response->headers.value("location")), name);
        }
        const auto accepted = checkStatus(response, request);
        return accepted ? addFile(response->body) : std::unexpected(accepted.error());
    }
    lt::error_code error;
    auto torrent = lt::parse_magnet_uri(link.toString(QUrl::FullyEncoded).toStdString(), error);
    if (error) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Invalid magnet link: %1").arg(QString::fromStdString(error.message())));
    }
    if (torrent.name.empty()) {
        torrent.name = name.toStdString();
    }
    const QMutexLocker lock(&m_mutex);
    if (const auto started = start(); !started) {
        return started;
    }
    m_session->forgetRemoval(idOf(torrent.info_hashes));
    return m_session->add(std::move(torrent));
}

Status TorrentEngine::addFile(const QByteArray& content)
{
    lt::error_code error;
    auto information = std::make_shared<lt::torrent_info>(content.constData(), int(content.size()), error);
    if (error) {
        return fail(ErrorCode::Format, QStringLiteral("This is not a torrent file: %1").arg(QString::fromStdString(error.message())));
    }
    const QMutexLocker lock(&m_mutex);
    if (const auto started = start(); !started) {
        return started;
    }
    lt::add_torrent_params torrent;
    torrent.info_hashes = information->info_hashes();
    torrent.ti = std::move(information);
    m_session->forgetRemoval(idOf(torrent.info_hashes));
    return m_session->add(std::move(torrent));
}

QList<Transfer> TorrentEngine::transfers()
{
    const QMutexLocker lock(&m_mutex);
    return m_session->transfers();
}

Status TorrentEngine::pause(const QString& id)
{
    const QMutexLocker lock(&m_mutex);
    const bool found = m_session->with(id, [](const lt::torrent_handle& handle) {
        handle.unset_flags(lt::torrent_flags::auto_managed);
        handle.pause();
        handle.save_resume_data(lt::torrent_handle::save_info_dict);
    });
    return found ? Status{} : fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
}

Status TorrentEngine::resume(const QString& id)
{
    const QMutexLocker lock(&m_mutex);
    const bool found = m_session->with(id, [](const lt::torrent_handle& handle) {
        handle.clear_error();
        handle.set_flags(lt::torrent_flags::auto_managed);
        handle.resume();
        handle.save_resume_data(lt::torrent_handle::save_info_dict);
    });
    return found ? Status{} : fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
}

Status TorrentEngine::remove(const QString& id)
{
    const QMutexLocker lock(&m_mutex);
    return m_session->remove(id) ? Status{} : fail(ErrorCode::NotFound, QStringLiteral("This download does not exist"));
}

void TorrentEngine::setSpeeds(qint64 download, qint64 upload)
{
    const QMutexLocker lock(&m_mutex);
    m_session->setSpeeds(download, upload);
}

TorrentEngine::Traffic TorrentEngine::traffic() const
{
    const QMutexLocker lock(&m_mutex);
    return m_session->traffic();
}

void TorrentEngine::applyOptions()
{
    const QMutexLocker lock(&m_mutex);
    m_session->apply();
}

int TorrentEngine::port() const
{
    const QMutexLocker lock(&m_mutex);
    return m_session->port();
}

void TorrentEngine::close()
{
    const QMutexLocker lock(&m_mutex);
    m_closed = true;
    m_session->stop();
}

} // namespace mse
