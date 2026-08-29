// SPDX-License-Identifier: GPL-3.0-or-later
#include "localization.h"
#include "session.h"
#include "window.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QLocale>
#include <QTimer>

#ifndef SYNAPSE_KNOWLEDGE_GUI_VERSION
#define SYNAPSE_KNOWLEDGE_GUI_VERSION "0.1.0-alpha.3"
#endif

namespace {

QString requestedDesktopLocale() {
    QString locale = qEnvironmentVariable("LC_ALL");
    if (locale.isEmpty()) locale = qEnvironmentVariable("LC_MESSAGES");
    if (locale.isEmpty()) locale = qEnvironmentVariable("LANG");
    if (locale.isEmpty() || locale == QStringLiteral("C")
        || locale.startsWith(QStringLiteral("C."))) return QStringLiteral("en_US");
    return locale;
}

QString defaultProvider(const QString &name) {
    const QString sibling = QCoreApplication::applicationDirPath() + QLatin1Char('/') + name;
    if (QFileInfo(sibling).isExecutable()) return QFileInfo(sibling).canonicalFilePath();
    return QStringLiteral("/usr/bin/") + name;
}

QString validatedExecutable(const QString &candidate) {
    const QFileInfo information(candidate);
    if (!information.isAbsolute() || !information.exists() || !information.isFile()
        || !information.isExecutable()) return {};
    return information.canonicalFilePath();
}

} // namespace

