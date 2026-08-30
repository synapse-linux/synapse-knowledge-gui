// SPDX-License-Identifier: MIT
#ifndef SYNAPSE_KNOWLEDGE_GUI_SESSION_H
#define SYNAPSE_KNOWLEDGE_GUI_SESSION_H

#include "doc_preview.h"
#include "models.h"

#include <QByteArray>
#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QTemporaryDir>

#include <functional>
#include <memory>

class BacklinkRewriteState;
class QJsonObject;

class KnowledgeSession final : public QObject {
    Q_OBJECT

public:
    explicit KnowledgeSession(QString knowledgeProvider, QString editorProvider,
                              QString docProvider, QString chartProvider,
                              QObject *parent = nullptr);

    NoteModel *notes();
    SearchResultModel *searchResults();
    BacklinkModel *backlinks();
    QString vaultPath() const;
    QString currentNoteId() const;
    QString currentTitle() const;
    QString currentStatus() const;
    QString displayText() const;
    QString statusMessageId() const;
    QString statusArgument() const;
    bool busy() const;
    bool dirty() const;
    bool conflicted() const;
    bool canUndo() const;
    bool canRedo() const;
    bool canSave() const;
    bool canCreate() const;
    bool canRename() const;
    bool canRenameWithBacklinks() const;
    bool canImportAttachment() const;
    bool canOpenGraph() const;
    bool previewAvailable() const;
    const DocumentPreview &preview() const;
    QString searchQuery() const;
    bool searchActive() const;

    void openVault(const QString &path, const QString &initialNote = QString());
    bool openNote(const QString &id, bool discardChanges = false);
    bool openNoteRow(int row, bool discardChanges = false);
    void stageDisplayText(const QString &text);
    void undo();
    void redo();
    void save();
    void createNote(const QString &id, const QString &initialText);
    void renameNote(const QString &destinationId);
    void renameNoteAndBacklinks(const QString &destinationId);
    void importAttachment(const QString &sourcePath,
                          const QString &destinationId,
                          bool deduplicate = false);
    void reload();
    void refreshNotes();
    void searchVault(const QString &query);
    void clearSearch();
    void openGraph();

signals:
    void notesChanged();
    void searchResultsChanged();
    void documentChanged(const QString &text);
    void stateChanged();
    void statusChanged();
    void initialLoadFinished(bool success);
    void operationFinished(bool success);
    void indexRefreshed(int refreshedNotes, int reusedNotes);
    void previewChanged();
    void graphOpened(bool success);
    void searchFinished(bool success, int matches);
    void noteCreated(bool success, const QString &id);
    void noteRenamed(bool success, const QString &sourceId,
                     const QString &destinationId);
    void backlinksRewritten(bool success, int files, int replacements);
    void attachmentImported(bool success, const QString &destinationId,
                            bool deduplicated);

private:
    enum class PlanAction { Replace, Undo, Redo, Save };

    using JsonCallback = std::function<void(int, const QJsonObject &, const QString &)>;

