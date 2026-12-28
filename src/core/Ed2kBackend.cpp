// Adapter between Ed2kBackend and the C interface of the library mse-ed2k.
#include "core/Ed2kEngine.h"

#ifdef MSE_WITH_ED2K
#include <mse_ed2k.h>

#include <QFile>
#include <QFileInfo>

#include <array>
#endif

namespace mse {

#ifdef MSE_WITH_ED2K
namespace {

/// Name of a type in the eD2k protocol. It accepts one type, so several ones are filtered later.
const char* typeOf(Categories categories)
{
    if (categories == Categories(Category::Audio)) {
        return "Audio";
    }
    if (categories == Categories(Category::Video)) {
        return "Video";
    }
    if (categories == Categories(Category::Archive)) {
        return "Arc";
    }
    if (categories == Categories(Category::Application)) {
        return "Pro";
    }
    return categories == Categories(Category::Document) ? "Doc" : "";
}

mse_ed2k_scope scopeOf(const QString& network)
{
    return network == QLatin1String("local") ? MSE_ED2K_LOCAL
           : network == QLatin1String("global") ? MSE_ED2K_GLOBAL
           : network == QLatin1String("kad") ? MSE_ED2K_KAD : MSE_ED2K_ALL;
}

TransferState stateOf(mse_ed2k_state state)
{
    switch (state) {
    case MSE_ED2K_WAITING: return TransferState::Waiting;
    case MSE_ED2K_DOWNLOADING: return TransferState::Downloading;
    case MSE_ED2K_PAUSED: return TransferState::Paused;
    case MSE_ED2K_CHECKING: return TransferState::Checking;
    case MSE_ED2K_COMPLETING: return TransferState::Completing;
    case MSE_ED2K_COMPLETE: return TransferState::Finished;
    case MSE_ED2K_ERROR:
    case MSE_ED2K_DISK_FULL: return TransferState::Failed;
    }
    return TransferState::Failed;
}

class LibraryBackend final : public Ed2kBackend
{
public:
    Status start(const QString& directory) override
    {
        std::array<char, 400> error{};
        if (mse_ed2k_start(QFile::encodeName(directory).constData(), error.data(), error.size()) != 0) {
            return fail(ErrorCode::Unavailable, QString::fromUtf8(error.data()));
        }
        return {};
    }
    void stop() override { mse_ed2k_stop(); }
    Ed2kStatus status() override
    {
        mse_ed2k_status now{};
        if (mse_ed2k_get_status(&now) != 0) {
            return {};
        }
        return {true, now.ed2k_connected != 0, now.ed2k_connecting != 0, now.low_id != 0, now.kad_running != 0, now.kad_connected != 0,
                now.kad_firewalled != 0, int(now.servers), int(now.kad_users), qint64(now.download_rate), qint64(now.upload_rate),
                QString::fromUtf8(now.server)};
    }
    void setNetworks(bool servers, bool kad) override { mse_ed2k_set_networks(servers, kad); }
    void setLimits(int download, int upload) override { mse_ed2k_set_limits(unsigned(download), unsigned(upload)); }
    bool addServer(const Ed2kServer& server) override
    {
        return mse_ed2k_add_server(server.addressText().toLatin1().constData(), server.port, server.name.toUtf8().constData()) == 1;
    }
    Result<quint32> search(const SearchQuery& query) override
    {
        const QByteArray text = query.text.toUtf8();
        const QByteArray extension = query.extensions.size() == 1 ? query.extensions.first().toUtf8() : QByteArray();
        const mse_ed2k_query request{text.constData(), typeOf(query.categories), extension.constData(), quint64(query.minSize),
                                     quint64(query.maxSize), quint32(query.minSources), scopeOf(query.network)};
        std::array<char, 400> error{};
        quint32 id = 0;
        if (mse_ed2k_search(&request, &id, error.data(), error.size()) != 0) {
            return fail(ErrorCode::Unavailable, QString::fromUtf8(error.data()));
        }
        return id;
    }
    Answer results(quint32 id) override
    {
        Answer answer;
        const auto add = [](const mse_ed2k_file* file, void* context) {
            SearchResult result;
            result.title = QString::fromUtf8(file->name);
            result.hash = QString::fromLatin1(file->hash).toLower();
            result.size = qint64(file->size);
            result.seeders = int(file->sources);
            static_cast<Answer*>(context)->results.append(std::move(result));
        };
        answer.running = mse_ed2k_results(id, add, &answer) == 1;
        return answer;
    }
    void more(quint32 id) override { mse_ed2k_more_results(id); }
    void closeSearch(quint32 id) override { mse_ed2k_close_search(id); }
    QList<Transfer> transfers() override
    {
        QList<Transfer> list;
        const auto add = [](const mse_ed2k_transfer* item, void* context) {
            Transfer transfer;
            transfer.id = QString::fromLatin1(item->hash).toLower();
            transfer.protocol = Protocol::Ed2k;
            transfer.name = QString::fromUtf8(item->name);
            transfer.state = stateOf(item->state);
            transfer.size = qint64(item->size);
            transfer.done = qint64(item->done);
            transfer.downloadSpeed = qint64(item->rate);
            transfer.peers = int(item->sources);
            if (transfer.state == TransferState::Failed) {
                transfer.error = item->state == MSE_ED2K_DISK_FULL ? QStringLiteral("The disk is full") : QStringLiteral("The file cannot be written");
            }
            static_cast<QList<Transfer>*>(context)->append(std::move(transfer));
        };
        mse_ed2k_transfers(add, &list);
        return list;
    }
    bool addLink(const QString& link) override { return mse_ed2k_add_link(link.toUtf8().constData()) == 1; }
    bool pause(const QString& hash) override { return mse_ed2k_pause(hash.toUpper().toLatin1().constData()) == 1; }
    bool resume(const QString& hash) override { return mse_ed2k_resume(hash.toUpper().toLatin1().constData()) == 1; }
    bool remove(const QString& hash) override { return mse_ed2k_remove(hash.toUpper().toLatin1().constData()) == 1; }
};

} // namespace

std::unique_ptr<Ed2kBackend> createEd2kBackend()
{
    return std::make_unique<LibraryBackend>();
}
#else
std::unique_ptr<Ed2kBackend> createEd2kBackend()
{
    return nullptr;
}
#endif

} // namespace mse
