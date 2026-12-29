// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"
#include "vault/core/SecureBuffer.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <cstdio>
#include <cstdlib>

namespace {

// Keep logcat clean and privacy-safe: never print user content.
void privacySafeMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &) {
    const char *level = "info";
    switch (type) {
    case QtDebugMsg:
#ifdef NDEBUG
        return;
#else
        level = "debug";
        break;
#endif
    case QtInfoMsg:
        level = "info";
        break;
    case QtWarningMsg:
        level = "warning";
        break;
    case QtCriticalMsg:
        level = "critical";
        break;
    case QtFatalMsg:
        level = "fatal";
        break;
    }
    const char *category = (context.category && context.category[0] != '\0') ? context.category : "moodboost";
    std::fprintf(stderr, "[Moodboost:%s] (%s:%d)\n", level, category, context.line);
    if (type == QtFatalMsg) {
        std::abort();
    }
}

} // namespace

int main(int argc, char *argv[]) {
    moodboost::hardenProcessSecurity(); // desktop main parity
    qInstallMessageHandler(privacySafeMessageHandler);
    // Mobile-first Material look for Qt Quick Controls (falls back gracefully
    // to the default style if the plugin is unavailable).
    qputenv("QT_QUICK_CONTROLS_STYLE", QByteArrayLiteral("Material"));

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Moodboost"));
    app.setApplicationDisplayName(QStringLiteral("Moodboost"));
    app.setApplicationVersion(QStringLiteral(MOODBOOST_APP_VERSION));
    app.setOrganizationName(QStringLiteral("Moodboost"));
    app.setOrganizationDomain(QStringLiteral("io.moodboost"));

    AppController controller;

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    engine.loadFromModule(QStringLiteral("MoodboostAndroid"), QStringLiteral("Main"));

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    return app.exec();
}
