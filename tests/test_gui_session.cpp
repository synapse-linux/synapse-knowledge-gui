// SPDX-License-Identifier: MIT
#include "localization.h"
#include "session.h"
#include "source_projection.h"
#include "window.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QInputDialog>
#include <QLineEdit>
#include <QListView>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QTextCursor>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <sys/stat.h>

namespace {

class ScopedEnvironment final {
public:
    ScopedEnvironment(const char *name, const QByteArray &value)
        : name_(name), existed_(qEnvironmentVariableIsSet(name)),
          previous_(qgetenv(name)) {
        qputenv(name, value);
    }

    ~ScopedEnvironment() {
        if (existed_) qputenv(name_.constData(), previous_);
        else qunsetenv(name_.constData());
    }

private:
    QByteArray name_;
    bool existed_ = false;
    QByteArray previous_;
};

QString sha256(const QByteArray &value) {
    return QString::fromLatin1(QCryptographicHash::hash(
        value, QCryptographicHash::Sha256).toHex());
}

} // namespace

class GuiSessionTest final : public QObject {
    Q_OBJECT

private:
    static bool writeFile(const QString &path, const QByteArray &content) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        const bool complete = file.write(content) == content.size();
        file.close();
        return complete && QFile::setPermissions(path, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner);
    }

    static QByteArray readFile(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        return file.readAll();
    }

    static bool lastSuccess(const QSignalSpy &spy) {
        return !spy.isEmpty() && spy.last().size() == 1 && spy.last().first().toBool();
    }

