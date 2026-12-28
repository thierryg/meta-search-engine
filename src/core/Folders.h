/// @file Folders.h
/// Download folders and file managers.
#pragma once

#include "core/Result.h"

#include <QStringList>

namespace mse {

/// Program and arguments, started without a shell.
struct Command
{
    QString program;
    QStringList arguments;

    bool operator==(const Command&) const = default;
};

/// File managers known by the program that are installed on this computer.
[[nodiscard]] QStringList installedFileManagers();
/// Command that shows a path. A file is selected in its folder when the program supports it.
/// An empty name uses the default file manager of the desktop. Never opens the file itself:
/// a downloaded program must not start by accident.
[[nodiscard]] Command revealCommand(const QString& fileManager, const QString& path);
/// Starts the file manager.
[[nodiscard]] Status revealInFileManager(const QString& fileManager, const QString& path);

} // namespace mse