int main(int argc, char **argv) {
    const QString desktopLocale = requestedDesktopLocale();
    qputenv("LC_ALL", QByteArray("C.UTF-8"));
    qputenv("LANG", QByteArray("C.UTF-8"));
    QLocale::setDefault(QLocale(QStringLiteral("en_US")));
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("synapse-knowledge-gui"));
    QCoreApplication::setApplicationVersion(
        QStringLiteral(SYNAPSE_KNOWLEDGE_GUI_VERSION));
    QCoreApplication::setOrganizationName(QStringLiteral("Synapse"));
    QApplication::setDesktopFileName(QStringLiteral("org.synapse.Knowledge"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Lossless Markdown vault editor with Doc preview and Chart graphs"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption vaultOption(QStringLiteral("vault"),
        QStringLiteral("Markdown vault directory."), QStringLiteral("path"));
    const QCommandLineOption noteOption(QStringLiteral("note"),
        QStringLiteral("Initial vault-relative note ID."), QStringLiteral("id"));
    const QCommandLineOption localeOption(QStringLiteral("locale"),
        QStringLiteral("Interface locale from the pinned release set."),
        QStringLiteral("locale"));
    const QCommandLineOption knowledgeOption(QStringLiteral("knowledge-provider"),
        QStringLiteral("Authoritative synapse-knowledge executable (development/testing only)."),
        QStringLiteral("path"));
    const QCommandLineOption editorOption(QStringLiteral("editor-provider"),
        QStringLiteral("Authoritative synapse-editor executable (development/testing only)."),
        QStringLiteral("path"));
    const QCommandLineOption docOption(QStringLiteral("doc-provider"),
        QStringLiteral("Authoritative synapse-doc executable (development/testing only)."),
        QStringLiteral("path"));
    const QCommandLineOption chartOption(QStringLiteral("chart-provider"),
        QStringLiteral("Authoritative synapse-chart executable (development/testing only)."),
        QStringLiteral("path"));
    const QCommandLineOption testTimeoutOption(QStringLiteral("test-ready-timeout"),
        QStringLiteral("Exit after the initial contracts are validated."),
        QStringLiteral("milliseconds"));
    const QCommandLineOption testScreenshotOption(QStringLiteral("test-screenshot"),
        QStringLiteral("Capture the validated test window before exiting."),
        QStringLiteral("absolute-path"));
    const QCommandLineOption testSearchOption(QStringLiteral("test-search"),
        QStringLiteral("Run one bounded saved-vault search before test capture."),
        QStringLiteral("query"));
    parser.addOptions({vaultOption, noteOption, localeOption, knowledgeOption, editorOption,
                       docOption, chartOption, testTimeoutOption, testScreenshotOption,
                       testSearchOption});
    parser.addPositionalArgument(QStringLiteral("vault"),
                                 QStringLiteral("Markdown vault directory."),
                                 QStringLiteral("[vault]"));
    parser.process(application);

    const QStringList positional = parser.positionalArguments();
    if (positional.size() > 1 || (parser.isSet(vaultOption) && !positional.isEmpty())) {
        qCritical("synapse-knowledge-gui: provide exactly one vault");
        return 2;
    }
    const QString vault = parser.isSet(vaultOption) ? parser.value(vaultOption)
        : (positional.isEmpty() ? QString() : positional.first());
    if (vault.isEmpty() || !QFileInfo(vault).isAbsolute()) {
        qCritical("synapse-knowledge-gui: an absolute vault path is required");
        return 2;
    }

    const QString knowledgeProvider = validatedExecutable(parser.isSet(knowledgeOption)
        ? parser.value(knowledgeOption) : defaultProvider(QStringLiteral("synapse-knowledge")));
    const QString editorProvider = validatedExecutable(parser.isSet(editorOption)
        ? parser.value(editorOption) : defaultProvider(QStringLiteral("synapse-editor")));
    const QString docProvider = validatedExecutable(parser.isSet(docOption)
        ? parser.value(docOption) : defaultProvider(QStringLiteral("synapse-doc")));
    const QString chartProvider = validatedExecutable(parser.isSet(chartOption)
        ? parser.value(chartOption) : defaultProvider(QStringLiteral("synapse-chart")));
    if (knowledgeProvider.isEmpty() || editorProvider.isEmpty()
        || docProvider.isEmpty() || chartProvider.isEmpty()) {
        qCritical("synapse-knowledge-gui: authoritative providers are unavailable");
        return 2;
    }
    qputenv("SYNAPSE_KNOWLEDGE_DOC", docProvider.toUtf8());

    int testTimeout = 0;
    if (parser.isSet(testTimeoutOption)) {
        bool valid = false;
        testTimeout = parser.value(testTimeoutOption).toInt(&valid);
        if (!valid || testTimeout < 250 || testTimeout > 180000) {
            qCritical("synapse-knowledge-gui: test timeout must be between 250 and 180000 ms");
            return 2;
        }
    }
    const QString screenshot = parser.value(testScreenshotOption);
    if (!screenshot.isEmpty()
        && (testTimeout == 0 || !QFileInfo(screenshot).isAbsolute())) {
        qCritical("synapse-knowledge-gui: a screenshot requires an absolute path and test timeout");
        return 2;
    }
    const QString testSearch = parser.value(testSearchOption);
    bool invalidSearch = testSearch.toUtf8().size() > 256;
    for (const QChar character : testSearch) {
        const ushort value = character.unicode();
        if (value < 0x20U || value == 0x7fU) { invalidSearch = true; break; }
    }
    if (!testSearch.isEmpty() && (testTimeout == 0 || invalidSearch)) {
        qCritical("synapse-knowledge-gui: test search requires a timeout and bounded text");
        return 2;
    }

    LocalizationManager localization;
    const QString requestedLocale = parser.isSet(localeOption)
        ? parser.value(localeOption) : desktopLocale;
    if (!localization.initialize(requestedLocale)) {
        qCritical("synapse-knowledge-gui: translation catalogs are unavailable");
        return 2;
    }
    KnowledgeSession session(knowledgeProvider, editorProvider,
                             docProvider, chartProvider);
    KnowledgeWindow window(&session, &localization);
    window.show();

    QTimer timeout;
    if (testTimeout > 0) {
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &application,
                         [&application]() { application.exit(4); });
        const auto finishTest = [&application, &timeout, &window, screenshot](bool success) {
            timeout.stop();
            QTimer::singleShot(screenshot.isEmpty() ? 25 : 300, &application,
                               [&application, &window, screenshot, success]() {
                if (success && !screenshot.isEmpty()
                    && !window.grab().save(screenshot)) {
                    application.exit(6);
                    return;
                }
                application.exit(success ? 0 : 5);
            });
        };
        QObject::connect(&session, &KnowledgeSession::initialLoadFinished, &application,
                         [&application, &session, testSearch, finishTest](bool success) {
            if (!success || testSearch.isEmpty()) {
                finishTest(success);
                return;
            }
            QObject::connect(&session, &KnowledgeSession::searchFinished,
                             &application,
                             [finishTest](bool searchSuccess, int) {
                finishTest(searchSuccess);
            }, Qt::SingleShotConnection);
            session.searchVault(testSearch);
        });
        timeout.start(testTimeout);
    }

    session.openVault(vault, parser.value(noteOption));
    return application.exec();
}