    void runJson(const QString &program, const QStringList &arguments,
                 int outputLimit, int timeoutMs, JsonCallback callback,
                 bool affectsBusy = true);
    void loadNotes(const QString &preferredNote, bool initial,
                   const QString &fallbackNote = QString());
    bool parseNotes(const QJsonObject &object, QVector<NoteModel::Record> *records,
                    QString *vaultSha256) const;
    void runPendingSearch();
    bool parseSearch(const QJsonObject &object, const QString &expectedQuery,
                     int expectedLimit, QVector<SearchResultModel::Record> *records,
                     int *matches) const;
    void loadDocument(const QString &id, bool initial = false);
    bool parseDocument(const QJsonObject &object, QByteArray *raw,
                       QString *sha256) const;
    void loadBacklinks();
    bool parseBacklinks(const QJsonObject &object,
                        QVector<BacklinkModel::Record> *records) const;
    void requestPreview();
    void runPendingPreview();
    bool parsePreview(const QJsonObject &object, const QByteArray &expectedRaw,
                      const QString &expectedSha, DocumentPreview *preview) const;
    bool parseGraph(const QJsonObject &object, const QString &scope,
                    int depth) const;
    bool parseChartView(const QJsonObject &object) const;
    bool writeDerivedFile(const QString &name, const QByteArray &content,
                          QString *pathOut) const;
    bool appendReplaceForDisplay(const QString &text);
    void appendHistoryOperation(PlanAction action);
    void runPlan(PlanAction action);
    bool writePlanFile(QString *pathOut);
    bool parseResult(const QJsonObject &object, bool expectWrite,
                     QByteArray *rawOut, QString *shaOut,
                     bool *changedOut, bool *wroteOut,
                     int *undoDepthOut, int *redoDepthOut) const;
    bool writeCreateContent(const QByteArray &content, QString *pathOut);
    bool parseCreate(const QJsonObject &object, const QString &expectedId,
                     const QByteArray &expectedContent) const;
    bool parseRename(const QJsonObject &object, const QString &sourceId,
                     const QString &destinationId) const;
    void beginRename(const QString &destinationId,
                     const std::shared_ptr<BacklinkRewriteState> &rewrite);
    void prepareNextBacklinkFile(
        const std::shared_ptr<BacklinkRewriteState> &rewrite);
    bool writeDocRewritePlan(
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        QString *pathOut) const;
    bool parseDocRewrite(const QJsonObject &object,
                         const std::shared_ptr<BacklinkRewriteState> &rewrite);
    bool writeBacklinkTransactionPlan(
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        QString *pathOut) const;
    void runBacklinkTransactionPreview(
        const std::shared_ptr<BacklinkRewriteState> &rewrite);
    bool parseBacklinkRewrite(
        const QJsonObject &object,
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        bool expectWrite) const;
    static QString backlinkTarget(const QString &kind,
                                  const QString &sourceId,
                                  const QString &destinationId);
    bool prepareAttachmentSource(const QString &sourcePath, quint64 revision,
                                 QString *temporaryPath, QString *sha256,
                                 qint64 *sourceBytes) const;
    bool parseAttachment(const QJsonObject &object,
                         const QString &destinationId,
                         const QString &sourceSha256, qint64 sourceBytes,
                         const QString &collision, bool writeResult,
                         bool *imported, bool *deduplicated) const;
    void reconcileAttachment(quint64 revision, const QString &temporaryPath,
                             const QString &destinationId,
                             const QString &sourceSha256, qint64 sourceBytes);
    void refreshIndexAfterMutation(const QString &retainedNote,
                                   const QString &fallbackNote = QString());
    void startWatcher();
    bool parseWatch(const QJsonObject &object, bool *changed) const;
    void setConflict();
    void setBusy(bool value);
    void setStatus(const QString &messageId, const QString &argument = QString());
    QString sourcePath(const QString &id) const;
    static bool validRelativeId(const QString &id);
    static bool validAttachmentId(const QString &id);
    static bool validSha256(const QString &value);
    static bool exactKeys(const QJsonObject &object, const QStringList &keys);

    QString knowledgeProvider_;
    QString editorProvider_;
    QString docProvider_;
    QString chartProvider_;
    QString vaultPath_;
    QString vaultSha256_;
    NoteModel notes_;
    SearchResultModel searchResults_;
    BacklinkModel backlinks_;
    QString currentNoteId_;
    QString currentTitle_;
    QString currentStatus_;
    QByteArray baseRaw_;
    QByteArray currentRaw_;
    QString baseSha256_;
    QString currentSha256_;
    QString displayText_;
    QJsonArray operations_;
    int undoDepth_ = 0;
    int redoDepth_ = 0;
    bool busy_ = false;
    bool dirty_ = false;
    bool conflicted_ = false;
    bool initialSignalled_ = false;
    QString statusMessageId_;
    QString statusArgument_;
    QString pendingPreferredNote_;
    quint64 loadRevision_ = 0;
    quint64 watchRevision_ = 0;
    DocumentPreview preview_;
    bool previewAvailable_ = false;
    bool previewRunning_ = false;
    bool previewPending_ = false;
    bool initialAwaitingPreview_ = false;
    bool planDirectorySafe_ = false;
    bool derivedDirectorySafe_ = false;
    quint64 previewRevision_ = 0;
    quint64 graphRevision_ = 0;
    quint64 searchRevision_ = 0;
    quint64 createRevision_ = 0;
    quint64 renameRevision_ = 0;
    quint64 attachmentRevision_ = 0;
    std::shared_ptr<BacklinkRewriteState> backlinkRewrite_;
    QString searchQuery_;
    bool searchRunning_ = false;
    bool searchPending_ = false;
    QTemporaryDir planDirectory_;
    QTemporaryDir derivedDirectory_;
};

#endif
