#include "core/Folders.h"

#include "core/Files.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace mse {
namespace {

struct Manager
{
    const char* program;
    const char* selectOption; ///< Null when the program can only open a folder.
};

constexpr Manager kManagers[]{{"nautilus", "--select"}, {"dolphin", "--select"}, {"nemo", ""},
                              {"thunar", nullptr},      {"caja", "--select"},    {"pcmanfm-qt", nullptr},
                              {"pcmanfm", nullptr},     {"konqueror", "--select"}, {"krusader", nullptr},
                              {"doublecmd", nullptr}};

} // namespace

QStringList installedFileManagers()
{
    QStringList names;
    for (const auto& manager : kManagers) {
        if (const QString name = QLatin1String(manager.program); !QStandardPaths::findExecutable(name).isEmpty()) {
            names.append(name);
        }
    }
    return names;
}

Command revealCommand(const QString& fileManager, const QString& path)
{
    const QFileInfo info(path);
    const QString folder = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    if (fileManager.isEmpty()) {
        return {QStringLiteral("xdg-open"), {folder}};
    }
    for (const auto& manager : kManagers) {
        if (QFileInfo(fileManager).fileName() == QLatin1String(manager.program) && manager.selectOption && info.isFile()) {
            QStringList arguments{info.absoluteFilePath()};
            if (*manager.selectOption) {
                arguments.prepend(QLatin1String(manager.selectOption));
            }
            return {fileManager, arguments};
        }
    }
    return {fileManager, {folder}};
}

Status revealInFileManager(const QString& fileManager, const QString& path)
{
    if (!QFileInfo::exists(path)) {
        return fail(ErrorCode::NotFound, QStringLiteral("%1 does not exist").arg(path));
    }
    const Command command = revealCommand(fileManager, path);
    if (!QProcess::startDetached(command.program, command.arguments)) {
        return fail(ErrorCode::Unavailable, QStringLiteral("%1 cannot be started").arg(command.program));
    }
    return {};
}

} // namespace mse
