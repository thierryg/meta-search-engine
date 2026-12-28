/// @file Assistant.h
/// Search in plain words: a language model writes the criteria, then chooses the best results.
#pragma once

#include "core/LanguageModel.h"
#include "core/Source.h"
#include "core/Types.h"

#include <functional>
#include <stop_token>

namespace mse {

/// Criteria read in a sentence.
struct SearchPlan
{
    SearchQuery query;
    bool byModel{false}; ///< False when the simple rules of the program read the sentence.
    QString problem;     ///< Why the model did not answer.
};

/// The model proposes, the program verifies. A model can invent a limit or a language, so each
/// criterion must have a trace in the sentence. The results are untrusted texts, which could
/// contain orders for the model: it has no tool, and can only answer numbers of the list.
/// Thread-safe when the model is.
class Assistant
{
public:
    using Model = std::function<Result<ModelAnswer>(const ModelRequest& request, const std::stop_token& stop)>;

    /// The smallest models read a sentence well, but cannot compare results: `ranks` is false.
    explicit Assistant(Model model, bool ranks = true) : m_model(std::move(model)), m_ranks(ranks) {}

    [[nodiscard]] bool canRank() const { return m_model && m_ranks; }

    /// Never fails: without a model, the rules find the sizes, the years and the formats.
    [[nodiscard]] SearchPlan understand(const QString& sentence, std::stop_token stop = {}) const;

    /// Best results first, marked as chosen, with the criteria that they match. The others follow
    /// in their order.
    [[nodiscard]] Result<QList<SearchResult>> rank(const SearchQuery& query, QList<SearchResult> results, std::stop_token stop = {}) const;

    /// Criteria found without a model.
    [[nodiscard]] static SearchQuery readRules(const QString& sentence);
    /// Keeps the criteria of a model that the sentence justifies.
    [[nodiscard]] static SearchQuery verify(const QString& sentence, const QJsonObject& answer);

private:
    Model m_model;
    bool m_ranks;
};

/// Criteria of a query as a short text, for an agent or for a list to rank.
[[nodiscard]] QString describe(const SearchQuery& query);

} // namespace mse
