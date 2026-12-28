/// @file McpServer.h
/// Server of the Model Context Protocol: lets an AI agent use the search of this program.
#pragma once

#include "core/Result.h"

#include <QJsonObject>
#include <QList>

#include <functional>

namespace mse {

/// Function offered to the agents. The tools of this program only read.
struct McpTool
{
    using Function = std::function<Result<QJsonObject>(const QJsonObject& arguments)>;

    QString name;
    QString title;
    QString description;
    QJsonObject schema; ///< JSON schema of the arguments.
    Function run;
};

/// Answers one message after the other, without any transport. It speaks the version 2026-07-28
/// of the protocol, and the previous ones that begin with "initialize".
class McpServer
{
public:
    McpServer(QString instructions, QList<McpTool> tools) : m_instructions(std::move(instructions)), m_tools(std::move(tools)) {}

    /// Answer to one line of the input. Empty for a notification.
    [[nodiscard]] QByteArray handle(const QByteArray& line) const;

private:
    [[nodiscard]] QJsonObject answer(const QJsonObject& request) const;
    [[nodiscard]] QJsonObject call(const QJsonObject& parameters) const;

    QString m_instructions;
    QList<McpTool> m_tools;
};

} // namespace mse