private slots:
    void randomizedSourceProjectionPreservesUneditedBytes() {
        QRandomGenerator random(0x51a9e7U);
        const QList<QByteArray> rawTokens = {QByteArray("a"), QByteArray(" "),
            QByteArray("\n"), QByteArray("\r\n"), QByteArray("\xc3\xa9"),
            QByteArray("\xf0\x9f\x98\x80"), QByteArray("[[x]]"), QByteArray("---")};
        const QStringList insertions = {QStringLiteral("x"), QStringLiteral("new\nline"),
            QStringLiteral("🚀"), QStringLiteral("é"), QStringLiteral("[[future]]")};
        for (int sequence = 0; sequence < 500; ++sequence) {
            QByteArray raw = sequence % 3 == 0 ? QByteArray("\xef\xbb\xbf", 3)
                                                : QByteArray();
            const int tokenCount = 4 + static_cast<int>(random.bounded(24U));
            for (int token = 0; token < tokenCount; ++token)
                raw.append(rawTokens.at(static_cast<int>(random.bounded(
                    static_cast<quint32>(rawTokens.size())))));
            const SourceProjection projection = projectEditorSource(raw);
            QVERIFY(projection.valid);
            QVector<int> boundaries;
            for (int index = 0; index < projection.rawBoundaries.size(); ++index)
                if (projection.rawBoundaries.at(index) >= 0) boundaries.append(index);
            QVERIFY(!boundaries.isEmpty());
            int first = static_cast<int>(random.bounded(static_cast<quint32>(boundaries.size())));
            int second = static_cast<int>(random.bounded(static_cast<quint32>(boundaries.size())));
            if (first > second) std::swap(first, second);
            const int startDisplay = boundaries.at(first);
            const int endDisplay = boundaries.at(second);
            const QString inserted = insertions.at(static_cast<int>(random.bounded(
                static_cast<quint32>(insertions.size()))));
            const QString requested = projection.text.left(startDisplay) + inserted
                + projection.text.mid(endDisplay);
            if (requested == projection.text) continue;
            QJsonObject operation;
            QString normalized;
            QVERIFY(buildEditorReplacement(raw, projection.text, requested,
                                            16 * 1024 * 1024,
                                            &operation, &normalized));
            QCOMPARE(normalized, requested);
            const qint64 startRaw = operation.value(QStringLiteral("startByte")).toInteger(-1);
            const qint64 endRaw = operation.value(QStringLiteral("endByte")).toInteger(-1);
            QVERIFY(startRaw >= 0 && endRaw >= startRaw && endRaw <= raw.size());
            const QByteArray replacement = operation.value(QStringLiteral("text"))
                .toString().toUtf8();
            const QByteArray edited = raw.left(startRaw) + replacement + raw.mid(endRaw);
            QCOMPARE(edited.left(startRaw), raw.left(startRaw));
            QCOMPARE(edited.mid(startRaw + replacement.size()), raw.mid(endRaw));
            const SourceProjection result = projectEditorSource(edited);
            QVERIFY(result.valid);
            QCOMPARE(result.text, requested);
        }
        QVERIFY(!projectEditorSource(QByteArray("a\0b", 3)).valid);
        QVERIFY(!projectEditorSource(QByteArray("\xc0\xaf", 2)).valid);
        QString unpaired;
        unpaired.append(QChar(0xd800));
        QVERIFY(!validEditorText(unpaired, 1024));
    }

    void allPinnedLocalesLoadWithEnglishFallback() {
        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        QCOMPARE(localization.availableLocales().size(), 64);
        QCOMPARE(localization.currentLocale(), QStringLiteral("en_US"));
        QCOMPARE(localization.text("synapse.knowledge.action.save"), QStringLiteral("Save"));
        for (const QString &locale : localization.availableLocales()) {
            QVERIFY2(localization.setLocale(locale), qPrintable(locale));
            QCOMPARE(localization.currentLocale(), locale);
            QCOMPARE(localization.text("synapse.knowledge.action.save"), QStringLiteral("Save"));
        }
        QVERIFY(localization.setLocale(QStringLiteral("unknown_LOCALE")));
        QCOMPARE(localization.currentLocale(), QStringLiteral("en_US"));
        QCOMPARE(localization.text("synapse.knowledge.window.title"),
                 QStringLiteral("Synapse Knowledge"));
    }

    void privateFullTextSearchUsesSeparateProviderContract() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray home("# Home\n\nPrivate needle alpha.\n");
        const QByteArray other("# Other\n\nPrivate needle beta.\n");
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), home));
        QVERIFY(writeFile(vault + QStringLiteral("/Other.md"), other));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 2);

        QSignalSpy searched(&session, &KnowledgeSession::searchFinished);
        session.searchVault(QStringLiteral("private need"));
        QTRY_COMPARE_WITH_TIMEOUT(searched.size(), 1, 10000);
        QVERIFY(searched.last().at(0).toBool());
        QCOMPARE(searched.last().at(1).toInt(), 2);
        QVERIFY(session.searchActive());
        QCOMPARE(session.searchResults()->rowCount(), 2);
        QCOMPARE(session.searchResults()->recordAt(0)->id, QStringLiteral("Home.md"));
        QCOMPARE(session.searchResults()->recordAt(1)->id, QStringLiteral("Other.md"));
        QVERIFY(session.searchResults()->recordAt(0)->snippet.contains(
            QStringLiteral("Private needle alpha")));
        auto *search = window.findChild<QLineEdit *>(QStringLiteral("vaultSearch"));
        auto *notes = window.findChild<QListView *>(QStringLiteral("noteList"));
        QVERIFY(search && notes);
        QCOMPARE(search->text(), QStringLiteral("private need"));
        QTRY_COMPARE_WITH_TIMEOUT(notes->model(),
                                  static_cast<QAbstractItemModel *>(
                                      session.searchResults()), 3000);

        session.clearSearch();
        QVERIFY(!session.searchActive());
        QCOMPARE(session.searchResults()->rowCount(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(notes->model() != session.searchResults(), 3000);
        QCOMPARE(search->text(), QString());

        search->setText(QStringLiteral("needle"));
        QTRY_COMPARE_WITH_TIMEOUT(searched.size(), 2, 10000);
        QVERIFY(searched.last().at(0).toBool());
        QCOMPARE(notes->model(), static_cast<QAbstractItemModel *>(
            session.searchResults()));
        QCOMPARE(readFile(vault + QStringLiteral("/Home.md")), home);
        QCOMPARE(readFile(vault + QStringLiteral("/Other.md")), other);
    }

    void hostileFullTextSearchContractsFailClosed() {
        const QString realKnowledge = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"),
                          QByteArray("# Home\nneedle one\n")));
        QVERIFY(writeFile(vault + QStringLiteral("/Other.md"),
                          QByteArray("# Other\nneedle two\n")));
        const QString wrapper = temporary.path() + QStringLiteral("/knowledge-wrapper");
        const QByteArray script = QByteArrayLiteral(
            "#!/bin/sh\n"
            "if [ \"${1-}\" != search ]; then exec \"$SK_SEARCH_REAL\" \"$@\"; fi\n"
            "\"$SK_SEARCH_REAL\" \"$@\" | python3 -c '\n"
            "import copy,json,os,sys\n"
            "j=json.load(sys.stdin); mode=os.environ.get(\"SK_SEARCH_MUTATION\",\"\")\n"
            "if mode==\"schema\": j[\"schema\"]=\"synapse.knowledge.search/v2\"\n"
            "elif mode==\"extra\": j[\"unexpected\"]=True\n"
            "elif mode==\"query\": j[\"query\"]=\"different\"\n"
            "elif mode==\"vault\": j[\"vaultSha256\"]=\"0\"*64\n"
            "elif mode==\"returned\": j[\"summary\"][\"returned\"]+=1\n"
            "elif mode==\"hash\" and j[\"results\"]: j[\"results\"][0][\"sourceSha256\"]=\"0\"*64\n"
            "elif mode==\"snippet\" and j[\"results\"]: j[\"results\"][0][\"snippet\"][\"text\"]+=\"x\"\n"
            "elif mode==\"range\" and j[\"results\"]: j[\"results\"][0][\"snippet\"][\"matchEndByte\"]+=999\n"
            "elif mode==\"rank\" and j[\"results\"]: j[\"results\"][0][\"rank\"]=2\n"
            "elif mode==\"duplicate\" and len(j[\"results\"])>1:\n"
            " j[\"results\"][1]=copy.deepcopy(j[\"results\"][0]); j[\"results\"][1][\"rank\"]=2\n"
            "json.dump(j,sys.stdout,separators=(\",\",\":\"))\n"
            "'\n");
        QVERIFY(writeFile(wrapper, script));
        QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());
        ScopedEnvironment realEnvironment("SK_SEARCH_REAL", realKnowledge.toUtf8());
        ScopedEnvironment mutationEnvironment("SK_SEARCH_MUTATION", QByteArray());

        KnowledgeSession session(wrapper, editor, doc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QSignalSpy searched(&session, &KnowledgeSession::searchFinished);
        const QList<QByteArray> mutations = {"schema", "extra", "query", "vault",
            "returned", "hash", "snippet", "range", "rank", "duplicate"};
        for (const QByteArray &mutation : mutations) {
            qputenv("SK_SEARCH_MUTATION", mutation);
            const int before = searched.size();
            session.searchVault(QStringLiteral("needle"));
            QTRY_COMPARE_WITH_TIMEOUT(searched.size(), before + 1, 10000);
            QVERIFY(!searched.last().at(0).toBool());
            QCOMPARE(session.searchResults()->rowCount(), 0);
        }
        qputenv("SK_SEARCH_MUTATION", QByteArray());
        const int before = searched.size();
        session.searchVault(QStringLiteral("needle"));
        QTRY_COMPARE_WITH_TIMEOUT(searched.size(), before + 1, 10000);
        QVERIFY(searched.last().at(0).toBool());
        QCOMPARE(session.searchResults()->rowCount(), 2);
        QCOMPARE(readFile(vault + QStringLiteral("/Home.md")),
                 QByteArray("# Home\nneedle one\n"));
    }

    void createNoteUsesEditorAuthorityAndRefreshesSearch() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/folder")));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(vault + QStringLiteral("/folder"),
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), QByteArray("# Home\n")));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy created(&session, &KnowledgeSession::noteCreated);
        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 1);
        QCOMPARE(session.currentNoteId(), QStringLiteral("Home.md"));
        QVERIFY(session.canCreate());
        auto *newAction = window.findChild<QAction *>(QStringLiteral("newNoteAction"));
        QVERIFY(newAction && newAction->isEnabled());

        QTimer::singleShot(0, []() {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QInputDialog *>(widget);
                if (dialog) {
                    dialog->setTextValue(QStringLiteral("Action note"));
                    dialog->accept();
                    return;
                }
            }
        });
        newAction->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(created.size(), 1, 10000);
        QVERIFY(created.last().at(0).toBool());
        QCOMPARE(created.last().at(1).toString(), QStringLiteral("Action note.md"));
        const QString actionPath = vault + QStringLiteral("/Action note.md");
        QCOMPARE(readFile(actionPath), QByteArray("# Action note\n\n"));
        const QFileDevice::Permissions forbiddenFile = QFileDevice::ExeOwner
            | QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
        const QFileDevice::Permissions actionPermissions =
            QFileInfo(actionPath).permissions();
        QVERIFY(actionPermissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(actionPermissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!(actionPermissions & forbiddenFile));
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                  QStringLiteral("Action note.md"), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.notes()->rowCount(), 2, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable(), 10000);
        QVERIFY(!session.dirty());
        QVERIFY(!session.conflicted());

        const QByteArray nested("# Nested 🚀\n\nLiteral [[future]].\n");
        const int beforeCreated = created.size();
        session.createNote(QStringLiteral("folder/Nested.md"),
                           QString::fromUtf8(nested));
        QTRY_COMPARE_WITH_TIMEOUT(created.size(), beforeCreated + 1, 10000);
        QVERIFY(created.last().at(0).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                  QStringLiteral("folder/Nested.md"), 15000);
        QCOMPARE(readFile(vault + QStringLiteral("/folder/Nested.md")), nested);
        const QFileDevice::Permissions nestedPermissions = QFileInfo(
            vault + QStringLiteral("/folder/Nested.md")).permissions();
        QVERIFY(nestedPermissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(nestedPermissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!(nestedPermissions & forbiddenFile));
        QTRY_COMPARE_WITH_TIMEOUT(session.notes()->rowCount(), 3, 15000);

        const int beforeConflict = created.size();
        session.createNote(QStringLiteral("folder/Nested.md"),
                           QStringLiteral("# Must not replace\n"));
        QTRY_COMPARE_WITH_TIMEOUT(created.size(), beforeConflict + 1, 10000);
        QVERIFY(!created.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.create-conflict"));
        QCOMPARE(readFile(vault + QStringLiteral("/folder/Nested.md")), nested);

        const QStringList invalidIds = {QStringLiteral("../Escape.md"),
            QStringLiteral(".hidden.md"), QStringLiteral(".obsidian/Hidden.md")};
        for (const QString &invalidId : invalidIds) {
            const int beforeInvalid = created.size();
            session.createNote(invalidId, QStringLiteral("# Escape\n"));
            QCOMPARE(created.size(), beforeInvalid + 1);
            QVERIFY(!created.last().at(0).toBool());
        }
        QVERIFY(!QFileInfo::exists(temporary.path() + QStringLiteral("/Escape.md")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/.hidden.md")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/.obsidian/Hidden.md")));

        QSignalSpy searched(&session, &KnowledgeSession::searchFinished);
        session.searchVault(QStringLiteral("Nested future"));
        QTRY_COMPARE_WITH_TIMEOUT(searched.size(), 1, 10000);
        QVERIFY(searched.last().at(0).toBool());
        QCOMPARE(searched.last().at(1).toInt(), 1);
        QCOMPARE(session.searchResults()->rowCount(), 1);
        QCOMPARE(session.searchResults()->recordAt(0)->id,
                 QStringLiteral("folder/Nested.md"));
        QCOMPARE(readFile(actionPath), QByteArray("# Action note\n\n"));
        QCOMPARE(readFile(vault + QStringLiteral("/folder/Nested.md")), nested);
    }

    void attachmentImportUsesEditorAuthorityWithoutEditingMarkdown() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        const QString assets = vault + QStringLiteral("/assets");
        QVERIFY(QDir().mkpath(assets));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(assets, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray home("# Home\n\nMarkdown must remain byte-identical.\n");
        const QByteArray attachment("\x00\xff\x89PNG\r\nopaque\x00binary", 21);
        const QString homePath = vault + QStringLiteral("/Home.md");
        const QString sourcePath = temporary.path() + QStringLiteral("/diagram.bin");
        const QString destinationId = QStringLiteral("assets/diagram.bin");
        const QString destinationPath = vault + QLatin1Char('/') + destinationId;
        QVERIFY(writeFile(homePath, home));
        QVERIFY(writeFile(sourcePath, attachment));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy imported(&session, &KnowledgeSession::attachmentImported);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QVERIFY(session.canImportAttachment());
        auto *action = window.findChild<QAction *>(
            QStringLiteral("importAttachmentAction"));
        QVERIFY(action && action->isEnabled());

        QTimer::singleShot(0, [sourcePath, destinationId]() {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QFileDialog *>(widget);
                if (!dialog) continue;
                dialog->selectFile(sourcePath);
                QTimer::singleShot(0, [destinationId]() {
                    for (QWidget *candidate : QApplication::topLevelWidgets()) {
                        auto *input = qobject_cast<QInputDialog *>(candidate);
                        if (!input) continue;
                        input->setTextValue(destinationId);
                        QTimer::singleShot(0, []() {
                            for (QWidget *policyCandidate
                                 : QApplication::topLevelWidgets()) {
                                auto *policy = qobject_cast<QInputDialog *>(
                                    policyCandidate);
                                if (!policy) continue;
                                auto *combo = policy->findChild<QComboBox *>();
                                if (!combo) continue;
                                combo->setCurrentIndex(0);
                                policy->accept();
                                return;
                            }
                        });
                        input->accept();
                        return;
                    }
                });
                static_cast<QDialog *>(dialog)->accept();
                return;
            }
        });
        action->trigger();
        QVERIFY(writeFile(sourcePath, QByteArray("changed after private snapshot\n")));
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), 1, 10000);
        QVERIFY(imported.last().at(0).toBool());
        QCOMPARE(imported.last().at(1).toString(), destinationId);
        QVERIFY(!imported.last().at(2).toBool());
        QCOMPARE(readFile(destinationPath), attachment);
        QVERIFY(writeFile(sourcePath, attachment));
        QCOMPARE(readFile(homePath), home);
        QCOMPARE(session.currentNoteId(), QStringLiteral("Home.md"));
        QCOMPARE(session.notes()->rowCount(), 1);
        struct stat before;
        QVERIFY(::stat(destinationPath.toUtf8().constData(), &before) == 0);
        QCOMPARE(before.st_mode & 0777, static_cast<mode_t>(0600));
        QCOMPARE(before.st_nlink, static_cast<nlink_t>(1));

        session.importAttachment(sourcePath, destinationId, false);
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), 2, 10000);
        QVERIFY(!imported.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(), QStringLiteral(
            "synapse.knowledge.status.attachment-conflict"));
        struct stat afterConflict;
        QVERIFY(::stat(destinationPath.toUtf8().constData(), &afterConflict) == 0);
        QCOMPARE(afterConflict.st_ino, before.st_ino);
        QCOMPARE(readFile(destinationPath), attachment);

        session.importAttachment(sourcePath, destinationId, true);
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), 3, 10000);
        QVERIFY(imported.last().at(0).toBool());
        QVERIFY(imported.last().at(2).toBool());
        struct stat afterDeduplication;
        QVERIFY(::stat(destinationPath.toUtf8().constData(),
                       &afterDeduplication) == 0);
        QCOMPARE(afterDeduplication.st_ino, before.st_ino);

        const QStringList invalidIds = {QStringLiteral("../Escape.bin"),
            QStringLiteral(".hidden.bin"),
            QStringLiteral(".obsidian/Hidden.bin"),
            QStringLiteral("assets/Note.md")};
        for (const QString &invalidId : invalidIds) {
            const int count = imported.size();
            session.importAttachment(sourcePath, invalidId, false);
            QCOMPARE(imported.size(), count + 1);
            QVERIFY(!imported.last().at(0).toBool());
        }
        QVERIFY(!QFileInfo::exists(temporary.path() + QStringLiteral("/Escape.bin")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/.hidden.bin")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/.obsidian/Hidden.bin")));
        QVERIFY(!QFileInfo::exists(assets + QStringLiteral("/Note.md")));
        QCOMPARE(readFile(homePath), home);
        QCOMPARE(readFile(destinationPath), attachment);
    }

    void hostileAttachmentReceiptsFailClosedWithoutWriteRetry() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString realEditor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        const QString assets = vault + QStringLiteral("/assets");
        QVERIFY(QDir().mkpath(assets));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(assets, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray home("# Home\n");
        const QByteArray source("hostile receipt attachment\x00bytes", 32);
        const QString homePath = vault + QStringLiteral("/Home.md");
        const QString sourcePath = temporary.path() + QStringLiteral("/source.bin");
        QVERIFY(writeFile(homePath, home));
        QVERIFY(writeFile(sourcePath, source));

        const QString countPath = temporary.path() + QStringLiteral("/write-count");
        const QString capturePath = temporary.path() + QStringLiteral("/source-capture");
        const QString wrapper = temporary.path() + QStringLiteral("/editor-wrapper");
        const QByteArray script = QByteArrayLiteral(
            "#!/bin/sh\n"
            "if [ \"${1-}\" != import-attachment ]; then exec \"$SK_ATTACHMENT_REAL\" \"$@\"; fi\n"
            "printf '%s\\n' \"${5-}\" >\"$SK_ATTACHMENT_CAPTURE\"\n"
            "write=0\n"
            "for argument in \"$@\"; do [ \"$argument\" = --write ] && write=1; done\n"
            "[ \"$write\" -eq 1 ] && printf '%s\\n' write >>\"$SK_ATTACHMENT_COUNT\"\n"
            "if [ \"$write\" -eq 1 ] && [ \"${SK_ATTACHMENT_MUTATION-}\" = nowrite ]; then\n"
            " printf '%s\\n' '{\"schema\":\"synapse.editor.attachment-import/v2\"}'; exit 0\n"
            "fi\n"
            "packet=$(mktemp)\n"
            "\"$SK_ATTACHMENT_REAL\" \"$@\" >\"$packet\"\n"
            "command_status=$?\n"
            "if [ \"$command_status\" -ne 0 ]; then rm -f \"$packet\"; exit \"$command_status\"; fi\n"
            "if [ \"$write\" -eq 0 ]; then cat \"$packet\"; rm -f \"$packet\"; exit 0; fi\n"
            "if [ \"${SK_ATTACHMENT_MUTATION-}\" = exit1 ]; then rm -f \"$packet\"; exit 1; fi\n"
            "python3 - \"$packet\" <<'PY'\n"
            "import json,os,sys\n"
            "j=json.load(open(sys.argv[1])); mode=os.environ.get('SK_ATTACHMENT_MUTATION','')\n"
            "if mode=='schema': j['schema']='synapse.editor.attachment-import/v2'\n"
            "elif mode=='extra': j['extra']=True\n"
            "elif mode=='id': j['attachmentId']='other.bin'\n"
            "elif mode=='hash': j['sourceSha256']='0'*64\n"
            "elif mode=='bytes': j['sourceBytes']+=1\n"
            "elif mode=='mode': j['mode']=420\n"
            "elif mode=='collision': j['collision']='deduplicate'\n"
            "elif mode=='imported': j['imported']=False\n"
            "elif mode=='deduplicated': j['deduplicated']=True\n"
            "json.dump(j,sys.stdout,separators=(',',':'))\n"
            "PY\n"
            "status=$?; rm -f \"$packet\"; exit $status\n");
        QVERIFY(writeFile(wrapper, script));
        QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());
        ScopedEnvironment realEnvironment("SK_ATTACHMENT_REAL", realEditor.toUtf8());
        ScopedEnvironment countEnvironment("SK_ATTACHMENT_COUNT", countPath.toUtf8());
        ScopedEnvironment captureEnvironment("SK_ATTACHMENT_CAPTURE",
                                              capturePath.toUtf8());
        ScopedEnvironment mutationEnvironment("SK_ATTACHMENT_MUTATION", QByteArray());

        KnowledgeSession session(knowledge, wrapper, doc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy imported(&session, &KnowledgeSession::attachmentImported);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());

        const QList<QByteArray> mutations = {"schema", "extra", "id", "hash",
            "bytes", "mode", "collision", "imported", "deduplicated", "exit1"};
        for (int index = 0; index < mutations.size(); ++index) {
            qputenv("SK_ATTACHMENT_MUTATION", mutations.at(index));
            const QString id = QStringLiteral("assets/Hostile-%1.bin").arg(index);
            const int before = imported.size();
            session.importAttachment(sourcePath, id, false);
            QTRY_COMPARE_WITH_TIMEOUT(imported.size(), before + 1, 10000);
            QVERIFY(!imported.last().at(0).toBool());
            QVERIFY(imported.last().at(2).toBool());
            QCOMPARE(readFile(vault + QLatin1Char('/') + id), source);
            QCOMPARE(session.statusMessageId(), QStringLiteral(
                "synapse.knowledge.status.attachment-reconciled"));
            QCOMPARE(readFile(countPath).count('\n'), index + 1);
            const QString copiedSource = QString::fromUtf8(
                readFile(capturePath)).trimmed();
            QVERIFY(!copiedSource.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(copiedSource), 5000);
            QVERIFY(session.canImportAttachment());
        }

        qputenv("SK_ATTACHMENT_MUTATION", QByteArray("nowrite"));
        const int beforeNoWrite = imported.size();
        session.importAttachment(sourcePath,
                                 QStringLiteral("assets/Not-written.bin"), false);
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), beforeNoWrite + 1, 10000);
        QVERIFY(!imported.last().at(0).toBool());
        QVERIFY(!imported.last().at(2).toBool());
        QVERIFY(!QFileInfo::exists(assets + QStringLiteral("/Not-written.bin")));
        QCOMPARE(session.statusMessageId(), QStringLiteral(
            "synapse.knowledge.status.attachment-uncertain"));
        QCOMPARE(readFile(countPath).count('\n'), mutations.size() + 1);

        qputenv("SK_ATTACHMENT_MUTATION", QByteArray());
        QVERIFY(writeFile(assets + QStringLiteral("/Occupied.bin"),
                          QByteArray("occupied\n")));
        const int beforeConflict = imported.size();
        session.importAttachment(sourcePath,
                                 QStringLiteral("assets/Occupied.bin"), false);
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), beforeConflict + 1, 10000);
        QVERIFY(!imported.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(), QStringLiteral(
            "synapse.knowledge.status.attachment-conflict"));
        QCOMPARE(readFile(assets + QStringLiteral("/Occupied.bin")),
                 QByteArray("occupied\n"));
        QCOMPARE(readFile(countPath).count('\n'), mutations.size() + 1);
        QCOMPARE(readFile(homePath), home);
    }

    void renameAndBacklinksUsesDocAndEditorTransactions() {
        const QString knowledge = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/folder")));
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/docs")));
        QVERIFY(QDir().mkpath(cache));
        for (const QString &directory : {vault, cache,
                 vault + QStringLiteral("/folder"),
                 vault + QStringLiteral("/docs")}) {
            QVERIFY(QFile::setPermissions(directory, QFileDevice::ReadOwner
                | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        }
        const QByteArray home("# Home\n\n## Part\n\nAuthoritative bytes.\n");
        const QByteArray reference(
            "# Reference\n\n[[Home]] [[Home#Part|Label]] ![[Home]]\n");
        const QByteArray nested(
            "# Nested\n\n[Home](../Home.md#Part \"Keep title\")\n");
        const QString homePath = vault + QStringLiteral("/Home.md");
        const QString referencePath = vault + QStringLiteral("/Reference.md");
        const QString nestedPath = vault + QStringLiteral("/docs/Reference.md");
        const QString destinationId = QStringLiteral("folder/New Home.md");
        const QString destinationPath = vault + QLatin1Char('/') + destinationId;
        QVERIFY(writeFile(homePath, home));
        QVERIFY(writeFile(referencePath, reference));
        QVERIFY(writeFile(nestedPath, nested));
        struct stat before;
        QVERIFY(::stat(homePath.toUtf8().constData(), &before) == 0);
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy renamed(&session, &KnowledgeSession::noteRenamed);
        QSignalSpy rewritten(&session, &KnowledgeSession::backlinksRewritten);
        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QTRY_COMPARE_WITH_TIMEOUT(session.backlinks()->rowCount(), 4, 15000);
        QVERIFY(session.canRenameWithBacklinks());
        auto *action = window.findChild<QAction *>(
            QStringLiteral("renameBacklinksAction"));
        QVERIFY(action && action->isEnabled());

        QTimer::singleShot(0, [destinationId]() {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QInputDialog *>(widget);
                if (!dialog) continue;
                dialog->setTextValue(destinationId);
                dialog->accept();
                return;
            }
        });
        action->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), 1, 30000);
        QVERIFY(renamed.last().at(0).toBool());
        QCOMPARE(renamed.last().at(1).toString(), QStringLiteral("Home.md"));
        QCOMPARE(renamed.last().at(2).toString(), destinationId);
        QTRY_COMPARE_WITH_TIMEOUT(rewritten.size(), 1, 30000);
        QVERIFY(rewritten.last().at(0).toBool());
        QCOMPARE(rewritten.last().at(1).toInt(), 2);
        QCOMPARE(rewritten.last().at(2).toInt(), 4);
        QVERIFY(!QFileInfo::exists(homePath));
        QCOMPARE(readFile(destinationPath), home);
        QCOMPARE(readFile(referencePath), QByteArray(
            "# Reference\n\n[[folder/New Home]] "
            "[[folder/New Home#Part|Label]] ![[folder/New Home]]\n"));
        QCOMPARE(readFile(nestedPath), QByteArray(
            "# Nested\n\n[Home](<../folder/New Home.md#Part> \"Keep title\")\n"));
        struct stat after;
        QVERIFY(::stat(destinationPath.toUtf8().constData(), &after) == 0);
        QCOMPARE(after.st_dev, before.st_dev);
        QCOMPARE(after.st_ino, before.st_ino);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(), destinationId, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.backlinks()->rowCount(), 4, 15000);
        QVERIFY(!session.dirty());
        QVERIFY(!session.conflicted());
        QVERIFY(session.canRenameWithBacklinks());
        QDirIterator iterator(vault, QStringList() << QStringLiteral(
            ".synapse-editor-*.tmp"), QDir::Files | QDir::Hidden,
            QDirIterator::Subdirectories);
        QVERIFY(!iterator.hasNext());
    }

    void backlinkRewriteConflictsAndReceiptsFailClosedWithoutRetry() {
        const QString knowledge = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString realEditor = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable(
            "SYNAPSE_KNOWLEDGE_TEST_CHART");
        const QList<QByteArray> modes = {"conflict", "malformed"};
        for (const QByteArray &mode : modes) {
            QTemporaryDir temporary;
            QVERIFY(temporary.isValid());
            const QString vault = temporary.path() + QStringLiteral("/vault");
            const QString cache = temporary.path() + QStringLiteral("/cache");
            QVERIFY(QDir().mkpath(vault + QStringLiteral("/folder")));
            QVERIFY(QDir().mkpath(cache));
            for (const QString &directory : {vault, cache,
                     vault + QStringLiteral("/folder")}) {
                QVERIFY(QFile::setPermissions(directory, QFileDevice::ReadOwner
                    | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
            }
            const QByteArray home("# Home\n");
            const QByteArray first("# First\n\n[[Home]]\n");
            const QByteArray second("# Second\n\n[[Home]]\n");
            const QString firstPath = vault + QStringLiteral("/A.md");
            const QString secondPath = vault + QStringLiteral("/B.md");
            QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), home));
            QVERIFY(writeFile(firstPath, first));
            QVERIFY(writeFile(secondPath, second));
            const QString countPath = temporary.path()
                + QStringLiteral("/write-count");
            const QString wrapper = temporary.path()
                + QStringLiteral("/editor-wrapper");
            const QByteArray script = QByteArrayLiteral(
                "#!/bin/sh\n"
                "if [ \"${1-}\" != rewrite-backlinks ]; then exec \"$SK_BACKLINK_REAL\" \"$@\"; fi\n"
                "write=0\n"
                "for argument in \"$@\"; do [ \"$argument\" = --write ] && write=1; done\n"
                "if [ \"$write\" -eq 0 ]; then exec \"$SK_BACKLINK_REAL\" \"$@\"; fi\n"
                "printf '%s\\n' write >>\"$SK_BACKLINK_COUNT\"\n"
                "if [ \"$SK_BACKLINK_MODE\" = conflict ]; then\n"
                " printf '%s\\n' external >>\"$SK_BACKLINK_CONFLICT_FILE\"\n"
                " exec \"$SK_BACKLINK_REAL\" \"$@\"\n"
                "fi\n"
                "packet=$(mktemp); \"$SK_BACKLINK_REAL\" \"$@\" >\"$packet\"\n"
                "status=$?\n"
                "if [ \"$status\" -ne 0 ]; then rm -f \"$packet\"; exit \"$status\"; fi\n"
                "python3 - \"$packet\" <<'PY'\n"
                "import json,sys\n"
                "j=json.load(open(sys.argv[1])); j['schema']='synapse.editor.backlink-rewrite/v2'\n"
                "json.dump(j,sys.stdout,separators=(',',':'))\n"
                "PY\n"
                "status=$?; rm -f \"$packet\"; exit $status\n");
            QVERIFY(writeFile(wrapper, script));
            QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner
                | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
            ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC",
                                             doc.toUtf8());
            ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                                cache.toUtf8());
            ScopedEnvironment realEnvironment("SK_BACKLINK_REAL",
                                               realEditor.toUtf8());
            ScopedEnvironment countEnvironment("SK_BACKLINK_COUNT",
                                                countPath.toUtf8());
            ScopedEnvironment conflictEnvironment("SK_BACKLINK_CONFLICT_FILE",
                                                   secondPath.toUtf8());
            ScopedEnvironment modeEnvironment("SK_BACKLINK_MODE", mode);

            KnowledgeSession session(knowledge, wrapper, doc, chart);
            QSignalSpy initial(&session,
                               &KnowledgeSession::initialLoadFinished);
            QSignalSpy renamed(&session, &KnowledgeSession::noteRenamed);
            QSignalSpy rewritten(&session,
                                 &KnowledgeSession::backlinksRewritten);
            session.openVault(vault, QStringLiteral("Home.md"));
            QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
            QVERIFY(initial.first().first().toBool());
            QTRY_COMPARE_WITH_TIMEOUT(session.backlinks()->rowCount(), 2,
                                      15000);
            session.renameNoteAndBacklinks(
                QStringLiteral("folder/New Home.md"));
            QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), 1, 30000);
            QVERIFY(renamed.last().at(0).toBool());
            QTRY_COMPARE_WITH_TIMEOUT(rewritten.size(), 1, 30000);
            QVERIFY(!rewritten.last().at(0).toBool());
            QCOMPARE(readFile(countPath).count('\n'), 1);
            QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/Home.md")));
            QCOMPARE(readFile(vault + QStringLiteral("/folder/New Home.md")),
                     home);
            if (mode == QByteArray("conflict")) {
                QCOMPARE(readFile(firstPath), first);
                QCOMPARE(readFile(secondPath),
                         second + QByteArray("external\n"));
            } else {
                QCOMPARE(readFile(firstPath),
                         QByteArray("# First\n\n[[folder/New Home]]\n"));
                QCOMPARE(readFile(secondPath),
                         QByteArray("# Second\n\n[[folder/New Home]]\n"));
            }
            QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                      QStringLiteral("folder/New Home.md"),
                                      15000);
            QDirIterator iterator(vault, QStringList() << QStringLiteral(
                ".synapse-editor-*.tmp"), QDir::Files | QDir::Hidden,
                QDirIterator::Subdirectories);
            QVERIFY(!iterator.hasNext());
        }
    }

    void renameNoteUsesEditorAuthorityWithoutRewritingBacklinks() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault + QStringLiteral("/folder")));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(vault + QStringLiteral("/folder"),
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray home("# Home\n\nPrivate rename needle.\n");
        const QByteArray reference("# Reference\n\nThe unchanged link is [[Home]].\n");
        const QString sourcePath = vault + QStringLiteral("/Home.md");
        const QString referencePath = vault + QStringLiteral("/Reference.md");
        const QString destinationId = QStringLiteral("folder/Renamed home.md");
        const QString destinationPath = vault + QLatin1Char('/') + destinationId;
        QVERIFY(writeFile(sourcePath, home));
        QVERIFY(writeFile(referencePath, reference));
        struct stat before;
        QVERIFY(::stat(sourcePath.toUtf8().constData(), &before) == 0);
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy renamed(&session, &KnowledgeSession::noteRenamed);
        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QVERIFY(session.canRename());
        auto *renameAction = window.findChild<QAction *>(
            QStringLiteral("renameNoteAction"));
        QVERIFY(renameAction && renameAction->isEnabled());
        QCOMPARE(renameAction->shortcut(), QKeySequence(Qt::Key_F2));

        QTimer::singleShot(0, [destinationId]() {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QInputDialog *>(widget);
                if (dialog) {
                    dialog->setTextValue(destinationId);
                    dialog->accept();
                    return;
                }
            }
        });
        renameAction->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), 1, 10000);
        QVERIFY(renamed.last().at(0).toBool());
        QCOMPARE(renamed.last().at(1).toString(), QStringLiteral("Home.md"));
        QCOMPARE(renamed.last().at(2).toString(), destinationId);
        QVERIFY(!QFileInfo::exists(sourcePath));
        QCOMPARE(readFile(destinationPath), home);
        QCOMPARE(readFile(referencePath), reference);
        struct stat after;
        QVERIFY(::stat(destinationPath.toUtf8().constData(), &after) == 0);
        QCOMPARE(after.st_dev, before.st_dev);
        QCOMPARE(after.st_ino, before.st_ino);
        QCOMPARE(after.st_mode & 07777, before.st_mode & 07777);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(), destinationId, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(session.notes()->rowCount(), 2, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable(), 10000);
        QVERIFY(!session.dirty());
        QVERIFY(!session.conflicted());
        QVERIFY(session.canRename());

        const int beforeConflict = renamed.size();
        session.renameNote(QStringLiteral("Reference.md"));
        QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), beforeConflict + 1, 10000);
        QVERIFY(!renamed.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.rename-conflict"));
        QCOMPARE(readFile(destinationPath), home);
        QCOMPARE(readFile(referencePath), reference);
        QVERIFY(!QFileInfo::exists(sourcePath));

        const int beforeInvalid = renamed.size();
        session.renameNote(QStringLiteral(".obsidian/Hidden.md"));
        QCOMPARE(renamed.size(), beforeInvalid + 1);
        QVERIFY(!renamed.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.rename-invalid"));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/.obsidian/Hidden.md")));

        QSignalSpy searched(&session, &KnowledgeSession::searchFinished);
        session.searchVault(QStringLiteral("private rename"));
        QTRY_COMPARE_WITH_TIMEOUT(searched.size(), 1, 10000);
        QVERIFY(searched.last().at(0).toBool());
        QCOMPARE(searched.last().at(1).toInt(), 1);
        QCOMPARE(session.searchResults()->rowCount(), 1);
        QCOMPARE(session.searchResults()->recordAt(0)->id, destinationId);
        QCOMPARE(readFile(referencePath), reference);
    }

    void hostileRenameReceiptsFailClosedWithoutRetry() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString realEditor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), QByteArray("# Home\n")));
        QVERIFY(writeFile(vault + QStringLiteral("/Existing.md"),
                          QByteArray("# Existing\n")));
        const QList<QByteArray> mutations = {"schema", "extra", "source",
            "destination", "hash", "bytes", "renamed", "exit1"};
        for (int index = 0; index < mutations.size(); ++index)
            QVERIFY(writeFile(vault + QStringLiteral("/Source-%1.md").arg(index),
                              QStringLiteral("# Source %1\n").arg(index).toUtf8()));
        QVERIFY(writeFile(vault + QStringLiteral("/No write.md"),
                          QByteArray("# No write\n")));

        const QString countPath = temporary.path() + QStringLiteral("/rename-count");
        const QString wrapper = temporary.path() + QStringLiteral("/editor-wrapper");
        const QByteArray script = QByteArrayLiteral(
            "#!/bin/sh\n"
            "if [ \"${1-}\" != rename ]; then exec \"$SK_RENAME_REAL\" \"$@\"; fi\n"
            "printf '%s\\n' rename >>\"$SK_RENAME_COUNT\"\n"
            "if [ \"${SK_RENAME_MUTATION-}\" = nowrite ]; then\n"
            " printf '%s\\n' '{\"schema\":\"synapse.editor.rename/v2\"}'; exit 0\n"
            "fi\n"
            "packet=$(mktemp); \"$SK_RENAME_REAL\" \"$@\" >\"$packet\"\n"
            "command_status=$?\n"
            "if [ \"$command_status\" -ne 0 ]; then rm -f \"$packet\"; exit \"$command_status\"; fi\n"
            "if [ \"${SK_RENAME_MUTATION-}\" = exit1 ]; then rm -f \"$packet\"; exit 1; fi\n"
            "python3 - \"$packet\" <<'PY'\n"
            "import json,os,sys\n"
            "j=json.load(open(sys.argv[1])); mode=os.environ.get('SK_RENAME_MUTATION','')\n"
            "if mode=='schema': j['schema']='synapse.editor.rename/v2'\n"
            "elif mode=='extra': j['extra']=True\n"
            "elif mode=='source': j['sourceNoteId']='Other.md'\n"
            "elif mode=='destination': j['destinationNoteId']='Other.md'\n"
            "elif mode=='hash': j['sourceSha256']='0'*64\n"
            "elif mode=='bytes': j['sourceBytes']+=1\n"
            "elif mode=='renamed': j['renamed']=False\n"
            "json.dump(j,sys.stdout,separators=(',',':'))\n"
            "PY\n"
            "status=$?; rm -f \"$packet\"; exit $status\n");
        QVERIFY(writeFile(wrapper, script));
        QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());
        ScopedEnvironment realEnvironment("SK_RENAME_REAL", realEditor.toUtf8());
        ScopedEnvironment countEnvironment("SK_RENAME_COUNT", countPath.toUtf8());
        ScopedEnvironment mutationEnvironment("SK_RENAME_MUTATION", QByteArray());

        KnowledgeSession session(knowledge, wrapper, doc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy renamed(&session, &KnowledgeSession::noteRenamed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());

        for (int index = 0; index < mutations.size(); ++index) {
            const QString sourceId = QStringLiteral("Source-%1.md").arg(index);
            const QString destinationId = QStringLiteral("Renamed-%1.md").arg(index);
            QVERIFY(session.openNote(sourceId));
            QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(), sourceId, 10000);
            const QByteArray expected = readFile(vault + QLatin1Char('/') + sourceId);
            qputenv("SK_RENAME_MUTATION", mutations.at(index));
            const int before = renamed.size();
            session.renameNote(destinationId);
            QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), before + 1, 10000);
            QVERIFY(!renamed.last().at(0).toBool());
            QTRY_VERIFY_WITH_TIMEOUT(
                QFileInfo::exists(vault + QLatin1Char('/') + destinationId), 10000);
            QVERIFY(!QFileInfo::exists(vault + QLatin1Char('/') + sourceId));
            QCOMPARE(readFile(vault + QLatin1Char('/') + destinationId), expected);
            QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(), destinationId, 15000);
            QTRY_VERIFY_WITH_TIMEOUT(session.canRename(), 15000);
            QCOMPARE(readFile(countPath).count('\n'), index + 1);
        }

        qputenv("SK_RENAME_MUTATION", QByteArray("nowrite"));
        QVERIFY(session.openNote(QStringLiteral("No write.md")));
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                  QStringLiteral("No write.md"), 10000);
        const int beforeNoWrite = renamed.size();
        session.renameNote(QStringLiteral("Not moved.md"));
        QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), beforeNoWrite + 1, 10000);
        QVERIFY(!renamed.last().at(0).toBool());
        QVERIFY(QFileInfo::exists(vault + QStringLiteral("/No write.md")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/Not moved.md")));
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                  QStringLiteral("No write.md"), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(session.canRename(), 15000);
        QCOMPARE(readFile(countPath).count('\n'), mutations.size() + 1);

        qputenv("SK_RENAME_MUTATION", QByteArray());
        QVERIFY(session.openNote(QStringLiteral("Home.md")));
        QTRY_COMPARE_WITH_TIMEOUT(session.currentNoteId(),
                                  QStringLiteral("Home.md"), 10000);
        const int beforeConflict = renamed.size();
        session.renameNote(QStringLiteral("Existing.md"));
        QTRY_COMPARE_WITH_TIMEOUT(renamed.size(), beforeConflict + 1, 10000);
        QVERIFY(!renamed.last().at(0).toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.rename-conflict"));
        QVERIFY(QFileInfo::exists(vault + QStringLiteral("/Home.md")));
        QCOMPARE(readFile(vault + QStringLiteral("/Existing.md")),
                 QByteArray("# Existing\n"));
        QCOMPARE(readFile(countPath).count('\n'), mutations.size() + 2);
    }

    void hostileCreateReceiptsFailClosedWithoutRetry() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString realEditor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), QByteArray("# Home\n")));
        const QString captured = temporary.path() + QStringLiteral("/captured-create-path");
        const QString wrapper = temporary.path() + QStringLiteral("/editor-wrapper");
        const QByteArray script = QByteArrayLiteral(
            "#!/bin/sh\n"
            "if [ \"${1-}\" != create ]; then exec \"$SK_CREATE_REAL\" \"$@\"; fi\n"
            "printf '%s\\n' \"${5-}\" >\"$SK_CREATE_CAPTURE\"\n"
            "if [ \"${SK_CREATE_MUTATION-}\" = nowrite ]; then\n"
            " printf '%s\\n' '{\"schema\":\"synapse.editor.create/v2\"}'; exit 0\n"
            "fi\n"
            "packet=$(mktemp); \"$SK_CREATE_REAL\" \"$@\" >\"$packet\" || exit $?\n"
            "if [ \"${SK_CREATE_MUTATION-}\" = exit1 ]; then rm -f \"$packet\"; exit 1; fi\n"
            "python3 - \"$packet\" <<'PY'\n"
            "import json,os,sys\n"
            "j=json.load(open(sys.argv[1])); mode=os.environ.get('SK_CREATE_MUTATION','')\n"
            "if mode=='schema': j['schema']='synapse.editor.create/v2'\n"
            "elif mode=='extra': j['extra']=True\n"
            "elif mode=='id': j['noteId']='Other.md'\n"
            "elif mode=='hash': j['sourceSha256']='0'*64\n"
            "elif mode=='bytes': j['sourceBytes']+=1\n"
            "elif mode=='mode': j['mode']=420\n"
            "elif mode=='created': j['created']=False\n"
            "json.dump(j,sys.stdout,separators=(',',':'))\n"
            "PY\n"
            "status=$?; rm -f \"$packet\"; exit $status\n");
        QVERIFY(writeFile(wrapper, script));
        QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME",
                                           cache.toUtf8());
        ScopedEnvironment realEnvironment("SK_CREATE_REAL", realEditor.toUtf8());
        ScopedEnvironment captureEnvironment("SK_CREATE_CAPTURE", captured.toUtf8());
        ScopedEnvironment mutationEnvironment("SK_CREATE_MUTATION", QByteArray());

        KnowledgeSession session(knowledge, wrapper, doc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy created(&session, &KnowledgeSession::noteCreated);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());

        const QList<QByteArray> mutations = {"schema", "extra", "id", "hash",
            "bytes", "mode", "created", "exit1"};
        for (int index = 0; index < mutations.size(); ++index) {
            qputenv("SK_CREATE_MUTATION", mutations.at(index));
            const QString id = QStringLiteral("Hostile-%1.md").arg(index);
            const QByteArray content = QStringLiteral("# Hostile %1\n").arg(index).toUtf8();
            const int before = created.size();
            session.createNote(id, QString::fromUtf8(content));
            QTRY_COMPARE_WITH_TIMEOUT(created.size(), before + 1, 10000);
            QVERIFY(!created.last().at(0).toBool());
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(vault + QLatin1Char('/') + id),
                                     10000);
            QCOMPARE(readFile(vault + QLatin1Char('/') + id), content);
            const QString contentPath = QString::fromUtf8(readFile(captured)).trimmed();
            QVERIFY(!contentPath.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(contentPath), 5000);
            QTRY_VERIFY_WITH_TIMEOUT(session.canCreate(), 15000);
        }
        qputenv("SK_CREATE_MUTATION", QByteArray("nowrite"));
        const int before = created.size();
        session.createNote(QStringLiteral("Not written.md"),
                           QStringLiteral("# Not written\n"));
        QTRY_COMPARE_WITH_TIMEOUT(created.size(), before + 1, 10000);
        QVERIFY(!created.last().at(0).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(session.canCreate(), 15000);
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/Not written.md")));
        QCOMPARE(readFile(vault + QStringLiteral("/Home.md")), QByteArray("# Home\n"));
    }

    void docPreviewRendersEditorApprovedUnsavedSource() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original(
            "---\ntitle: Preview Metadata\naliases: [Preview]\n---\n"
            "# **Preview** *Home*\n\n"
            "Literal <script>alert(1)</script> remains **bold** text with "
            "[Guide](Guide.md) and [[Architecture|System]].\n\n"
            "- First `item`\n\n```c\nint value = 7;\n```\n");
        QVERIFY(writeFile(source, original));

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editor, doc, chart);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy previewChanged(&session, &KnowledgeSession::previewChanged);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable(), 10000);
        QVERIFY(!previewChanged.isEmpty());
        QCOMPARE(session.preview().sourceSha256, sha256(original));
        auto *preview = window.findChild<QTextBrowser *>(QStringLiteral("documentPreview"));
        QVERIFY(preview);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains(
            QStringLiteral("Preview Home")), 3000);
        QVERIFY(preview->toPlainText().contains(
            QStringLiteral("Literal <script>alert(1)</script> remains bold text")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("int value = 7;")));
        QVERIFY(!preview->toPlainText().contains(QStringLiteral("aliases:")));
        QVERIFY(!preview->toPlainText().contains(QStringLiteral("**Preview**")));
        QVERIFY(session.preview().frontmatterPresent);
        QCOMPARE(session.preview().frontmatterTitle,
                 QStringLiteral("Preview Metadata"));
        QCOMPARE(session.preview().blocks.first().runs.first().kind,
                 QStringLiteral("strong"));
        QTextCursor bold = preview->document()->find(QStringLiteral("bold"));
        QTextCursor italic = preview->document()->find(QStringLiteral("Home"));
        QTextCursor code = preview->document()->find(QStringLiteral("item"));
        QTextCursor link = preview->document()->find(QStringLiteral("Guide"));
        QVERIFY(!bold.isNull() && bold.charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(!italic.isNull() && italic.charFormat().fontItalic());
        QVERIFY(!code.isNull() && code.charFormat().fontFixedPitch());
        QVERIFY(!link.isNull() && link.charFormat().fontUnderline());
        QVERIFY(!link.charFormat().isAnchor());
        QVERIFY(link.charFormat().toolTip().isEmpty());
        QCOMPARE(readFile(source), original);

        const QString changed = QStringLiteral(
            "# Editor-approved preview\n\nUnsaved 🚀 content.\n");
        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        previewChanged.clear();
        session.stageDisplayText(changed);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        QVERIFY(!session.canOpenGraph());
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable()
            && session.preview().sourceSha256 == sha256(changed.toUtf8()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains(
            QStringLiteral("Editor-approved preview")), 3000);

        operation.clear();
        previewChanged.clear();
        session.stageDisplayText(QString());
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable()
            && session.preview().sourceSha256 == sha256(QByteArray()), 10000);
        QVERIFY(session.preview().blocks.isEmpty());
        QVERIFY(preview->toPlainText().isEmpty());
        QCOMPARE(readFile(source), original);
    }

    void incompatibleDocPreviewFailsClosedWithoutWriting() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString realDoc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));
        const QString fakeDoc = temporary.path() + QStringLiteral("/fake-doc");
        const QString capturedPreview = temporary.path() + QStringLiteral("/preview-path");
        const QByteArray script =
            "#!/bin/sh\n"
            "if [ \"$1\" = present ]; then\n"
            "  printf '%s\\n' \"$2\" >\"$SYNAPSE_PREVIEW_PATH\"\n"
            "  printf '%s\\n' '{\"schema\":\"synapse.doc.presentation/v2\"}'\n"
            "else\n"
            "  exec \"$SYNAPSE_TEST_REAL_DOC\" \"$@\"\n"
            "fi\n";
        QVERIFY(writeFile(fakeDoc, script));
        QVERIFY(QFile::setPermissions(fakeDoc, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment realDocEnvironment("SYNAPSE_TEST_REAL_DOC", realDoc.toUtf8());
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", fakeDoc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        ScopedEnvironment previewPathEnvironment("SYNAPSE_PREVIEW_PATH",
                                                  capturedPreview.toUtf8());

        KnowledgeSession session(knowledge, editor, fakeDoc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy previewChanged(&session, &KnowledgeSession::previewChanged);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(!initial.first().first().toBool());
        QTRY_COMPARE_WITH_TIMEOUT(session.statusMessageId(),
            QStringLiteral("synapse.knowledge.status.preview-error"), 10000);
        QVERIFY(!previewChanged.isEmpty());
        QVERIFY(!session.previewAvailable());
        QCOMPARE(session.currentNoteId(), QStringLiteral("Home.md"));
        const QString previewPath = QString::fromUtf8(readFile(capturedPreview)).trimmed();
        QVERIFY(!previewPath.isEmpty());
        QVERIFY(!QFileInfo::exists(previewPath));
        QCOMPARE(readFile(source), original);
    }

    void hostileDocPreviewPacketsFailClosed() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString realDoc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));
        const QString packetPath = temporary.path() + QStringLiteral("/packet.json");
        const QString fakeDoc = temporary.path() + QStringLiteral("/packet-doc");
        QVERIFY(writeFile(fakeDoc, QByteArray(
            "#!/bin/sh\n"
            "if [ \"$1\" = present ] && [ -f \"$SYNAPSE_DOC_PACKET\" ]; then\n"
            "  exec /usr/bin/cat \"$SYNAPSE_DOC_PACKET\"\n"
            "else\n"
            "  exec \"$SYNAPSE_TEST_REAL_DOC\" \"$@\"\n"
            "fi\n")));
        QVERIFY(QFile::setPermissions(fakeDoc, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment realDocEnvironment("SYNAPSE_TEST_REAL_DOC", realDoc.toUtf8());
        ScopedEnvironment packetEnvironment("SYNAPSE_DOC_PACKET", packetPath.toUtf8());
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", fakeDoc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());

        KnowledgeSession session(knowledge, editor, fakeDoc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QVERIFY(session.previewAvailable());

        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        QSignalSpy previewChanged(&session, &KnowledgeSession::previewChanged);
        for (int round = 0; round < 75; ++round) {
            const QByteArray raw = QStringLiteral("# Round %1 🚀\n").arg(round).toUtf8();
            const QString text = QStringLiteral("Round %1 🚀").arg(round);
            const int textEnd = raw.size() - 1;
            QJsonObject run{{QStringLiteral("kind"), QStringLiteral("text")},
                {QStringLiteral("text"), text},
                {QStringLiteral("target"), QString()},
                {QStringLiteral("heading"), QString()},
                {QStringLiteral("block"), QString()},
                {QStringLiteral("external"), false},
                {QStringLiteral("startByte"), 2},
                {QStringLiteral("endByte"), textEnd},
                {QStringLiteral("textStartByte"), 2},
                {QStringLiteral("textEndByte"), textEnd}};
            QJsonObject block{{QStringLiteral("kind"), QStringLiteral("heading")},
                {QStringLiteral("level"), 1},
                {QStringLiteral("generated"), false},
                {QStringLiteral("text"), text},
                {QStringLiteral("target"), QString()},
                {QStringLiteral("info"), QString()},
                {QStringLiteral("startByte"), 0},
                {QStringLiteral("endByte"), raw.size()},
                {QStringLiteral("textStartByte"), 2},
                {QStringLiteral("textEndByte"), textEnd},
                {QStringLiteral("runs"), QJsonArray{run}}};
            QJsonObject frontmatter{{QStringLiteral("present"), false},
                {QStringLiteral("startByte"), 0},
                {QStringLiteral("endByte"), 0},
                {QStringLiteral("title"), QString()}};
            QJsonObject packet{{QStringLiteral("schema"),
                                QStringLiteral("synapse.doc.presentation/v1")},
                {QStringLiteral("format"), QStringLiteral("markdown")},
                {QStringLiteral("title"), QStringLiteral("Round")},
                {QStringLiteral("sourceSha256"), sha256(raw)},
                {QStringLiteral("sourceBytes"), raw.size()},
                {QStringLiteral("frontmatter"), frontmatter},
                {QStringLiteral("warnings"), 0},
                {QStringLiteral("blocks"), QJsonArray{block}}};
            switch (round % 15) {
            case 0:
                packet.insert(QStringLiteral("schema"),
                              QStringLiteral("synapse.doc.presentation/v2"));
                break;
            case 1:
                packet.insert(QStringLiteral("unexpected"), true);
                break;
            case 2:
                packet.insert(QStringLiteral("sourceSha256"), QString(64, QLatin1Char('0')));
                break;
            case 3:
                block.insert(QStringLiteral("kind"), QStringLiteral("executable-html"));
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 4:
                block.insert(QStringLiteral("level"), 0);
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 5:
                block.insert(QStringLiteral("unexpected"), QStringLiteral("value"));
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 6:
                run.insert(QStringLiteral("kind"), QStringLiteral("raw-html"));
                block.insert(QStringLiteral("runs"), QJsonArray{run});
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 7:
                run.insert(QStringLiteral("unexpected"), true);
                block.insert(QStringLiteral("runs"), QJsonArray{run});
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 8:
                run.insert(QStringLiteral("text"), QStringLiteral("stale"));
                block.insert(QStringLiteral("runs"), QJsonArray{run});
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 9:
                run.insert(QStringLiteral("textEndByte"), textEnd - 1);
                block.insert(QStringLiteral("runs"), QJsonArray{run});
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 10:
                block.insert(QStringLiteral("generated"), true);
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 11:
                frontmatter.insert(QStringLiteral("present"), true);
                frontmatter.insert(QStringLiteral("endByte"), 1);
                packet.insert(QStringLiteral("frontmatter"), frontmatter);
                break;
            case 12:
                run.insert(QStringLiteral("external"), true);
                block.insert(QStringLiteral("runs"), QJsonArray{run});
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 13:
                block.insert(QStringLiteral("text"), QStringLiteral("mismatch"));
                packet.insert(QStringLiteral("blocks"), QJsonArray{block});
                break;
            case 14:
                packet.insert(QStringLiteral("blocks"), QJsonArray());
                break;
            }
            QVERIFY(writeFile(packetPath,
                QJsonDocument(packet).toJson(QJsonDocument::Compact) + '\n'));
            operation.clear();
            previewChanged.clear();
            session.stageDisplayText(QString::fromUtf8(raw));
            QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 10000);
            QVERIFY(lastSuccess(operation));
            QTRY_VERIFY_WITH_TIMEOUT(!previewChanged.isEmpty(), 10000);
            QVERIFY(!session.previewAvailable());
            QCOMPARE(session.statusMessageId(),
                     QStringLiteral("synapse.knowledge.status.preview-error"));
        }
        QCOMPARE(readFile(source), original);
    }

    void hostileChartReceiptsFailClosedAndRemoveGraphInput() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));
        const QString packetPath = temporary.path() + QStringLiteral("/chart-packet.json");
        const QString graphPathReceipt = temporary.path() + QStringLiteral("/graph-input-path");
        QVERIFY(writeFile(packetPath, QByteArray("{}\n")));
        const QString fakeChart = temporary.path() + QStringLiteral("/packet-chart");
        QVERIFY(writeFile(fakeChart, QByteArray(
            "#!/bin/sh\n"
            "printf '%s\\n' \"$2\" >\"$SYNAPSE_GRAPH_INPUT_PATH\"\n"
            "exec /usr/bin/cat \"$SYNAPSE_CHART_PACKET\"\n")));
        QVERIFY(QFile::setPermissions(fakeChart, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        ScopedEnvironment packetEnvironment("SYNAPSE_CHART_PACKET", packetPath.toUtf8());
        ScopedEnvironment graphPathEnvironment("SYNAPSE_GRAPH_INPUT_PATH",
                                                graphPathReceipt.toUtf8());

        KnowledgeSession session(knowledge, editor, doc, fakeChart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QTRY_VERIFY_WITH_TIMEOUT(session.canOpenGraph(), 5000);
        QSignalSpy graphOpened(&session, &KnowledgeSession::graphOpened);
        for (int round = 0; round < 35; ++round) {
            QJsonObject packet{{QStringLiteral("schema"),
                                QStringLiteral("synapse.chart.view/v1")},
                {QStringLiteral("kind"), QStringLiteral("knowledge-graph")},
                {QStringLiteral("view"), QStringLiteral("global")},
                {QStringLiteral("bytes"), 1},
                {QStringLiteral("sha256"), QString(64, QLatin1Char('0'))},
                {QStringLiteral("opened"), true}};
            switch (round % 7) {
            case 0:
                packet.insert(QStringLiteral("schema"),
                              QStringLiteral("synapse.chart.view/v2"));
                break;
            case 1:
                packet.insert(QStringLiteral("unexpected"), true);
                break;
            case 2:
                packet.insert(QStringLiteral("kind"), QStringLiteral("c4"));
                break;
            case 3:
                packet.insert(QStringLiteral("view"), QStringLiteral("local"));
                break;
            case 4:
                packet.insert(QStringLiteral("bytes"), 0);
                break;
            case 5:
                packet.insert(QStringLiteral("sha256"), QStringLiteral("bad"));
                break;
            case 6:
                packet.insert(QStringLiteral("opened"), false);
                break;
            }
            QVERIFY(writeFile(packetPath,
                QJsonDocument(packet).toJson(QJsonDocument::Compact) + '\n'));
            graphOpened.clear();
            QVERIFY(session.canOpenGraph());
            session.openGraph();
            QTRY_COMPARE_WITH_TIMEOUT(graphOpened.size(), 1, 15000);
            QVERIFY(!graphOpened.first().first().toBool());
            QCOMPARE(session.statusMessageId(),
                     QStringLiteral("synapse.knowledge.status.graph-error"));
            const QString graphPath = QString::fromUtf8(
                readFile(graphPathReceipt)).trimmed();
            QVERIFY(!graphPath.isEmpty());
            QVERIFY(!QFileInfo::exists(graphPath));
        }
        QCOMPARE(readFile(source), original);
    }

    void boundedLocalGraphOpensThroughRealSynapseChart() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        const QString chart = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        const QString runtime = temporary.path() + QStringLiteral("/runtime");
        const QString commands = temporary.path() + QStringLiteral("/bin");
        for (const QString &directory : {vault, cache, runtime, commands}) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(QFile::setPermissions(directory, QFileDevice::ReadOwner
                | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        }
        const QString home = vault + QStringLiteral("/Home.md");
        const QString other = vault + QStringLiteral("/Other.md");
        const QByteArray homeBytes("# Home\n\n[[Other]]\n");
        const QByteArray otherBytes("# Other\n\n[[Home]]\n");
        QVERIFY(writeFile(home, homeBytes));
        QVERIFY(writeFile(other, otherBytes));
        const QString openedReceipt = temporary.path() + QStringLiteral("/opened-path");
        const QString opener = commands + QStringLiteral("/xdg-open");
        QVERIFY(writeFile(opener, QByteArray(
            "#!/bin/sh\nprintf '%s\\n' \"$1\" >\"$SYNAPSE_GRAPH_OPENED\"\n")));
        QVERIFY(QFile::setPermissions(opener, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        ScopedEnvironment runtimeEnvironment("XDG_RUNTIME_DIR", runtime.toUtf8());
        ScopedEnvironment pathEnvironment("PATH", commands.toUtf8());
        ScopedEnvironment openedEnvironment("SYNAPSE_GRAPH_OPENED",
                                             openedReceipt.toUtf8());

        KnowledgeSession session(knowledge, editor, doc, chart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy graphOpened(&session, &KnowledgeSession::graphOpened);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QTRY_VERIFY_WITH_TIMEOUT(session.canOpenGraph(), 5000);
        session.openGraph();
        QTRY_COMPARE_WITH_TIMEOUT(graphOpened.size(), 1, 30000);
        QVERIFY(graphOpened.first().first().toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.graph-opened"));
        const QString artifact = QString::fromUtf8(readFile(openedReceipt)).trimmed();
        QVERIFY(artifact.startsWith(runtime + QStringLiteral("/synapse-chart/")));
        const QFileInfo artifactInfo(artifact);
        QVERIFY(artifactInfo.isFile());
        QVERIFY(!artifactInfo.isSymLink());
        QVERIFY(!(artifactInfo.permissions() & (QFileDevice::WriteGroup
                                                | QFileDevice::WriteOther)));
        const QByteArray html = readFile(artifact);
        QVERIFY(html.startsWith("<!doctype html>"));
        QVERIFY(!html.contains("src=\"http"));
        QVERIFY(!html.contains("href=\"http"));
        QVERIFY(!html.contains("fetch("));
        QVERIFY(!html.contains("XMLHttpRequest"));
        QVERIFY(!html.contains("WebSocket"));
        QVERIFY(!html.contains(vault.toUtf8()));
        QCOMPARE(readFile(home), homeBytes);
        QCOMPARE(readFile(other), otherBytes);
    }

    void incompatibleChartReceiptFailsClosed() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));
        const QString fakeChart = temporary.path() + QStringLiteral("/fake-chart");
        const QString capturedGraph = temporary.path() + QStringLiteral("/graph-path");
        QVERIFY(writeFile(fakeChart, QByteArray(
            "#!/bin/sh\nprintf '%s\\n' \"$2\" >\"$SYNAPSE_GRAPH_PATH\"\n"
            "printf '%s\\n' '{\"schema\":\"synapse.chart.view/v2\"}'\n")));
        QVERIFY(QFile::setPermissions(fakeChart, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        ScopedEnvironment docEnvironment("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        ScopedEnvironment cacheEnvironment("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        ScopedEnvironment graphPathEnvironment("SYNAPSE_GRAPH_PATH",
                                                capturedGraph.toUtf8());

        KnowledgeSession session(knowledge, editor, doc, fakeChart);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy graphOpened(&session, &KnowledgeSession::graphOpened);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QTRY_VERIFY_WITH_TIMEOUT(session.canOpenGraph(), 5000);
        session.openGraph();
        QTRY_COMPARE_WITH_TIMEOUT(graphOpened.size(), 1, 15000);
        QVERIFY(!graphOpened.first().first().toBool());
        QCOMPARE(session.statusMessageId(),
                 QStringLiteral("synapse.knowledge.status.graph-error"));
        const QString graphPath = QString::fromUtf8(readFile(capturedGraph)).trimmed();
        QVERIFY(!graphPath.isEmpty());
        QVERIFY(!QFileInfo::exists(graphPath));
        QCOMPARE(readFile(source), original);
    }

    void immediateWidgetSaveFlushesPendingText() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editorProvider = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        QVERIFY(writeFile(source, QByteArray("# Home\n")));

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editorProvider, doc,
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART"));
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        auto *editor = window.findChild<QPlainTextEdit *>(QStringLiteral("sourceEditor"));
        auto *save = window.findChild<QAction *>(QStringLiteral("saveAction"));
        auto *create = window.findChild<QAction *>(QStringLiteral("newNoteAction"));
        QVERIFY(editor);
        QVERIFY(save);
        QVERIFY(create && create->isEnabled());
        editor->setPlainText(QStringLiteral("# Saved immediately\n"));
        QVERIFY(save->isEnabled());
        QVERIFY(!create->isEnabled());
        save->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(readFile(source), QByteArray("# Saved immediately\n"), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);
        QVERIFY(!session.dirty());
        QVERIFY(!session.conflicted());
        QVERIFY(create->isEnabled());
    }

    void losslessEditUndoRedoSaveAndConflict() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QVERIFY2(QFileInfo(knowledge).isExecutable(), "Knowledge test provider unavailable");
        QVERIFY2(QFileInfo(editor).isExecutable(), "Editor test provider unavailable");
        QVERIFY2(QFileInfo(doc).isExecutable(), "Doc test provider unavailable");

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        qputenv("HOME", temporary.path().toUtf8());

        const QString home = vault + QStringLiteral("/Home.md");
        const QString other = vault + QStringLiteral("/Other.md");
        const QString crlf = vault + QStringLiteral("/CRLF.md");
        const QString hostile = vault + QStringLiteral("/semi;touch OWNED.md");
        QVERIFY(writeFile(home, QByteArray("# Knowledge Home\n\n[[Other]]\n")));
        QVERIFY(writeFile(other, QByteArray("# Other\n\n[[Home]]\n")));
        const QByteArray crlfOriginal(
            "\xef\xbb\xbf# CRLF\r\nLine \xf0\x9f\x98\x80\r\n");
        QVERIFY(writeFile(crlf, crlfOriginal));
        QVERIFY(writeFile(hostile, QByteArray("# Hostile name\n")));

        KnowledgeSession session(knowledge, editor, doc,
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART"));
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 15000);
        QVERIFY(initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 4);
        QCOMPARE(session.currentNoteId(), QStringLiteral("Home.md"));
        QCOMPARE(session.displayText(), QStringLiteral("# Knowledge Home\n\n[[Other]]\n"));
        QVERIFY(!session.dirty());

        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        QString edited = session.displayText();
        edited.replace(QStringLiteral("Knowledge Home"), QStringLiteral("Knowledge Hub"));
        session.stageDisplayText(edited);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        QVERIFY(session.canUndo());
        QCOMPARE(readFile(home), QByteArray("# Knowledge Home\n\n[[Other]]\n"));

        operation.clear();
        session.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(!session.dirty());
        QVERIFY(session.canRedo());
        QCOMPARE(session.displayText(), QStringLiteral("# Knowledge Home\n\n[[Other]]\n"));

        operation.clear();
        session.redo();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        QCOMPARE(session.displayText(), edited);

        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(readFile(home), edited.toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QCOMPARE(refreshed.last().at(0).toInt(), 1);
        QCOMPARE(refreshed.last().at(1).toInt(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);
        QVERIFY(!session.dirty());

        operation.clear();
        QVERIFY(session.openNote(QStringLiteral("CRLF.md")));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(session.displayText(), QStringLiteral("# CRLF\nLine 😀\n"));
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable()
            && session.preview().sourceSha256 == sha256(crlfOriginal), 10000);
        QString crlfEdited = session.displayText();
        crlfEdited.replace(QStringLiteral("Line 😀"), QStringLiteral("Changed 🚀"));
        operation.clear();
        session.stageDisplayText(crlfEdited);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        const QByteArray crlfChanged(
            "\xef\xbb\xbf# CRLF\r\nChanged \xf0\x9f\x9a\x80\r\n");
        QCOMPARE(readFile(crlf), crlfChanged);
        QTRY_VERIFY_WITH_TIMEOUT(session.previewAvailable()
            && session.preview().sourceSha256 == sha256(crlfChanged), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);

        operation.clear();
        QString pending = session.displayText();
        pending.replace(QStringLiteral("Changed"), QStringLiteral("Pending"));
        session.stageDisplayText(pending);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        const QByteArray external("# External\r\nAuthority\r\n");
        QVERIFY(writeFile(crlf, external));
        QTRY_VERIFY_WITH_TIMEOUT(session.conflicted(), 6000);
        QVERIFY(!session.canOpenGraph());
        session.save();
        QTest::qWait(150);
        QCOMPARE(readFile(crlf), external);

        operation.clear();
        session.reload();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(session.displayText(), QStringLiteral("# External\nAuthority\n"));
        QVERIFY(!session.conflicted());
        QVERIFY(!session.dirty());

        operation.clear();
        QVERIFY(session.openNote(QStringLiteral("semi;touch OWNED.md")));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(!QFileInfo::exists(temporary.path() + QStringLiteral("/OWNED")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/OWNED")));
    }

    void incompatibleKnowledgeSchemaFailsClosed() {
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), QByteArray("# Home\n")));
        const QString fake = temporary.path() + QStringLiteral("/fake-knowledge");
        QVERIFY(writeFile(fake, QByteArray(
            "#!/bin/sh\nprintf '%s\\n' '{\"schema\":\"synapse.knowledge.notes/v2\"}'\n")));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));
        KnowledgeSession session(fake, editor,
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC"),
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART"));
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault);
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 5000);
        QVERIFY(!initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 0);
        QVERIFY(!session.canCreate());
        QCOMPARE(readFile(vault + QStringLiteral("/Home.md")), QByteArray("# Home\n"));
    }

    void malformedPostWriteReceiptForcesConflict() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        qputenv("SYNAPSE_TEST_REAL_EDITOR", editor.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        QVERIFY(writeFile(source, QByteArray("# Home\n")));

        const QString fake = temporary.path() + QStringLiteral("/post-write-editor");
        const QByteArray script =
            "#!/bin/sh\n"
            "write=0\n"
            "for argument in \"$@\"; do [ \"$argument\" = --write ] && write=1; done\n"
            "if [ \"$1\" = apply ] && [ $write = 1 ]; then\n"
            "  \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\" >/dev/null || exit $?\n"
            "  printf '%s\\n' '{\"schema\":\"synapse.editor.result/v2\"}'\n"
            "else\n"
            "  exec \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\"\n"
            "fi\n";
        QVERIFY(writeFile(fake, script));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));

        KnowledgeSession session(knowledge, fake, doc,
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART"));
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        session.stageDisplayText(QStringLiteral("# Changed\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 5000);
        QVERIFY(lastSuccess(operation));
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 10000);
        QVERIFY(!lastSuccess(operation));
        QVERIFY(session.conflicted());
        QCOMPARE(readFile(source), QByteArray("# Changed\n"));
        QVERIFY(!session.canSave());
    }

    void incompatibleEditorResultCannotWrite() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));

        const QString fake = temporary.path() + QStringLiteral("/fake-editor");
        QByteArray script = "#!/bin/sh\nif [ \"$1\" = apply ]; then\n"
            " printf '%s\\n' '{\"schema\":\"synapse.editor.result/v2\"}'\n"
            "else\n exec \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\"\nfi\n";
        QVERIFY(writeFile(fake, script));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_TEST_REAL_EDITOR", editor.toUtf8());

        KnowledgeSession session(knowledge, fake, doc,
            qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_CHART"));
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        session.stageDisplayText(QStringLiteral("# Changed\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 5000);
        QVERIFY(!lastSuccess(operation));
        QCOMPARE(readFile(source), original);
        QVERIFY(!session.dirty());
    }
};

QTEST_MAIN(GuiSessionTest)
#include "test_gui_session.moc"
