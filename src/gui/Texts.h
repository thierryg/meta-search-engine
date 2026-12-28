/// @file Texts.h
/// Translated names of the values of the domain.
#pragma once

#include "core/AgentMonitor.h"
#include "core/DownloadEngine.h"
#include "core/Settings.h"
#include "core/Source.h"
#include "core/SourceWatcher.h"
#include "core/TrafficMeter.h"

#include <QColor>
#include <QCoreApplication>

namespace mse {

class Texts
{
    Q_DECLARE_TR_FUNCTIONS(Texts)

public:
    [[nodiscard]] static QString category(Category category);
    [[nodiscard]] static QString group(SourceGroup group);
    /// Short name for a button.
    [[nodiscard]] static QString family(SourceGroup group);
    /// What the family contains, and how the program uses it.
    [[nodiscard]] static QString explanation(SourceGroup group);
    /// Name of the icon of a family or of a type of content.
    [[nodiscard]] static QString icon(SourceGroup group);
    /// Where the results of a source appear.
    [[nodiscard]] static QString method(SourceKind kind);
    [[nodiscard]] static QString agentState(AgentMonitor::Phase phase);
    [[nodiscard]] static bool isWorking(AgentMonitor::Phase phase) { return phase == AgentMonitor::Phase::Connected; }
    /// Name of a subject of allTopics().
    [[nodiscard]] static QString topic(const QString& id);
    [[nodiscard]] static QString rights(const QString& id);
    [[nodiscard]] static QString transferState(TransferState state);
    [[nodiscard]] static QString protocol(Protocol protocol);
    [[nodiscard]] static QString channel(Channel channel);
    /// Short state of a site, with its colour.
    [[nodiscard]] static QPair<QString, QColor> watch(const WatchRecord& record);
    [[nodiscard]] static QString watchDetails(const WatchRecord& record);
    [[nodiscard]] static QString section(SettingSection section);
    /// Translated family of the error, followed by its technical description.
    [[nodiscard]] static QString error(const Error& error);
    /// Translation of a text of the table of the settings.
    [[nodiscard]] static QString setting(const char* text);
};

} // namespace mse
