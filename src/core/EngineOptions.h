/// @file EngineOptions.h
/// Translation of the preferences into the native options of each engine.
#pragma once

#include "core/Ed2kEngine.h"
#include "core/Settings.h"
#include "core/TorrentEngine.h"

namespace mse {

/// "NAME=VALUE" lines of the user, without those that the program must control. An invalid line
/// is described in `refused`.
using NativeOptions = QList<QPair<QString, QString>>;
[[nodiscard]] NativeOptions extraOptions(SettingSection engine, const QStringList& lines, QStringList* refused = nullptr);

/// The reduced speeds apply now.
[[nodiscard]] bool isReduced(const Settings& settings, const QDateTime& now);

[[nodiscard]] TorrentOptions torrentOptions(const Settings& settings, const QDateTime& now);
[[nodiscard]] Ed2kOptions ed2kOptions(const Settings& settings, const QDateTime& now);
/// Lines of the file torrc.
[[nodiscard]] QStringList torOptions(const Settings& settings);
/// Lines "name=value" of the options of i2pd.
[[nodiscard]] QStringList i2pOptions(const Settings& settings);
/// Lines "name=value" of the file freenet.ini.
[[nodiscard]] QStringList hyphanetOptions(const Settings& settings);

} // namespace mse
