#include "core/LanguageModel.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace mse {
namespace {

/// Text literal of GBNF for a value of JSON.
QString literal(const QString& text)
{
    QString escaped = QString::fromUtf8(QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
    escaped.replace(u'\\', QLatin1String("\\\\")).replace(u'"', QLatin1String("\\\""));
    return u'"' + escaped + u'"';
}

QString rule(const QJsonObject& schema)
{
    const QString type = schema[QStringLiteral("type")].toString();
    if (const auto values = schema[QStringLiteral("enum")].toArray(); !values.isEmpty()) {
        QStringList choices;
        for (const auto& value : values) {
            choices.append(literal(value.toString()));
        }
        return u'(' + choices.join(QLatin1String(" | ")) + u')';
    }
    if (type == QLatin1String("object")) {
        const auto members = schema[QStringLiteral("properties")].toObject();
        QStringList parts;
        for (const auto& name : schema[QStringLiteral("required")].toArray()) {
            const QString separator = parts.isEmpty() ? QStringLiteral("\"{\" ") : QStringLiteral("\",\" ");
            parts.append(separator + literal(name.toString()) + QStringLiteral(" \":\" ") + rule(members[name.toString()].toObject()));
        }
        return u'(' + (parts.isEmpty() ? QStringLiteral("\"{\"") : parts.join(u' ')) + QStringLiteral(" \"}\")");
    }
    if (type == QLatin1String("array")) {
        const QString item = rule(schema[QStringLiteral("items")].toObject());
        const int more = std::max(1, schema[QStringLiteral("maxItems")].toInt(20)) - 1;
        return QStringLiteral("(\"[\" (%1 (\",\" %1){0,%2})? \"]\")").arg(item).arg(more);
    }
    if (type == QLatin1String("integer")) {
        return QStringLiteral("(\"0\" | [1-9] [0-9]{0,8})");
    }
    if (type == QLatin1String("boolean")) {
        return QStringLiteral("(\"true\" | \"false\")");
    }
    return QStringLiteral("(\"\\\"\" [^\"\\\\\\x00-\\x1F\\x7F]{0,%1} \"\\\"\")").arg(schema[QStringLiteral("maxLength")].toInt(200));
}

} // namespace

Result<QJsonObject> objectOf(const QString& answer)
{
    const qsizetype first = answer.indexOf(u'{');
    const qsizetype last = answer.lastIndexOf(u'}');
    const auto document = first < 0 || last < first ? QJsonDocument() : QJsonDocument::fromJson(answer.mid(first, last - first + 1).toUtf8());
    if (!document.isObject()) {
        return fail(ErrorCode::Format, QStringLiteral("The model did not give the expected answer"));
    }
    return document.object();
}

QString grammarOf(const QJsonObject& schema)
{
    return QStringLiteral("root ::= ") + rule(schema) + u'\n';
}

QJsonObject objectSchema(const QList<QPair<QString, QJsonObject>>& members)
{
    QJsonObject properties;
    QJsonArray names;
    for (const auto& [name, schema] : members) {
        properties[name] = schema;
        names.append(name);
    }
    return {{QStringLiteral("type"), QStringLiteral("object")}, {QStringLiteral("properties"), properties},
            {QStringLiteral("required"), names}, {QStringLiteral("additionalProperties"), false}};
}

QJsonObject arraySchema(const QJsonObject& items, int maxItems)
{
    return {{QStringLiteral("type"), QStringLiteral("array")}, {QStringLiteral("items"), items}, {QStringLiteral("maxItems"), maxItems}};
}

QJsonObject textSchema(int maxLength)
{
    return {{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("maxLength"), maxLength}};
}

QJsonObject choiceSchema(const QStringList& values)
{
    return {{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("enum"), QJsonArray::fromStringList(values)}};
}

QJsonObject integerSchema()
{
    return {{QStringLiteral("type"), QStringLiteral("integer")}};
}

} // namespace mse
