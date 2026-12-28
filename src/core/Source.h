/// @file Source.h
/// Description of a searchable source, and the file format of the catalogs.
#pragma once

#include "core/Result.h"
#include "core/Types.h"

namespace mse {

/// Family of sources, as displayed to the user.
enum class SourceGroup { Web, Media, Software, Ebook, Abandonware, Torrent, Emule, Onion, I2p, Hyphanet, Capsule, Ai };

/// How a source is queried. Each value has one SearchProvider.
enum class SourceKind {
    Json,        ///< Web API described by a mapping of its fields.
    Feed,        ///< RSS, Atom, OPDS or Torznab.
    Html,        ///< Result page described by regular expressions.
    Link,        ///< Website without an API: its search page is offered as a link.
    Ed2k,        ///< eD2k and Kad networks.
    Capsule,     ///< Search engine of Gemini or Gopher.
    Hyphanet,    ///< Page of the local node of Hyphanet that lists freesites.
    Agent,       ///< AI agent with a web search, or server of the Model Context Protocol.
};

/// Origin of a definition. It decides what the source is allowed to do.
enum class SourceOrigin { Builtin, Synchronized, User };

[[nodiscard]] QString groupId(SourceGroup group);
[[nodiscard]] const QList<SourceGroup>& allGroups();
[[nodiscard]] QString kindId(SourceKind kind);
/// Identifiers of the subjects, such as "medicine", in display order. A subject gathers sources
/// of several families.
[[nodiscard]] const QStringList& allTopics();

struct Source
{
    QString id;
    QString name;
    QString description;
    SourceGroup group{SourceGroup::Web};
    QString topic; ///< One of allTopics(), or empty.
    SourceKind kind{SourceKind::Link};
    /// Address with the placeholders {query}, {limit}, {language}, {category} and {key}.
    QString url;
    QString homepage;
    Categories categories; ///< Empty when the source returns every kind of content.
    QStringList languages; ///< Empty for an international source.
    QString rights;        ///< open, mixed, or unverified.
    QDate verified;        ///< Last day on which the address was known to work.
    bool enabled{true};
    int priority{50}; ///< 1 to 100. A higher value weighs more in the ranking.
    int timeout{15};  ///< Seconds.
    QString auth;     ///< Empty, basic, key, bearer, or form for a login page.
    QJsonObject options; ///< Mapping specific to the kind.
    SourceOrigin origin{SourceOrigin::Builtin};

    /// Host that receives the requests; empty for the eD2k and Kad networks.
    [[nodiscard]] QString host() const;
    [[nodiscard]] bool isOnion() const;
    [[nodiscard]] bool isI2p() const;
    /// Address of the local network, that only the user can declare.
    [[nodiscard]] bool isLocal() const { return options[QStringLiteral("local")].toBool(); }
    [[nodiscard]] bool accepts(const SearchQuery& query) const;
    /// True when the account has a user name, and not only a key.
    [[nodiscard]] bool hasUserName() const { return auth == QLatin1String("basic") || auth == QLatin1String("form"); }
    [[nodiscard]] QJsonObject toJson() const;
};

/// Verifies one definition. The error explains what must be corrected.
[[nodiscard]] Status validateSource(const Source& source);

/// Reads a catalog document: {"format": 1, "revision": "...", "sources": [...]}.
/// An invalid entry is skipped and described in `warnings`; the others are kept.
[[nodiscard]] Result<QList<Source>> parseCatalog(const QByteArray& json, SourceOrigin origin,
                                                 QStringList* warnings = nullptr);
[[nodiscard]] QByteArray writeCatalog(const QList<Source>& sources);

} // namespace mse
