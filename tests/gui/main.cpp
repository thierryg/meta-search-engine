#include "gui/Theme.h"

#include <QApplication>
#include <QStandardPaths>

#include <gmock/gmock.h>

int main(int argc, char* argv[])
{
    qputenv("XDG_CURRENT_DESKTOP", "test"); // The settings of the real desktop are not read.
    // The password manager of the user is never opened. Unset, the default bus would be used.
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
    QStandardPaths::setTestModeEnabled(true); // Private QSettings files.
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("meta-search-engine-test"));
    QApplication::setApplicationName(QStringLiteral("test-%1").arg(QCoreApplication::applicationPid()));
    QApplication::setQuitOnLastWindowClosed(false);
    mse::Theme::apply(application, QStringLiteral("light"), 100, false);
    testing::InitGoogleMock(&argc, argv);
    return RUN_ALL_TESTS();
}
