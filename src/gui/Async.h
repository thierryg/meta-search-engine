/// @file Async.h
/// Execution of slow operations outside of the interface thread.
#pragma once

#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QThreadPool>

namespace mse {

/// Runs `work` in the global thread pool, then `done` with its value in the main thread. `done`
/// is skipped when `context` was destroyed. `work` must only use thread-safe objects that
/// live as long as the application, because it is not interrupted.
template <typename Work, typename Done> void runAsync(QObject* context, Work work, Done done)
{
    QThreadPool::globalInstance()->start(
        [guard = QPointer<QObject>(context), work = std::move(work), done = std::move(done)]() mutable {
            auto value = work();
            QMetaObject::invokeMethod(
                qApp,
                [guard, value = std::move(value), done = std::move(done)]() mutable {
                    if (guard) {
                        done(std::move(value));
                    }
                },
                Qt::QueuedConnection);
        });
}

} // namespace mse
