#include "gui/dialogs/AboutDialog.h"

#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFile>
#include <QPlainTextEdit>
#include <QUrl>

namespace mse {

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("About Meta Search Engine"));
    resize(560, 520);
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    auto* icon = new QLabel;
    icon->setPixmap(QApplication::windowIcon().pixmap(64));
    header->addWidget(icon, 0, Qt::AlignTop);
    auto* texts = new QVBoxLayout;
    texts->addWidget(titleLabel(QStringLiteral("Meta Search Engine")));
    texts->addWidget(mutedLabel(tr("Version %1").arg(QStringLiteral(MSE_VERSION))));
    header->addLayout(texts, 1);
    layout->addLayout(header);
    layout->addWidget(textLabel(tr("Searches the web, digital libraries, archives, torrents, eD2k networks and onion "
                                   "services from one window.")));
    auto* link = new QLabel(QStringLiteral("<a href=\"%1\">%1</a>").arg(QLatin1String(kProjectUrl)));
    link->setObjectName(QStringLiteral("projectLink"));
    link->setOpenExternalLinks(true);
    layout->addWidget(link);
    layout->addWidget(mutedLabel(tr("This program contains code of aMule, Tor and libtorrent. It is not affiliated with "
                                    "these projects. Download only what you have the right to download.")));
#ifdef MSE_WITH_ED2K
    layout->addWidget(textLabel(tr("The source code of this project has the MIT license. This program contains aMule, so the whole "
                                   "program is distributed under the GNU GPL, version 3.")));
#else
    layout->addWidget(textLabel(tr("MIT license")));
#endif
    auto* license = new QPlainTextEdit;
    license->setReadOnly(true);
    if (QFile file(QStringLiteral(":/meta-search-engine/LICENSE")); file.open(QIODevice::ReadOnly)) {
        license->setPlainText(QString::fromUtf8(file.readAll()));
    }
    layout->addWidget(license, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* project = iconButton(QStringLiteral("open"), tr("Open the project on GitHub"), this, [] {
        QDesktopServices::openUrl(QUrl(QLatin1String(kProjectUrl)));
    });
    project->setObjectName(QStringLiteral("projectButton"));
    buttons->addButton(project, QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

} // namespace mse
