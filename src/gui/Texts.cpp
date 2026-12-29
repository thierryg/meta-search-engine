#include "gui/Texts.h"

#include "gui/Theme.h"

#include <QLocale>

namespace mse {

QString Texts::category(Category category)
{
    switch (category) {
    case Category::Audio: return tr("Audio");
    case Category::Video: return tr("Video");
    case Category::Archive: return tr("Archives");
    case Category::Application: return tr("Applications");
    case Category::Document: return tr("Documents");
    }
    return {};
}

QString Texts::group(SourceGroup group)
{
    switch (group) {
    case SourceGroup::Web: return tr("Web search engines");
    case SourceGroup::Media: return tr("Audio and video");
    case SourceGroup::Software: return tr("Software");
    case SourceGroup::Ebook: return tr("Ebooks and publications");
    case SourceGroup::Abandonware: return tr("Abandonware");
    case SourceGroup::Torrent: return tr("Torrents");
    case SourceGroup::Emule: return tr("eD2k and Kad networks");
    case SourceGroup::Onion: return tr("Onion services (Tor)");
    case SourceGroup::I2p: return tr("Sites of I2P");
    case SourceGroup::Hyphanet: return tr("Freesites of Hyphanet (Freenet)");
    case SourceGroup::Capsule: return tr("Gemini and Gopher");
    case SourceGroup::Ai: return tr("AI agents");
    }
    return {};
}

QString Texts::family(SourceGroup group)
{
    switch (group) {
    case SourceGroup::Web: return tr("Web");
    case SourceGroup::Ebook: return tr("Ebooks");
    case SourceGroup::Emule: return QStringLiteral("eMule");
    case SourceGroup::Onion: return tr("Tor, dark web");
    case SourceGroup::I2p: return QStringLiteral("I2P");
    case SourceGroup::Hyphanet: return QStringLiteral("Hyphanet");
    default: return Texts::group(group);
    }
}

QString Texts::explanation(SourceGroup group)
{
    switch (group) {
    case SourceGroup::Web: return tr("Search engines and databases, by subject. Those that open the browser have no interface for the programs.");
    case SourceGroup::Media: return tr("Music, radio, films and videos of the public archives and of the free platforms.");
    case SourceGroup::Software: return tr("Programs, packages, source code and applications for Android and iOS.");
    case SourceGroup::Ebook: return tr("Books, articles and documents of the libraries.");
    case SourceGroup::Abandonware: return tr("Old games and programs that are no longer sold.");
    case SourceGroup::Torrent: return tr("Two steps: these sites find the torrents, then the program downloads the files from the other users, on the BitTorrent network.");
    case SourceGroup::Emule: return tr("One network for both steps: the program searches and downloads on eD2k and Kad, like eMule and aMule.");
    case SourceGroup::Onion: return tr("Search engines and sites of the dark web. The program reads them through Tor, which is a part of it.");
    case SourceGroup::I2p: return tr("Another hidden network, for the sites .i2p. Its router is a part of this program.");
    case SourceGroup::Hyphanet: return tr("A network of anonymous publication, named Freenet before. Its node is a part of this program, but it needs Java.");
    case SourceGroup::Capsule: return tr("Two small networks of text, without advertising or trackers. The program reads their pages.");
    case SourceGroup::Ai: return tr("Artificial intelligences and MCP servers that search the web. They receive the text of the searches.");
    }
    return {};
}

QString Texts::icon(SourceGroup group)
{
    switch (group) {
    case SourceGroup::Web: return QStringLiteral("sources");
    case SourceGroup::Media: return QStringLiteral("video");
    case SourceGroup::Software: return QStringLiteral("application");
    case SourceGroup::Ebook: return QStringLiteral("document");
    case SourceGroup::Abandonware: return QStringLiteral("archive");
    case SourceGroup::Torrent: return QStringLiteral("torrent");
    case SourceGroup::Emule: return QStringLiteral("emule");
    case SourceGroup::Onion: return QStringLiteral("onion");
    case SourceGroup::I2p: return QStringLiteral("i2p");
    case SourceGroup::Hyphanet: return QStringLiteral("hyphanet");
    case SourceGroup::Capsule: return QStringLiteral("capsule");
    case SourceGroup::Ai: return QStringLiteral("agent");
    }
    return {};
}

QString Texts::method(SourceKind kind)
{
    return kind == SourceKind::Link ? tr("In the browser") : tr("In the list");
}

QString Texts::agentState(AgentMonitor::Phase phase)
{
    switch (phase) {
    case AgentMonitor::Phase::Unknown: return tr("not verified");
    case AgentMonitor::Phase::Checking: return tr("connecting");
    case AgentMonitor::Phase::Connected: return tr("connected");
    case AgentMonitor::Phase::NeedsKey: return tr("a key is missing or refused");
    case AgentMonitor::Phase::Failed: return tr("no connection");
    }
    return {};
}

QString Texts::topic(const QString& id)
{
    static const QHash<QString, const char*> names{
        {QStringLiteral("general"), QT_TR_NOOP("General")},
        {QStringLiteral("country"), QT_TR_NOOP("By country")},
        {QStringLiteral("kids"), QT_TR_NOOP("For children")},
        {QStringLiteral("ai"), QT_TR_NOOP("Artificial intelligence")},
        {QStringLiteral("reference"), QT_TR_NOOP("Encyclopedias and guides")},
        {QStringLiteral("dictionaries"), QT_TR_NOOP("Dictionaries and translation")},
        {QStringLiteral("science"), QT_TR_NOOP("Science")},
        {QStringLiteral("medicine"), QT_TR_NOOP("Medicine")},
        {QStringLiteral("mathematics"), QT_TR_NOOP("Mathematics")},
        {QStringLiteral("space"), QT_TR_NOOP("Space")},
        {QStringLiteral("nature"), QT_TR_NOOP("Nature and chemistry")},
        {QStringLiteral("engineering"), QT_TR_NOOP("Engineering and standards")},
        {QStringLiteral("hardware"), QT_TR_NOOP("Electronics and hardware")},
        {QStringLiteral("patents"), QT_TR_NOOP("Patents and trademarks")},
        {QStringLiteral("law"), QT_TR_NOOP("Law")},
        {QStringLiteral("government"), QT_TR_NOOP("Government and public data")},
        {QStringLiteral("statistics"), QT_TR_NOOP("Statistics")},
        {QStringLiteral("education"), QT_TR_NOOP("Courses")},
        {QStringLiteral("books"), QT_TR_NOOP("Books")},
        {QStringLiteral("archives"), QT_TR_NOOP("Archives and history")},
        {QStringLiteral("genealogy"), QT_TR_NOOP("Genealogy")},
        {QStringLiteral("news"), QT_TR_NOOP("News")},
        {QStringLiteral("factcheck"), QT_TR_NOOP("Fact checking")},
        {QStringLiteral("images"), QT_TR_NOOP("Images")},
        {QStringLiteral("art"), QT_TR_NOOP("Art, fonts and icons")},
        {QStringLiteral("video"), QT_TR_NOOP("Videos")},
        {QStringLiteral("movies"), QT_TR_NOOP("Films and series")},
        {QStringLiteral("animation"), QT_TR_NOOP("Animation")},
        {QStringLiteral("documentaries"), QT_TR_NOOP("Documentaries")},
        {QStringLiteral("music"), QT_TR_NOOP("Music")},
        {QStringLiteral("podcasts"), QT_TR_NOOP("Podcasts and radio")},
        {QStringLiteral("games"), QT_TR_NOOP("Games")},
        {QStringLiteral("code"), QT_TR_NOOP("Source code")},
        {QStringLiteral("software"), QT_TR_NOOP("Programs and packages")},
        {QStringLiteral("mobile"), QT_TR_NOOP("Android and iOS")},
        {QStringLiteral("security"), QT_TR_NOOP("Computer security")},
        {QStringLiteral("maps"), QT_TR_NOOP("Maps")},
        {QStringLiteral("travel"), QT_TR_NOOP("Travel")},
        {QStringLiteral("food"), QT_TR_NOOP("Food")},
        {QStringLiteral("jobs"), QT_TR_NOOP("Jobs")},
        {QStringLiteral("business"), QT_TR_NOOP("Companies")},
        {QStringLiteral("finance"), QT_TR_NOOP("Finance")},
        {QStringLiteral("shopping"), QT_TR_NOOP("Shopping")},
        {QStringLiteral("housing"), QT_TR_NOOP("Housing")},
        {QStringLiteral("cars"), QT_TR_NOOP("Vehicles")},
        {QStringLiteral("sports"), QT_TR_NOOP("Sports")},
        {QStringLiteral("social"), QT_TR_NOOP("Discussions and social networks")}};
    const char* name = names.value(id);
    return name ? tr(name) : id;
}

QString Texts::rights(const QString& id)
{
    if (id == QLatin1String("open")) {
        return tr("Free content");
    }
    return id == QLatin1String("mixed") ? tr("Mixed rights") : tr("Unverified rights");
}

QString Texts::transferState(TransferState state)
{
    switch (state) {
    case TransferState::Waiting: return tr("Waiting");
    case TransferState::Metadata: return tr("Reading the description");
    case TransferState::Downloading: return tr("Downloading");
    case TransferState::Paused: return tr("Paused");
    case TransferState::Checking: return tr("Checking the data");
    case TransferState::Completing: return tr("Moving the file");
    case TransferState::Seeding: return tr("Complete, sharing");
    case TransferState::Finished: return tr("Complete");
    case TransferState::Failed: return tr("Failed");
    }
    return {};
}

QString Texts::protocol(Protocol protocol)
{
    return protocol == Protocol::Torrent ? QStringLiteral("BitTorrent") : protocol == Protocol::Ed2k ? QStringLiteral("eD2k")
           : protocol == Protocol::Media ? tr("Audio, video") : tr("Direct");
}

QPair<QString, QColor> Texts::watch(const WatchRecord& record)
{
    const auto& colors = Theme::colors();
    switch (record.state) {
    case WatchState::Unknown: return {QString(), colors.muted};
    case WatchState::Active: return {tr("Active"), colors.success};
    case WatchState::Moved: return {tr("Moved to %1").arg(record.redirect), colors.warning};
    case WatchState::Insecure: return {tr("Invalid certificate"), colors.warning};
    case WatchState::Unavailable: return {tr("No answer"), colors.warning};
    }
    return {};
}

QString Texts::watchDetails(const WatchRecord& record)
{
    const auto date = [](const QDateTime& value) { return QLocale().toString(value, QLocale::ShortFormat); };
    QStringList lines{tr("Checked on %1").arg(date(record.checked)), tr("Available in %1 % of the checks").arg(record.availability())};
    if (record.milliseconds > 0) {
        lines.append(tr("%1 ms").arg(record.milliseconds));
    }
    if (record.certificateEnd.isValid()) {
        lines.append(tr("The certificate ends on %1").arg(date(record.certificateEnd)));
    }
    if (!record.detail.isEmpty()) {
        lines.append(record.detail);
    }
    return lines.join(u'\n');
}

QString Texts::channel(Channel channel)
{
    switch (channel) {
    case Channel::Https: return QStringLiteral("HTTPS");
    case Channel::Http: return tr("HTTP, not encrypted");
    case Channel::Tor: return QStringLiteral("Tor");
    case Channel::I2p: return QStringLiteral("I2P");
    case Channel::Gemini: return QStringLiteral("Gemini");
    case Channel::Gopher: return tr("Gopher, not encrypted");
    case Channel::Local: return tr("Programs of this computer");
    case Channel::Torrent: return QStringLiteral("BitTorrent");
    case Channel::Dht: return tr("BitTorrent, search of peers (DHT)");
    case Channel::Ed2k: return tr("eD2k and Kad, files");
    case Channel::Hyphanet: return QStringLiteral("Hyphanet");
    }
    return {};
}

QString Texts::section(SettingSection section)
{
    switch (section) {
    case SettingSection::General: return tr("General");
    case SettingSection::Appearance: return tr("Appearance");
    case SettingSection::Search: return tr("Search");
    case SettingSection::Sources: return tr("Synchronization");
    case SettingSection::Network: return tr("Network");
    case SettingSection::Privacy: return tr("Privacy and security");
    case SettingSection::Downloads: return tr("Downloads");
    case SettingSection::Tor: return QStringLiteral("Tor");
    case SettingSection::I2p: return QStringLiteral("I2P");
    case SettingSection::Hyphanet: return QStringLiteral("Hyphanet (Freenet)");
    case SettingSection::Torrent: return QStringLiteral("BitTorrent");
    case SettingSection::Ed2k: return tr("eD2k and Kad");
    case SettingSection::Accounts: return tr("Accounts of the sites");
    case SettingSection::Assistant: return tr("Assistant");
    case SettingSection::Agents: return tr("AI agents");
    }
    return {};
}

QString Texts::error(const Error& error)
{
    const QString family = [&error] {
        switch (error.code) {
        case ErrorCode::InvalidArgument: return tr("Invalid value");
        case ErrorCode::NotFound: return tr("Not found");
        case ErrorCode::Io: return tr("File error");
        case ErrorCode::Network: return tr("Network error");
        case ErrorCode::Timeout: return tr("No answer in time");
        case ErrorCode::Cancelled: return tr("Cancelled");
        case ErrorCode::Blocked: return tr("Blocked for your security");
        case ErrorCode::Auth: return tr("Missing or refused credentials");
        case ErrorCode::Format: return tr("Unexpected data");
        case ErrorCode::Certificate: return tr("The certificate of the site is not valid");
        case ErrorCode::Unavailable: return tr("Not available");
        }
        return QString();
    }();
    return error.message.isEmpty() ? family : family + QStringLiteral(" — ") + error.message;
}

QString Texts::setting(const char* text)
{
    return *text ? QCoreApplication::translate("Settings", text) : QString();
}

} // namespace mse
