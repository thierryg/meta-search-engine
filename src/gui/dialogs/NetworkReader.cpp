#include "gui/dialogs/NetworkReader.h"

#include "core/AddressPolicy.h"
#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/widgets/Widgets.h"

#include <QHBoxLayout>
#include <QRegularExpression>

namespace mse {
namespace {

constexpr qint64 kMaxPage = 4 * 1024 * 1024;

/// QTextBrowser would read the local files named by a page.
class TextOnlyBrowser final : public QTextBrowser
{
public:
    QVariant loadResource(int, const QUrl&) override { return QByteArray(""); }
};

} // namespace

QString readableHtml(const QString& html)
{
    constexpr auto options = QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption;
    static const QRegularExpression blocks(QStringLiteral("<(script|style|noscript|svg|iframe|object|template|select)\\b.*?</\\1\\s*>|<!--.*?-->"), options);
    static const QRegularExpression tags(QStringLiteral("</?(?:script|style|svg|img|picture|source|video|audio|embed|object|iframe|link|meta|base|input|button|form|textarea)\\b[^>]*>"), options);
    static const QRegularExpression attributes(QStringLiteral("\\s(?:style|class|id|bgcolor|background|color|width|height|on\\w+)\\s*=\\s*(?:\"[^\"]*\"|'[^']*'|[^\\s>]+)"), options);
    QString text = html;
    return text.remove(blocks).remove(tags).remove(attributes);
}

NetworkReader::NetworkReader(Services& services, const QUrl& address, QWidget* parent) : QDialog(parent), m_services(services), m_tor(isOnionHost(address.host()))
{
    setWindowTitle(tr("Page of %1").arg(address.host()));
    resize(860, 640);
    auto* layout = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    m_back = new QPushButton(tr("Back"));
    m_back->setEnabled(false);
    connect(m_back, &QPushButton::clicked, this, [this] {
        const QUrl previous = m_history.takeLast();
        m_address.clear(); // The current page must not go into the history.
        load(previous);
    });
    m_line = new QLineEdit;
    m_line->setObjectName(QStringLiteral("address"));
    connect(m_line, &QLineEdit::returnPressed, this, [this] { load(QUrl::fromUserInput(m_line->text().trimmed())); });
    top->addWidget(m_back);
    top->addWidget(m_line, 1);
    layout->addLayout(top);
    layout->addWidget(mutedLabel(tr("Text only: no script, no image and no form. Nobody verifies the content of these networks.")));
    m_page = new TextOnlyBrowser;
    m_page->setObjectName(QStringLiteral("page"));
    m_page->setOpenLinks(false);
    connect(m_page, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        const QUrl target = m_address.resolved(link);
        SearchResult file;
        file.title = target.fileName();
        file.url = target;
        if (const QUrl download = Downloads::linkOf(file); !download.isEmpty()) {
            startDownloads(this, m_services, {{download, file.title}}, [this](const Status& status) {
                if (!status) {
                    showError(this, Texts::error(status.error()));
                }
            });
        } else {
            load(target);
        }
    });
    layout->addWidget(m_page, 1);
    load(address);
}

bool NetworkReader::open(QWidget* parent, Services& services, const QUrl& address)
{
    const bool onion = isOnionHost(address.host());
    if (!onion && !isI2pHost(address.host()) && !isCapsule(address)) {
        return false;
    }
    if (isCapsule(address) || allowFamily(parent, services, onion ? SourceGroup::Onion : SourceGroup::I2p)) {
        auto* reader = new NetworkReader(services, address, parent);
        reader->setAttribute(Qt::WA_DeleteOnClose);
        reader->show();
    }
    return true;
}

NetworkReader::~NetworkReader()
{
    m_stop.request_stop();
}

void NetworkReader::load(const QUrl& address)
{
    m_stop.request_stop();
    m_stop = {};
    m_line->setText(address.toString());
    m_page->setPlainText(isCapsule(address) || isI2pHost(address.host()) ? tr("Loading…") : tr("Loading through Tor…"));
    if (m_address.isValid()) {
        m_history.append(m_address);
    }
    m_back->setEnabled(!m_history.isEmpty());
    m_address = address;
    const auto show = [this, address](const Result<HttpResponse>& response) {
        if (address == m_address) { // Else the user already chose another page.
            display(address, response);
        }
    };
    if (isCapsule(address)) {
        runAsync(this, [&capsules = m_services.capsules(), address, stop = m_stop.get_token()] { return capsules.fetch(address, stop); }, show);
        return;
    }
    if (!isHiddenHost(address.host()) && !m_tor) {
        display(address, fail(ErrorCode::Blocked, tr("This link leaves the network. Copy the address to open it in a browser.")));
        return;
    }
    HttpRequest request;
    request.url = address;
    request.viaTor = !isI2pHost(address.host()); // Also for the regular sites, reached from an onion page.
    request.timeout = std::chrono::seconds(45);
    request.maxBytes = kMaxPage;
    runAsync(this, [&http = m_services.http(), request, stop = m_stop.get_token()] { return http.fetch(request, stop); },
             show);
}

void NetworkReader::display(const QUrl& address, const Result<HttpResponse>& response)
{
    if (!response) {
        m_page->setPlainText(Texts::error(response.error()));
        return;
    }
    m_address = response->url.isEmpty() ? address : response->url;
    m_line->setText(m_address.toString());
    const QByteArray type = response->headers.value("content-type").toLower();
    const QString text = QString::fromUtf8(response->body);
    if (type.contains("gemini") || type.contains("gopher-menu")) {
        m_page->setHtml(capsuleHtml(*response));
    } else if (type.isEmpty() || type.contains("html")) {
        m_page->setHtml(readableHtml(text));
    } else if (type.startsWith("text/")) {
        m_page->setPlainText(text);
    } else {
        m_page->setPlainText(tr("This address is not a page."));
    }
}

} // namespace mse
