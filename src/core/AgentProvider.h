/// @file AgentProvider.h
/// Searches the web with an AI agent, or with the search tool of an MCP server.
#pragma once

#include "core/AgentClient.h"
#include "core/Provider.h"

#include <functional>

namespace mse {

/// Conditions of the paid requests, shared by the searches and by the assistant.
struct AgentAccess
{
    AgentLedger& ledger;
    std::function<int()> monthlyLimit;

    /// Asks the question when the limit allows it, and counts it.
    [[nodiscard]] Result<ModelAnswer> ask(HttpClient& http, const Source& agent, const Credentials& credentials,
                                          const ModelRequest& request, const std::stop_token& stop) const;
};

/// Only the pages that the search tool of the agent returned become results. An address that
/// the model wrote itself could be invented.
class AgentProvider final : public SearchProvider
{
public:
    AgentProvider(HttpClient& http, const AgentAccess& access) : m_http(http), m_access(access) {}

    [[nodiscard]] Result<QList<SearchResult>> search(const SearchContext& context) override;

private:
    HttpClient& m_http;
    const AgentAccess& m_access;
};

} // namespace mse
