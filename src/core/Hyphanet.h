/// @file Hyphanet.h
/// Connector to the local node of Hyphanet, the network that was named Freenet.
#pragma once

#include "core/Http.h"
#include "core/Provider.h"

namespace mse {

struct HyphanetOptions
{
    bool enabled{false};
    QUrl node; ///< Web interface of the node (FProxy).
    std::chrono::milliseconds timeout{180000};
    int maxMiB{4};
};

/// Reads freesites through the web interface of a node: the one that this program starts, or the one
/// of the user.
class HyphanetClient
{
public:
    using OptionsProvider = std::function<HyphanetOptions()>;

    /// Starts the integrated node when it is needed, and gives its address. Slow.
    using NodeProvider = std::function<Result<QUrl>(const std::stop_token&)>;

    /// Without `node`, the address of the options is used.
    HyphanetClient(HttpClient& http, OptionsProvider options, NodeProvider node = {}) : m_http(http), m_options(std::move(options)), m_node(std::move(node)) {}

    /// Name of the node. An error when it does not run.
    [[nodiscard]] Result<QString> version(std::stop_token stop = {});
    /// Page of a key such as "USK@.../name/1/".
    [[nodiscard]] Result<HttpResponse> fetch(const QString& key, std::stop_token stop = {});

private:
    [[nodiscard]] Result<HttpResponse> request(const QString& path, std::chrono::milliseconds timeout, std::stop_token stop);

    HttpClient& m_http;
    OptionsProvider m_options;
    NodeProvider m_node;
};

/// Hyphanet has no search server: this strategy reads a public index of freesites, and keeps the
/// entries that contain the words.
class HyphanetProvider final : public SearchProvider
{
public:
    explicit HyphanetProvider(HyphanetClient& client) : m_client(client) {}

    [[nodiscard]] Result<QList<SearchResult>> search(const SearchContext& context) override;

private:
    HyphanetClient& m_client;
};

} // namespace mse
