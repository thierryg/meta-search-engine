#include "gui/Downloading.h"

#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/widgets/Widgets.h"

#include <QDesktopServices>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QUrlQuery>

#include <algorithm>

namespace mse {
namespace {

void change(Services& services, void (*edit)(Settings&))
{
    Settings settings = services.settings();
    edit(settings);
    if (const auto saved = services.setSettings(settings); !saved) {
        qWarning("%s", qPrintable(saved.error().message));
    }
}

} // namespace

bool allowEd2k(QWidget* parent, Services& services)
{
    if (services.settings().ed2kEnabled) {
        return true;
    }
    if (!confirm(parent, QCoreApplication::translate("Downloading", "Connect to the eD2k and Kad networks?"),
                 QCoreApplication::translate("Downloading", "The servers and the other users see the IP address of this computer, and the servers see your "
                                                            "searches. The files of the folder eMule are offered to the others. Many files of these "
                                                            "networks are shared without the permission of their authors: download only what you have the right to download."))) {
        return false;
    }
    change(services, [](Settings& settings) {
        settings.ed2kEnabled = true;
        settings.confirmPeers = false; // The same explanation.
    });
    return true;
}

bool allowTor(QWidget* parent, Services& services)
{
    if (services.settings().torEnabled) {
        return true;
    }
    if (!confirm(parent, QCoreApplication::translate("Downloading", "Connect to the Tor network?"),
                 QCoreApplication::translate("Downloading", "The onion search engines need it. Tor is a part of this program. Your Internet provider can see that you "
                                                            "use Tor, but not what you do. Nobody verifies the content of the onion services."))) {
        return false;
    }
    change(services, [](Settings& settings) { settings.torEnabled = true; });
    return true;
}

bool allowAgents(QWidget* parent, Services& services)
{
    if (services.settings().agentsEnabled) {
        return true;
    }
    if (!confirm(parent, QCoreApplication::translate("Downloading", "Send the searches to the AI agents?"),
                 QCoreApplication::translate("Downloading", "The agents that you choose receive the text of your searches, on the servers of their company. The agents "
                                                            "that need a key are paid with your account: a monthly limit is set in the settings. The local "
                                                            "assistant does not need this agreement."))) {
        return false;
    }
    change(services, [](Settings& settings) { settings.agentsEnabled = true; });
    return true;
}

static bool allowI2p(QWidget* parent, Services& services)
{
    if (services.isAllowed(SourceGroup::I2p)) {
        return true;
    }
    if (services.settings().torForEverything) {
        showError(parent, QCoreApplication::translate("Downloading", "I2P cannot be used while everything must go through Tor."));
        return false;
    }
    if (!confirm(parent, QCoreApplication::translate("Downloading", "Connect to the I2P network?"),
                 QCoreApplication::translate("Downloading", "The router of I2P is a part of this program. The other routers see the IP address of this computer, but not what "
                                                            "you read. The first connection takes some minutes. Nobody verifies the content of the sites."))) {
        return false;
    }
    change(services, [](Settings& settings) { settings.i2pEnabled = true; });
    return true;
}

/// Whether a program answers at the address of the node. The node is on this computer, so this is immediate.
static bool isNodeStarted(const QUrl& node)
{
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(node.host(), quint16(node.port(node.scheme() == QLatin1String("https") ? 443 : 80)));
    return socket.waitForConnected(1000);
}

static bool allowHyphanet(QWidget* parent, Services& services)
{
    if (services.isAllowed(SourceGroup::Hyphanet)) {
        return true;
    }
    if (services.usesHyphanetNode()) {
        if (services.settings().torForEverything) {
            showError(parent, QCoreApplication::translate("Downloading", "Hyphanet cannot be used while everything must go through Tor."));
            return false;
        }
        if (!confirm(parent, QCoreApplication::translate("Downloading", "Connect to the Hyphanet network?"),
                     QCoreApplication::translate("Downloading", "The node of Hyphanet, named Freenet before, is a part of this program, but it needs Java. The other nodes see the IP address "
                                                                "of this computer, and can sometimes guess what it asks. The node stores up to %1 MiB of encrypted pieces of the files of the "
                                                                "others. The first connection takes some minutes. Nobody verifies the content of the freesites.")
                         .arg(services.settings().hyphanetStoreMiB))) {
            return false;
        }
        change(services, [](Settings& settings) { settings.hyphanetEnabled = true; });
        return true;
    }
    if (!isNodeStarted(QUrl(services.settings().hyphanetUrl))) {
        // An agreement would only lead to an error.
        QMessageBox box(QMessageBox::Information, QStringLiteral("Meta Search Engine"), QCoreApplication::translate("Downloading", "Hyphanet is not started on this computer"),
                        QMessageBox::Close, parent);
        box.setTextFormat(Qt::PlainText);
        box.setInformativeText(QCoreApplication::translate("Downloading", "Unlike the other networks, Hyphanet is not a part of this program. Install it from hyphanet.org, start it, "
                                                                          "then enable it here again. Everything else works without it."));
        const auto* site = box.addButton(QCoreApplication::translate("Downloading", "Open hyphanet.org"), QMessageBox::ActionRole);
        box.exec();
        if (box.clickedButton() == site) {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.hyphanet.org/")));
        }
        return false;
    }
    if (!confirm(parent, QCoreApplication::translate("Downloading", "Use the Hyphanet node of this computer?"),
                 QCoreApplication::translate("Downloading", "Hyphanet, named Freenet before, is a separate program: install it from hyphanet.org and start it first. Its node "
                                                            "stores encrypted pieces of the files of the others. Nobody verifies the content of the freesites."))) {
        return false;
    }
    change(services, [](Settings& settings) { settings.hyphanetEnabled = true; });
    return true;
}

bool allowFamily(QWidget* parent, Services& services, SourceGroup group)
{
    switch (group) {
    case SourceGroup::Emule: return allowEd2k(parent, services);
    case SourceGroup::Onion: return allowTor(parent, services);
    case SourceGroup::I2p: return allowI2p(parent, services);
    case SourceGroup::Hyphanet: return allowHyphanet(parent, services);
    case SourceGroup::Ai: return allowAgents(parent, services);
    default: return true;
    }
}

void startDownloads(QWidget* parent, Services& services, const QList<DownloadRequest>& requests, std::function<void(const Status&)> done)
{
    constexpr qsizetype kMany = 10;
    const auto any = [&requests](auto condition) { return std::ranges::any_of(requests, condition, &DownloadRequest::link); };
    if (requests.size() > kMany && !confirm(parent, QCoreApplication::translate("Downloading", "Download %1 files?").arg(requests.size()))) {
        return;
    }
    if (any([](const QUrl& link) { return link.scheme() == QLatin1String("ed2k"); }) && !allowEd2k(parent, services)) {
        return;
    }
    if (any(&Downloads::isPeerToPeer) && services.settings().confirmPeers) {
        if (!confirm(parent, QCoreApplication::translate("Downloading", "Download from the other users?"),
                     QCoreApplication::translate("Downloading", "The other users of this network see the IP address of this computer, and receive parts of the file "
                                                                "from it. Download only what you have the right to download and to share."))) {
            return;
        }
        change(services, [](Settings& settings) { settings.confirmPeers = false; });
    }
    if (services.settings().keepTorrents && services.database()) {
        QList<TorrentLink> torrents;
        for (const auto& request : requests) {
            if (TorrentEngine::accepts(request.link)) {
                const bool magnet = request.link.scheme() == QLatin1String("magnet");
                const QString name = magnet && request.name.isEmpty() ? QUrlQuery(request.link).queryItemValue(QStringLiteral("dn"), QUrl::FullyDecoded) : request.name;
                torrents.append({request.link, magnet ? request.link : QUrl(), name, {}, -1, {}, true});
            }
        }
        if (const auto kept = services.database()->addTorrents(torrents); !kept) {
            qWarning("%s", qPrintable(kept.error().message));
        }
    }
    runAsync(parent,
             [&services, requests] {
                 Status first;
                 for (const auto& request : requests) {
                     if (const auto added = services.downloads().add(request.link, request.name); !added && first) {
                         first = added;
                     }
                 }
                 return first;
             },
             std::move(done));
}

} // namespace mse
