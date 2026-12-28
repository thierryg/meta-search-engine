/// @file LanguageModel.h
/// Vocabulary shared by the local language model and by the AI agents of the Internet.
#pragma once

#include "core/Result.h"

#include <QJsonObject>
#include <QList>
#include <QUrl>

namespace mse {

/// One question, without memory of the previous ones.
struct ModelRequest
{
    QString system; ///< Instructions of the program.
    QString user;   ///< Text of the user, or data. Never trusted.
    QJsonObject schema;     ///< JSON schema of the answer; empty for a free text.
    bool webSearch{false};  ///< The model must search the web before it answers.
    int maxResults{10};     ///< Pages expected from the search.
    int maxTokens{512};     ///< Limit for the local model.
};

/// Page that a search tool really returned. The addresses written by a model are not used,
/// because it can invent them.
struct Citation
{
    QUrl url;
    QString title;
    QString excerpt;
    QString date;
};

struct ModelAnswer
{
    QString text;
    QList<Citation> citations;
    qint64 inputTokens{0};
    qint64 outputTokens{0};
};

/// Reads the JSON object of an answer, even inside a code block.
[[nodiscard]] Result<QJsonObject> objectOf(const QString& answer);

/// Translates a JSON schema into a GBNF grammar of llama.cpp. Supports the objects, whose
/// members are all required and come in the order of "required", the arrays, the texts with
/// `enum` or `maxLength`, the integers and the booleans.
[[nodiscard]] QString grammarOf(const QJsonObject& schema);

/// Helpers to write a schema.
[[nodiscard]] QJsonObject objectSchema(const QList<QPair<QString, QJsonObject>>& members);
[[nodiscard]] QJsonObject arraySchema(const QJsonObject& items, int maxItems);
[[nodiscard]] QJsonObject textSchema(int maxLength);
[[nodiscard]] QJsonObject choiceSchema(const QStringList& values);
[[nodiscard]] QJsonObject integerSchema();

} // namespace mse
