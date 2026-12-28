/// @file NetworkReader.h
#pragma once

#include "core/Services.h"

#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QTextBrowser>

namespace mse {

/// Reads the pages of Tor, I2P, Gemini and Gopher, without another program. It only shows text: no script, no image, no form. A page therefore cannot reveal who reads it.
class NetworkReader final : public QDialog
{
    Q_OBJECT

public:
    NetworkReader(Services& services, const QUrl& address, QWidget* parent = nullptr);
    ~NetworkReader() override;

    /// Shows an address that a regular browser cannot open, or that would show its name to the DNS.
    /// Returns false for the other addresses.
    static bool open(QWidget* parent, Services& services, const QUrl& address);
    void load(const QUrl& address);

private:
    void display(const QUrl& address, const Result<HttpResponse>& response);

    Services& m_services;
    bool m_tor; ///< Started on an onion service: the regular sites are then read through Tor.
    QList<QUrl> m_history;
    QUrl m_address; ///< Page on the screen.
    std::stop_source m_stop;
    QLineEdit* m_line;
    QPushButton* m_back;
    QTextBrowser* m_page;
};

/// Keeps the text and the links of a page. Everything that could load something else, or that
/// the text browser would display as text, is removed.
[[nodiscard]] QString readableHtml(const QString& html);

} // namespace mse
