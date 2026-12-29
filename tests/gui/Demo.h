/// @file Demo.h
/// Application with invented sources, that needs no network.
#pragma once

#include "TestSupport.h"

namespace mse::testing_support {

class Demo
{
public:
    Demo()
    {
        auto http = std::make_unique<StubHttpClient>();
        network = http->state;
        auto engine = std::make_unique<FakeEd2k>();
        ed2k = engine->state;
        auto router = std::make_unique<FakeI2p>();
        i2p = router->shared;
        i2p->state.ready = true;
        i2p->state.routers = 1240;
        auto node = std::make_unique<FakeHyphanet>();
        hyphanet = node->shared;
        hyphanet->state.peers = 14;
        auto model = std::make_unique<FakeLlm>();
        llm = model->state;
        services = std::make_unique<Services>(Paths{directory.filePath(QStringLiteral("config")), directory.filePath(QStringLiteral("data"))},
                                              Services::Dependencies{std::move(http), std::make_unique<MemorySecretStore>(), std::move(engine), std::make_unique<FakeTor>(),
                                                                     std::move(model), std::move(router), capsules(), std::move(node)});
        change([this](Settings& settings) {
            settings.syncDays = 0;
            settings.downloadFolder = directory.filePath(QStringLiteral("Downloads"));
        });
        addSources();
    }

    void change(const std::function<void(Settings&)>& edit)
    {
        auto settings = services->settings();
        edit(settings);
        static_cast<void>(services->setSettings(settings));
    }

    /// Runs a search until its end.
    void search(const SearchQuery& query)
    {
        QSignalSpy finished(&services->engine(), &SearchEngine::finished);
        services->search(query);
        static_cast<void>(finished.wait(5000));
    }

    /// Connected networks with a few downloads.
    void showTransfers()
    {
        static_cast<void>(services->downloads().connectEd2k());
        const QMutexLocker lock(&ed2k->mutex);
        const auto add = [this](const char* name, Protocol protocol, qint64 size, double part, qint64 speed, TransferState state) {
            Transfer transfer;
            transfer.id = QString::number(ed2k->transfers.size()).rightJustified(32, u'0');
            transfer.name = QString::fromUtf8(name);
            transfer.protocol = protocol;
            transfer.size = size;
            transfer.done = qint64(double(size) * part);
            transfer.downloadSpeed = speed;
            transfer.state = state;
            transfer.peers = state == TransferState::Downloading ? 14 : 0;
            ed2k->transfers.append(transfer);
        };
        add("Conference - Free software.ogv", Protocol::Ed2k, 734003200, 0.625, 251000, TransferState::Downloading);
        add("debian-13.0.0-amd64-netinst.iso", Protocol::Torrent, 786432000, 0.38, 4300000, TransferState::Downloading);
        add("The Mysterious Island.pdf", Protocol::Http, 9437184, 0.91, 980000, TransferState::Downloading);
        add("Sintel (2010)", Protocol::Torrent, 1181116006, 0.12, 0, TransferState::Paused);
        add("Around the World in Eighty Days.epub", Protocol::Http, 734003, 1, 0, TransferState::Finished);
        ed2k->status.connected = true;
        ed2k->status.downloadSpeed = 251000;
        ed2k->status.kadUsers = 412000;
    }

    QTemporaryDir directory;
    std::shared_ptr<StubHttpClient::State> network;
    std::shared_ptr<FakeEd2k::State> ed2k;
    std::shared_ptr<FakeLlm::State> llm;
    std::shared_ptr<FakeI2p::Shared> i2p;
    std::shared_ptr<FakeHyphanet::Shared> hyphanet;
    std::unique_ptr<Services> services;

private:
    /// Every site of Gemini shows the same page.
    static CapsuleTransport capsules()
    {
        return [](const CapsuleExchange&, const std::stop_token&) -> Result<CapsuleReply> {
            return CapsuleReply{"20 text/gemini\r\n# Small web\nText without advertising.\n=> /next Next page\n", "aa", QDateTime::currentDateTimeUtc().addDays(30)};
        };
    }
    void addSources()
    {
        QStringList ids;
        for (const auto& source : services->sources().sources()) {
            ids.append(source.id);
        }
        static_cast<void>(services->sources().setEnabled(ids, false));
        const auto add = [this](const char* id, const char* name, SourceGroup group, int priority, const char* rights, const QByteArray& body) {
            Source source = makeSource(id, SourceKind::Json);
            source.name = QString::fromUtf8(name);
            source.url = QStringLiteral("https://%1.example.org/?q={query}").arg(source.id);
            source.group = group;
            source.priority = priority;
            source.rights = QLatin1String(rights);
            source.verified = QDate(2026, 12, 27);
            source.options = json(R"({"categoryMap": {"d": "document", "a": "audio", "v": "video", "p": "application", "z": "archive"},
                "fields": {"title": "t", "url": "u", "author": "by", "date": "d", "size": "s", "formats": "f",
                           "category": "c", "seeders": "n", "summary": "x", "hash": "h"}})");
            static_cast<void>(services->sources().save(source));
            network->answers[QStringLiteral("https://%1.example.org/").arg(source.id)] = {200, {}, {}, body};
        };
        add("demo-library", "Digital Library", SourceGroup::Ebook, 80, "open", R"([
            {"t": "Twenty Thousand Leagues Under the Seas", "u": "https://library.example.org/164", "by": "Jules Verne", "d": "1994-09-01",
             "s": 1310720, "f": ["EPUB", "PDF"], "c": "d", "x": "The story of Captain Nemo and of his submarine Nautilus, as seen from the perspective of Professor Pierre Aronnax."},
            {"t": "Around the World in Eighty Days", "u": "https://library.example.org/103", "by": "Jules Verne", "d": "1994-01-01", "s": 734003, "f": ["EPUB"], "c": "d"},
            {"t": "Journey to the Center of the Earth", "u": "https://library.example.org/18857", "by": "Jules Verne", "d": "2006-07-18", "s": 912384, "f": ["EPUB"], "c": "d"}])");
        add("demo-archive", "Open Archive", SourceGroup::Media, 70, "mixed", R"([
            {"t": "Twenty Thousand Leagues Under the Seas [audiobook]", "u": "https://archive.example.org/20000", "by": "LibriVox", "d": "2008-03-12", "s": 471859200, "f": ["VBR MP3"], "c": "a"},
            {"t": "20,000 Leagues Under the Sea [1916]", "u": "https://archive.example.org/film", "d": "2010-05-02", "s": 1503238553, "f": ["MPEG4"], "c": "v", "x": "Silent film, public domain."},
            {"t": "Around the World in Eighty Days", "u": "https://library.example.org/103", "c": "d"}])");
        add("demo-torrents", "Academic Data", SourceGroup::Torrent, 60, "open", R"([
            {"t": "Corpus of French novels, 19th century", "u": "https://data.example.org/corpus", "h": "0123456789abcdef0123456789abcdef01234567", "d": "2021-11-30", "s": 2254857830, "n": 42, "c": "z"}])");
        add("demo-software", "Software Forge", SourceGroup::Software, 50, "unverified", R"([
            {"t": "nautilus-simulator", "u": "http://forge.example.org/nautilus", "d": "2025-02-14", "c": "p", "x": "Submarine simulator inspired by Jules Verne."}])");
        Source silent = makeSource("demo-silent", SourceKind::Json, "https://silent.example.org/?q={query}");
        silent.name = QStringLiteral("Silent Server");
        static_cast<void>(services->sources().save(silent));
    }
};

} // namespace mse::testing_support
