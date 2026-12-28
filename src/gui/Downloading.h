/// @file Downloading.h
/// Start of a download from any page, with the questions that it needs.
#pragma once

#include "core/Services.h"

#include <QWidget>

#include <functional>

namespace mse {

/// Link to download, and the name of the file when it is known.
struct DownloadRequest
{
    QUrl link;
    QString name;
};

/// Asks the user to accept the connection to eD2k and Kad, then remembers the answer.
[[nodiscard]] bool allowEd2k(QWidget* parent, Services& services);
/// Asks the user to accept Tor, then remembers the answer.
[[nodiscard]] bool allowTor(QWidget* parent, Services& services);
/// Asks the user to accept that the AI agents receive the searches, then remembers the answer.
[[nodiscard]] bool allowAgents(QWidget* parent, Services& services);
/// Asks for the agreement that a family of sources needs, if any.
[[nodiscard]] bool allowFamily(QWidget* parent, Services& services, SourceGroup group);
/// Adds links to the downloads. Before the first use of a peer-to-peer network, explains that
/// the others see the address of the computer. `done` is called in the main thread, except
/// when the user refused. It receives the first failure.
void startDownloads(QWidget* parent, Services& services, const QList<DownloadRequest>& requests, std::function<void(const Status&)> done);

} // namespace mse
