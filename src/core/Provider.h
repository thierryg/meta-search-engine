/// @file Provider.h
/// Strategies that query one source each.
#pragma once

#include "core/Http.h"
#include "core/SecretStore.h"
#include "core/SiteSessions.h"
#include "core/Source.h"

#include <memory>
#include <stop_token>

namespace mse {

class Ed2kEngine;
class CapsuleClient;
class HyphanetClient;
struct AgentAccess;

/// Everything a provider needs for one search.
struct SearchContext
{
    Source source;
    SearchQuery query;
    Credentials credentials;
    std::stop_token stop;
};

/// Strategy that translates a query for one kind of source. Runs in a worker thread and
/// keeps no state between two searches.
class SearchProvider
{
public:
    SearchProvider() = default;
    SearchProvider(const SearchProvider&) = delete;
    SearchProvider& operator=(const SearchProvider&) = delete;
    virtual ~SearchProvider() = default;

    [[nodiscard]] virtual Result<QList<SearchResult>> search(const SearchContext& context) = 0;
};

/// Interface of the factory, replaced by a mock in the tests of the engine.
class ProviderFactory
{
public:
    ProviderFactory() = default;
    ProviderFactory(const ProviderFactory&) = delete;
    ProviderFactory& operator=(const ProviderFactory&) = delete;
    virtual ~ProviderFactory() = default;

    [[nodiscard]] virtual std::unique_ptr<SearchProvider> create(SourceKind kind) = 0;
};

/// Factory of the application. Its dependencies must outlive the providers. Without `agents`,
/// the AI agents are not available.
class DefaultProviderFactory final : public ProviderFactory
{
public:
    DefaultProviderFactory(SiteSessions& http, Ed2kEngine& ed2k, const AgentAccess* agents = nullptr, CapsuleClient* capsules = nullptr,
                           HyphanetClient* hyphanet = nullptr)
        : m_http(http), m_ed2k(ed2k), m_agents(agents), m_capsules(capsules), m_hyphanet(hyphanet)
    {
    }

    [[nodiscard]] std::unique_ptr<SearchProvider> create(SourceKind kind) override;

private:
    SiteSessions& m_http;
    Ed2kEngine& m_ed2k;
    const AgentAccess* m_agents;
    CapsuleClient* m_capsules;
    HyphanetClient* m_hyphanet;
};

/// Base of the providers that download one page (Template Method pattern): the request
/// is common, only parse() differs.
class WebProvider : public SearchProvider
{
public:
    explicit WebProvider(SiteSessions& http) : m_http(http) {}

    [[nodiscard]] Result<QList<SearchResult>> search(const SearchContext& context) final;

protected:
    /// Hook for the sources that need a first request.
    [[nodiscard]] virtual Status prepare(const SearchContext& context, HttpRequest& request);
    [[nodiscard]] virtual Result<QList<SearchResult>> parse(const SearchContext& context,
                                                            const HttpResponse& response) const = 0;
    SiteSessions& m_http;
};

/// JSON answers, read with the mapping `options.items` and `options.fields`.
class JsonProvider final : public WebProvider
{
public:
    using WebProvider::WebProvider;

protected:
    /// Sends `options.body` in a POST request, when it is present.
    Status prepare(const SearchContext& context, HttpRequest& request) override;
    Result<QList<SearchResult>> parse(const SearchContext& context, const HttpResponse& response) const override;
};

/// RSS, Atom, OPDS and Torznab answers.
class FeedProvider final : public WebProvider
{
public:
    using WebProvider::WebProvider;

protected:
    Result<QList<SearchResult>> parse(const SearchContext& context, const HttpResponse& response) const override;
};

/// Result pages, read with regular expressions of the catalog. Without them, each row of a table
/// or of a list that contains the words becomes a result, which suits most indexes of torrents.
class HtmlProvider final : public WebProvider
{
public:
    using WebProvider::WebProvider;

protected:
    /// Copies the hidden fields of the search form (`options.formUrl`) into the request.
    Status prepare(const SearchContext& context, HttpRequest& request) override;
    Result<QList<SearchResult>> parse(const SearchContext& context, const HttpResponse& response) const override;
};

/// Offers the search page of a website, without any request.
class LinkProvider final : public SearchProvider
{
public:
    [[nodiscard]] Result<QList<SearchResult>> search(const SearchContext& context) override;
};

/// Replaces the placeholders of the address. Every value is percent-encoded.
[[nodiscard]] QUrl buildUrl(const Source& source, const SearchQuery& query, const Credentials& credentials);
/// Fills the common members and verifies them. A missing title or a dangerous link discards
/// the result.
[[nodiscard]] bool completeResult(const SearchContext& context, const QUrl& base, SearchResult& result);
/// Removes the tags and decodes the entities.
[[nodiscard]] QString plainText(const QString& html);
/// Reads "a.b.0.c" in a JSON value.
[[nodiscard]] QJsonValue jsonAt(const QJsonValue& root, const QString& path);

} // namespace mse
