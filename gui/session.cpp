// SPDX-License-Identifier: MIT
#include "session.h"

#include "json_command.h"
#include "source_projection.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

struct BacklinkRewriteFileState {
    QString sourceId;
    QString effectiveId;
    QString baseSha256;
    qint64 baseBytes = 0;
    QByteArray raw;
    QVector<BacklinkModel::Record> links;
    QJsonArray editorOperations;
    QString resultSha256;
    qint64 resultBytes = 0;
};

class BacklinkRewriteState final {
public:
    quint64 revision = 0;
    QString sourceId;
    QString destinationId;
    QVector<BacklinkRewriteFileState> files;
    int currentFile = 0;
    int replacements = 0;
    qint64 aggregateBaseBytes = 0;
    qint64 aggregateResultBytes = 0;
    QString transactionPlanPath;
    QString transactionPlanSha256;
};

namespace {

constexpr int kMaximumNotes = 32768;
constexpr int kMaximumReferences = 65536;
constexpr int kMaximumPathBytes = 4096;
constexpr int kMaximumTitleBytes = 512;
constexpr int kMaximumValueBytes = 4096;
constexpr int kMaximumSourceBytes = 16 * 1024 * 1024;
constexpr qint64 kMaximumAttachmentBytes = 64LL * 1024LL * 1024LL;
constexpr int kMaximumPlanBytes = 8 * 1024 * 1024;
constexpr int kMaximumOperations = 4096;
constexpr int kMaximumJsonOutput = 70 * 1024 * 1024;
constexpr int kMaximumPreviewBlocks = 32768;
constexpr int kMaximumPreviewRuns = 262144;
constexpr int kMaximumPreviewTextBytes = 256 * 1024;
constexpr int kMaximumGraphBytes = 32 * 1024 * 1024;
constexpr int kMaximumSearchQueryBytes = 256;
constexpr int kMaximumSearchResults = 50;
constexpr int kMaximumSearchSnippetBytes = 320;
constexpr int kMaximumSearchOutput = 2 * 1024 * 1024;
constexpr int kMaximumBacklinkFiles = 1024;
constexpr int kMaximumBacklinkReplacements = 4096;
constexpr qint64 kMaximumBacklinkBytes = 64LL * 1024LL * 1024LL;

bool boundedString(const QJsonObject &object, const QString &key, int maximumBytes,
                   QString *value) {
    const QJsonValue candidate = object.value(key);
    if (!candidate.isString()) return false;
    const QString text = candidate.toString();
    if (text.size() > maximumBytes || text.contains(QChar::Null)
        || text.toUtf8().size() > maximumBytes) return false;
    *value = text;
    return true;
}

bool boundedBoolean(const QJsonObject &object, const QString &key,
                    bool *value) {
    const QJsonValue candidate = object.value(key);
    if (!candidate.isBool()) return false;
    *value = candidate.toBool();
    return true;
}

bool boundedInteger(const QJsonObject &object, const QString &key,
                    qint64 minimum, qint64 maximum, qint64 *value) {
    const QJsonValue candidate = object.value(key);
    if (!candidate.isDouble()) return false;
    const double number = candidate.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number
        || number < static_cast<double>(minimum)
        || number > static_cast<double>(maximum)) return false;
    *value = static_cast<qint64>(number);
    return true;
}

bool utf8Boundary(const QByteArray &bytes, qint64 offset) {
    return offset >= 0 && offset <= bytes.size()
        && (offset == bytes.size()
            || (static_cast<unsigned char>(bytes.at(static_cast<int>(offset)))
                & 0xc0U) != 0x80U);
}

bool stringArray(const QJsonValue &value, int maximumCount, int maximumBytes,
                 QStringList *output) {
    if (!value.isArray()) return false;
    const QJsonArray array = value.toArray();
    if (array.size() > maximumCount) return false;
    QStringList result;
    result.reserve(array.size());
    for (const QJsonValue &item : array) {
        if (!item.isString()) return false;
        const QString text = item.toString();
        if (text.size() > maximumBytes || text.contains(QChar::Null)
            || text.toUtf8().size() > maximumBytes) return false;
        result.append(text);
    }
    *output = std::move(result);
    return true;
}

} // namespace

KnowledgeSession::KnowledgeSession(QString knowledgeProvider, QString editorProvider,
                                   QString docProvider, QString chartProvider,
                                   QObject *parent)
    : QObject(parent), knowledgeProvider_(std::move(knowledgeProvider)),
      editorProvider_(std::move(editorProvider)), docProvider_(std::move(docProvider)),
      chartProvider_(std::move(chartProvider)), notes_(this), searchResults_(this),
      backlinks_(this) {
    const QFileDevice::Permissions privateDirectory = QFileDevice::ReadOwner
        | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    if (planDirectory_.isValid())
        planDirectorySafe_ = QFile::setPermissions(planDirectory_.path(),
                                                    privateDirectory);
    if (derivedDirectory_.isValid())
        derivedDirectorySafe_ = QFile::setPermissions(derivedDirectory_.path(),
                                                       privateDirectory);
}

NoteModel *KnowledgeSession::notes() { return &notes_; }
SearchResultModel *KnowledgeSession::searchResults() { return &searchResults_; }
BacklinkModel *KnowledgeSession::backlinks() { return &backlinks_; }
QString KnowledgeSession::vaultPath() const { return vaultPath_; }
QString KnowledgeSession::currentNoteId() const { return currentNoteId_; }
QString KnowledgeSession::currentTitle() const { return currentTitle_; }
QString KnowledgeSession::currentStatus() const { return currentStatus_; }
QString KnowledgeSession::displayText() const { return displayText_; }
QString KnowledgeSession::statusMessageId() const { return statusMessageId_; }
QString KnowledgeSession::statusArgument() const { return statusArgument_; }
bool KnowledgeSession::busy() const { return busy_; }
bool KnowledgeSession::dirty() const { return dirty_; }
bool KnowledgeSession::conflicted() const { return conflicted_; }
bool KnowledgeSession::canUndo() const { return !busy_ && !conflicted_ && undoDepth_ > 0; }
bool KnowledgeSession::canRedo() const { return !busy_ && !conflicted_ && redoDepth_ > 0; }
bool KnowledgeSession::canSave() const { return !busy_ && !conflicted_ && dirty_; }
bool KnowledgeSession::canCreate() const {
    return !busy_ && !dirty_ && !conflicted_ && !searchRunning_
        && !vaultPath_.isEmpty() && validSha256(vaultSha256_)
        && planDirectorySafe_;
}
bool KnowledgeSession::canRename() const {
    return !busy_ && !dirty_ && !conflicted_ && !searchRunning_
        && !vaultPath_.isEmpty() && !currentNoteId_.isEmpty()
        && validSha256(vaultSha256_) && validSha256(baseSha256_)
        && baseRaw_.size() <= kMaximumSourceBytes;
}
bool KnowledgeSession::canRenameWithBacklinks() const {
    return canRename() && backlinks_.rowCount() > 0
        && backlinks_.rowCount() <= kMaximumBacklinkReplacements
        && planDirectorySafe_ && !backlinkRewrite_;
}
bool KnowledgeSession::canImportAttachment() const {
    return !busy_ && !dirty_ && !conflicted_ && !searchRunning_
        && !vaultPath_.isEmpty() && validSha256(vaultSha256_)
        && planDirectorySafe_;
}
bool KnowledgeSession::canOpenGraph() const {
    return !busy_ && !dirty_ && !conflicted_ && !currentNoteId_.isEmpty()
        && derivedDirectorySafe_;
}
bool KnowledgeSession::previewAvailable() const { return previewAvailable_; }
const DocumentPreview &KnowledgeSession::preview() const { return preview_; }
QString KnowledgeSession::searchQuery() const { return searchQuery_; }
bool KnowledgeSession::searchActive() const { return !searchQuery_.isEmpty(); }

void KnowledgeSession::runJson(const QString &program, const QStringList &arguments,
                               int outputLimit, int timeoutMs, JsonCallback callback,
                               bool affectsBusy) {
    if (affectsBusy) setBusy(true);
    runBoundedJsonCommand(this, program, arguments, outputLimit, timeoutMs,
        [this, affectsBusy, callback = std::move(callback)](
            int exitCode, const QJsonObject &object, const QString &reason) mutable {
            if (affectsBusy) setBusy(false);
            callback(exitCode, object, reason);
        });
}

void KnowledgeSession::openVault(const QString &path, const QString &initialNote) {
    if (busy_ || dirty_) return;
    const QFileInfo information(path);
    if (path.contains(QChar::Null) || path.toUtf8().size() >= kMaximumPathBytes
        || !information.isAbsolute() || information.isSymLink() || !information.isDir()) {
        setStatus(QStringLiteral("synapse.knowledge.status.invalid-vault"));
        if (!initialSignalled_) {
            initialSignalled_ = true;
            emit initialLoadFinished(false);
        }
        return;
    }
    vaultPath_ = QDir::cleanPath(information.absoluteFilePath());
    vaultSha256_.clear();
    currentNoteId_.clear();
    displayText_.clear();
    baseRaw_.clear();
    currentRaw_.clear();
    operations_ = QJsonArray();
    dirty_ = false;
    conflicted_ = false;
    ++loadRevision_;
    ++watchRevision_;
    ++graphRevision_;
    ++previewRevision_;
    ++createRevision_;
    ++renameRevision_;
    ++attachmentRevision_;
    backlinkRewrite_.reset();
    clearSearch();
    previewPending_ = false;
    initialAwaitingPreview_ = false;
    previewAvailable_ = false;
    preview_ = DocumentPreview();
    emit previewChanged();
    setStatus(QStringLiteral("synapse.knowledge.status.loading"));
    emit stateChanged();
    loadNotes(initialNote, true);
}

void KnowledgeSession::refreshNotes() {
    if (vaultPath_.isEmpty() || busy_ || dirty_) return;
    clearSearch();
    loadNotes(currentNoteId_, false);
}

void KnowledgeSession::loadNotes(const QString &preferredNote, bool initial,
                                 const QString &fallbackNote) {
    const quint64 revision = ++loadRevision_;
    runJson(knowledgeProvider_, {QStringLiteral("notes"), vaultPath_,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, kMaximumJsonOutput, 120000,
            [this, revision, preferredNote, fallbackNote, initial](
                    int exitCode, const QJsonObject &object,
                    const QString &reason) {
        if (revision != loadRevision_) return;
        QVector<NoteModel::Record> records;
        QString vaultSha;
        if (!reason.isEmpty() || exitCode != 0
            || !parseNotes(object, &records, &vaultSha)) {
            vaultSha256_.clear();
            setStatus(QStringLiteral("synapse.knowledge.status.contract-error"));
            emit stateChanged();
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        notes_.replace(std::move(records));
        vaultSha256_ = vaultSha;
        setStatus(QStringLiteral("synapse.knowledge.status.notes"),
                  QString::number(notes_.rowCount()));
        emit notesChanged();
        if (notes_.rowCount() == 0) {
            ++watchRevision_;
            currentNoteId_.clear();
            currentTitle_.clear();
            currentStatus_.clear();
            baseRaw_.clear();
            currentRaw_.clear();
            baseSha256_.clear();
            currentSha256_.clear();
            displayText_.clear();
            operations_ = QJsonArray();
            undoDepth_ = 0;
            redoDepth_ = 0;
            dirty_ = false;
            conflicted_ = false;
            backlinks_.replace({});
            preview_ = DocumentPreview();
            previewAvailable_ = false;
            initialAwaitingPreview_ = false;
            emit documentChanged(QString());
            emit previewChanged();
            emit stateChanged();
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(true);
            }
            emit operationFinished(true);
            return;
        }
        QString selected = preferredNote;
        if (notes_.rowForId(selected) < 0) selected = fallbackNote;
        if (notes_.rowForId(selected) < 0) selected = notes_.recordAt(0)->id;
        loadDocument(selected, initial);
    });
}

bool KnowledgeSession::parseNotes(const QJsonObject &object,
                                  QVector<NoteModel::Record> *records,
                                  QString *vaultSha256) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("vaultSha256"),
                            QStringLiteral("summary"), QStringLiteral("notes")})) return false;
    QString schema;
    QString sha;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.notes/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &sha)
        || !validSha256(sha) || !object.value(QStringLiteral("summary")).isObject()
        || !object.value(QStringLiteral("notes")).isArray()) return false;
    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("notes"), QStringLiteral("sourceBytes"),
                             QStringLiteral("invalidNotes")})) return false;
    qint64 noteCount = 0;
    qint64 sourceBytes = 0;
    qint64 invalidNotes = 0;
    if (!boundedInteger(summary, QStringLiteral("notes"), 0, kMaximumNotes, &noteCount)
        || !boundedInteger(summary, QStringLiteral("sourceBytes"), 0,
                           512LL * 1024LL * 1024LL, &sourceBytes)
        || !boundedInteger(summary, QStringLiteral("invalidNotes"), 0,
                           kMaximumNotes, &invalidNotes)) return false;
    const QJsonArray values = object.value(QStringLiteral("notes")).toArray();
    if (values.size() != noteCount || invalidNotes > noteCount) return false;

    QVector<NoteModel::Record> parsed;
    parsed.reserve(values.size());
    QSet<QString> identities;
    qint64 observedBytes = 0;
    qint64 observedInvalid = 0;
    for (const QJsonValue &value : values) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("id"), QStringLiteral("title"),
                QStringLiteral("sourceSha256"), QStringLiteral("sourceBytes"),
                QStringLiteral("status"), QStringLiteral("aliases"),
                QStringLiteral("tags")})) return false;
        NoteModel::Record record;
        if (!boundedString(item, QStringLiteral("id"), kMaximumPathBytes - 1, &record.id)
            || !validRelativeId(record.id) || identities.contains(record.id)
            || !boundedString(item, QStringLiteral("title"), kMaximumTitleBytes,
                              &record.title)
            || !boundedString(item, QStringLiteral("sourceSha256"), 64,
                              &record.sourceSha256)
            || !validSha256(record.sourceSha256)
            || !boundedString(item, QStringLiteral("status"), 16, &record.status)
            || (record.status != QStringLiteral("parsed")
                && record.status != QStringLiteral("invalid"))
            || !boundedInteger(item, QStringLiteral("sourceBytes"), 0,
                               512LL * 1024LL * 1024LL, &record.sourceBytes)
            || !stringArray(item.value(QStringLiteral("aliases")), 32768,
                            kMaximumValueBytes, &record.aliases)
            || !stringArray(item.value(QStringLiteral("tags")), 32768,
                            kMaximumValueBytes, &record.tags)) return false;
        identities.insert(record.id);
        observedBytes += record.sourceBytes;
        if (record.status == QStringLiteral("invalid")) observedInvalid++;
        parsed.append(std::move(record));
    }
    if (observedBytes != sourceBytes || observedInvalid != invalidNotes) return false;
    *records = std::move(parsed);
    *vaultSha256 = sha;
    return true;
}

void KnowledgeSession::searchVault(const QString &query) {
    const QByteArray encoded = query.toUtf8();
    bool control = false;
    for (const QChar character : query) {
        ushort value = character.unicode();
        if (value < 0x20U || value == 0x7fU) { control = true; break; }
    }
    if (query.trimmed().isEmpty()) {
        clearSearch();
        return;
    }
    if (vaultPath_.isEmpty() || query.contains(QChar::Null)
        || encoded.size() > kMaximumSearchQueryBytes || control) {
        searchResults_.clear();
        searchQuery_ = query.left(kMaximumSearchQueryBytes);
        ++searchRevision_;
        searchPending_ = false;
        setStatus(QStringLiteral("synapse.knowledge.status.search-error"));
        emit searchResultsChanged();
        emit searchFinished(false, 0);
        return;
    }
    searchQuery_ = query;
    ++searchRevision_;
    if (searchRunning_) {
        searchPending_ = true;
        return;
    }
    runPendingSearch();
}

void KnowledgeSession::clearSearch() {
    ++searchRevision_;
    searchQuery_.clear();
    searchPending_ = false;
    searchResults_.clear();
    emit searchResultsChanged();
}

void KnowledgeSession::runPendingSearch() {
    if (searchQuery_.isEmpty() || searchRunning_) return;
    const QString expectedQuery = searchQuery_;
    const quint64 revision = searchRevision_;
    searchRunning_ = true;
    searchPending_ = false;
    emit stateChanged();
    setStatus(QStringLiteral("synapse.knowledge.status.searching"));
    runJson(knowledgeProvider_, {QStringLiteral("search"), vaultPath_, expectedQuery,
            QStringLiteral("--limit"), QString::number(kMaximumSearchResults),
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, kMaximumSearchOutput, 120000,
            [this, revision, expectedQuery](int exitCode, const QJsonObject &object,
                                            const QString &reason) {
        searchRunning_ = false;
        emit stateChanged();
        if (revision != searchRevision_) {
            if (searchPending_) runPendingSearch();
            return;
        }
        QVector<SearchResultModel::Record> records;
        int matches = 0;
        bool valid = reason.isEmpty() && exitCode == 0
            && parseSearch(object, expectedQuery, kMaximumSearchResults,
                           &records, &matches);
        if (!valid) {
            searchResults_.clear();
            setStatus(QStringLiteral("synapse.knowledge.status.search-error"));
            emit searchResultsChanged();
            emit searchFinished(false, 0);
        } else {
            searchResults_.replace(std::move(records));
            setStatus(QStringLiteral("synapse.knowledge.status.search-results"),
                      QString::number(matches));
            emit searchResultsChanged();
            emit searchFinished(true, matches);
        }
        if (searchPending_) runPendingSearch();
    }, false);
}

bool KnowledgeSession::parseSearch(
        const QJsonObject &object, const QString &expectedQuery,
        int expectedLimit, QVector<SearchResultModel::Record> *records,
        int *matchesOut) const {
    if (!records || !matchesOut
        || !exactKeys(object, {QStringLiteral("schema"),
                QStringLiteral("vaultSha256"), QStringLiteral("query"),
                QStringLiteral("summary"), QStringLiteral("results")})) return false;
    QString schema;
    QString vaultSha;
    QString query;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.search/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &vaultSha)
        || !validSha256(vaultSha) || vaultSha != vaultSha256_
        || !boundedString(object, QStringLiteral("query"),
                          kMaximumSearchQueryBytes, &query)
        || query != expectedQuery
        || !object.value(QStringLiteral("summary")).isObject()
        || !object.value(QStringLiteral("results")).isArray()) return false;
    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("matches"), QStringLiteral("returned"),
            QStringLiteral("limit"), QStringLiteral("searchableNotes"),
            QStringLiteral("unsearchableNotes")})) return false;
    qint64 matches = 0;
    qint64 returned = 0;
    qint64 limit = 0;
    qint64 searchable = 0;
    qint64 unsearchable = 0;
    if (!boundedInteger(summary, QStringLiteral("matches"), 0,
                        kMaximumNotes, &matches)
        || !boundedInteger(summary, QStringLiteral("returned"), 0,
                           expectedLimit, &returned)
        || !boundedInteger(summary, QStringLiteral("limit"), 1,
                           kMaximumSearchResults, &limit)
        || limit != expectedLimit
        || !boundedInteger(summary, QStringLiteral("searchableNotes"), 0,
                           kMaximumNotes, &searchable)
        || !boundedInteger(summary, QStringLiteral("unsearchableNotes"), 0,
                           kMaximumNotes, &unsearchable)
        || searchable + unsearchable != notes_.rowCount()
        || matches > searchable || returned > matches) return false;
    const QJsonArray values = object.value(QStringLiteral("results")).toArray();
    if (values.size() != returned) return false;

    QVector<SearchResultModel::Record> parsed;
    parsed.reserve(values.size());
    QSet<QString> identities;
    for (int index = 0; index < values.size(); ++index) {
        if (!values.at(index).isObject()) return false;
        const QJsonObject item = values.at(index).toObject();
        if (!exactKeys(item, {QStringLiteral("rank"), QStringLiteral("id"),
                QStringLiteral("title"), QStringLiteral("sourceSha256"),
                QStringLiteral("sourceBytes"), QStringLiteral("status"),
                QStringLiteral("snippet")})
            || !item.value(QStringLiteral("snippet")).isObject()) return false;
        SearchResultModel::Record record;
        if (!boundedString(item, QStringLiteral("id"), kMaximumPathBytes - 1,
                           &record.id)
            || !validRelativeId(record.id) || identities.contains(record.id)
            || !boundedString(item, QStringLiteral("title"), kMaximumTitleBytes,
                              &record.title)
            || !boundedString(item, QStringLiteral("sourceSha256"), 64,
                              &record.sourceSha256)
            || !validSha256(record.sourceSha256)
            || !boundedString(item, QStringLiteral("status"), 16, &record.status)
            || (record.status != QStringLiteral("parsed")
                && record.status != QStringLiteral("invalid"))
            || !boundedInteger(item, QStringLiteral("sourceBytes"), 0,
                               512LL * 1024LL * 1024LL, &record.sourceBytes)
            || !boundedInteger(item, QStringLiteral("rank"), index + 1,
                               index + 1, &record.rank)) return false;
        const int noteRow = notes_.rowForId(record.id);
        const NoteModel::Record *note = notes_.recordAt(noteRow);
        if (!note || note->title != record.title || note->status != record.status
            || note->sourceSha256 != record.sourceSha256
            || note->sourceBytes != record.sourceBytes) return false;

        const QJsonObject snippet = item.value(QStringLiteral("snippet")).toObject();
        if (!exactKeys(snippet, {QStringLiteral("startByte"),
                QStringLiteral("endByte"), QStringLiteral("matchStartByte"),
                QStringLiteral("matchEndByte"), QStringLiteral("text")})
            || !boundedString(snippet, QStringLiteral("text"),
                              kMaximumSearchSnippetBytes, &record.snippet)
            || !boundedInteger(snippet, QStringLiteral("startByte"), 0,
                               record.sourceBytes, &record.snippetStartByte)
            || !boundedInteger(snippet, QStringLiteral("endByte"),
                               record.snippetStartByte, record.sourceBytes,
                               &record.snippetEndByte)
            || !boundedInteger(snippet, QStringLiteral("matchStartByte"),
                               record.snippetStartByte, record.snippetEndByte,
                               &record.matchStartByte)
            || !boundedInteger(snippet, QStringLiteral("matchEndByte"),
                               record.matchStartByte + 1, record.snippetEndByte,
                               &record.matchEndByte)) return false;
        const QByteArray snippetBytes = record.snippet.toUtf8();
        const qint64 relativeMatchStart = record.matchStartByte
                                          - record.snippetStartByte;
        const qint64 relativeMatchEnd = record.matchEndByte
                                        - record.snippetStartByte;
        if (snippetBytes.size() != record.snippetEndByte - record.snippetStartByte
            || !utf8Boundary(snippetBytes, relativeMatchStart)
            || !utf8Boundary(snippetBytes, relativeMatchEnd)) return false;
        identities.insert(record.id);
        parsed.append(std::move(record));
    }
    *records = std::move(parsed);
    *matchesOut = static_cast<int>(matches);
    return true;
}

bool KnowledgeSession::openNoteRow(int row, bool discardChanges) {
    const NoteModel::Record *record = notes_.recordAt(row);
    return record ? openNote(record->id, discardChanges) : false;
}

bool KnowledgeSession::openNote(const QString &id, bool discardChanges) {
    if (busy_ || notes_.rowForId(id) < 0 || (dirty_ && !discardChanges)) return false;
    loadDocument(id);
    return true;
}

void KnowledgeSession::loadDocument(const QString &id, bool initial) {
    const QString path = sourcePath(id);
    if (path.isEmpty()) {
        setStatus(QStringLiteral("synapse.knowledge.status.contract-error"));
        if (initial && !initialSignalled_) {
            initialSignalled_ = true;
            emit initialLoadFinished(false);
        }
        return;
    }
    const quint64 revision = ++loadRevision_;
    ++watchRevision_;
    runJson(editorProvider_, {QStringLiteral("inspect"), path,
            QStringLiteral("--format"), QStringLiteral("json")},
            kMaximumJsonOutput, 15000,
            [this, revision, id, initial](int exitCode, const QJsonObject &object,
                                         const QString &reason) {
        if (revision != loadRevision_) return;
        QByteArray raw;
        QString sha;
        if (!reason.isEmpty() || exitCode != 0 || !parseDocument(object, &raw, &sha)) {
            setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        const int row = notes_.rowForId(id);
        const NoteModel::Record *record = notes_.recordAt(row);
        if (!record || record->sourceSha256 != sha
            || record->sourceBytes != raw.size()) {
            setStatus(QStringLiteral("synapse.knowledge.status.source-stale"));
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        const SourceProjection projection = projectEditorSource(raw);
        if (!projection.valid) {
            setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit operationFinished(false);
            return;
        }
        currentNoteId_ = id;
        currentTitle_ = record->title;
        currentStatus_ = record->status;
        baseRaw_ = raw;
        currentRaw_ = raw;
        baseSha256_ = sha;
        currentSha256_ = sha;
        displayText_ = projection.text;
        operations_ = QJsonArray();
        undoDepth_ = 0;
        redoDepth_ = 0;
        dirty_ = false;
        conflicted_ = false;
        backlinks_.replace({});
        setStatus(QStringLiteral("synapse.knowledge.status.ready"));
        previewAvailable_ = false;
        preview_ = DocumentPreview();
        emit documentChanged(displayText_);
        emit previewChanged();
        emit stateChanged();
        loadBacklinks();
        if (initial && !initialSignalled_) initialAwaitingPreview_ = true;
        requestPreview();
        startWatcher();
        emit operationFinished(true);
    });
}

bool KnowledgeSession::parseDocument(const QJsonObject &object, QByteArray *raw,
                                     QString *sha256) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("sourceSha256"),
                            QStringLiteral("sourceBytes"), QStringLiteral("text")})) return false;
    QString schema;
    QString sha;
    QString text;
    qint64 bytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.document/v1")
        || !boundedString(object, QStringLiteral("sourceSha256"), 64, &sha)
        || !validSha256(sha)
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &bytes)
        || !boundedString(object, QStringLiteral("text"), kMaximumSourceBytes, &text)
        || !validEditorText(text, kMaximumSourceBytes)) return false;
    const QByteArray encoded = text.toUtf8();
    if (encoded.size() != bytes
        || QString::fromLatin1(QCryptographicHash::hash(encoded,
                QCryptographicHash::Sha256).toHex()) != sha) return false;
    *raw = encoded;
    *sha256 = sha;
    return true;
}

void KnowledgeSession::loadBacklinks() {
    if (currentNoteId_.isEmpty()) return;
    const quint64 revision = loadRevision_;
    const QString id = currentNoteId_;
    runJson(knowledgeProvider_, {QStringLiteral("backlinks"), vaultPath_, id,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, kMaximumJsonOutput, 120000,
            [this, revision, id](int exitCode, const QJsonObject &object,
                                const QString &reason) {
        if (revision != loadRevision_ || id != currentNoteId_) return;
        QVector<BacklinkModel::Record> records;
        if (!reason.isEmpty() || exitCode != 0
            || !parseBacklinks(object, &records)) {
            backlinks_.replace({});
            setStatus(QStringLiteral("synapse.knowledge.status.backlinks-error"));
            return;
        }
        backlinks_.replace(std::move(records));
        emit stateChanged();
    }, false);
}

bool KnowledgeSession::parseBacklinks(const QJsonObject &object,
                                      QVector<BacklinkModel::Record> *records) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("vaultSha256"),
            QStringLiteral("note"), QStringLiteral("title"), QStringLiteral("count"),
            QStringLiteral("backlinks")})) return false;
    QString schema;
    QString vaultSha;
    QString note;
    QString title;
    qint64 count = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.backlinks/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &vaultSha)
        || vaultSha != vaultSha256_
        || !boundedString(object, QStringLiteral("note"), kMaximumPathBytes - 1, &note)
        || note != currentNoteId_
        || !boundedString(object, QStringLiteral("title"), kMaximumTitleBytes, &title)
        || !boundedInteger(object, QStringLiteral("count"), 0,
                           kMaximumReferences, &count)
        || !object.value(QStringLiteral("backlinks")).isArray()) return false;
    const QJsonArray values = object.value(QStringLiteral("backlinks")).toArray();
    if (values.size() != count) return false;
    QVector<BacklinkModel::Record> parsed;
    parsed.reserve(values.size());
    static const QSet<QString> kinds = {QStringLiteral("wikilink"),
        QStringLiteral("embed"), QStringLiteral("markdown"), QStringLiteral("image")};
    for (const QJsonValue &value : values) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("source"), QStringLiteral("kind"),
                QStringLiteral("heading"), QStringLiteral("block"),
                QStringLiteral("label"), QStringLiteral("startByte"),
                QStringLiteral("endByte")})) return false;
        BacklinkModel::Record record;
        if (!boundedString(item, QStringLiteral("source"), kMaximumPathBytes - 1,
                           &record.source)
            || !validRelativeId(record.source)
            || !boundedString(item, QStringLiteral("kind"), 16, &record.kind)
            || !kinds.contains(record.kind)
            || !boundedString(item, QStringLiteral("heading"), kMaximumValueBytes,
                              &record.heading)
            || !boundedString(item, QStringLiteral("block"), kMaximumValueBytes,
                              &record.block)
            || !boundedString(item, QStringLiteral("label"), kMaximumValueBytes,
                              &record.label)
            || !boundedInteger(item, QStringLiteral("startByte"), 0,
                               512LL * 1024LL * 1024LL, &record.startByte)
            || !boundedInteger(item, QStringLiteral("endByte"), record.startByte,
                               512LL * 1024LL * 1024LL, &record.endByte)) return false;
        parsed.append(std::move(record));
    }
    *records = std::move(parsed);
    return true;
}

bool KnowledgeSession::writeDerivedFile(const QString &name,
                                        const QByteArray &content,
                                        QString *pathOut) const {
    if (!pathOut || !derivedDirectorySafe_ || name.isEmpty()
        || name.contains(QLatin1Char('/')) || name.contains(QChar::Null)) return false;
    const QString path = derivedDirectory_.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(content) != content.size()) {
        file.close();
        file.remove();
        return false;
    }
    file.close();
    *pathOut = path;
    return true;
}

void KnowledgeSession::requestPreview() {
    if (currentNoteId_.isEmpty() || currentRaw_.size() > kMaximumSourceBytes) return;
    ++previewRevision_;
    previewPending_ = true;
    if (!previewRunning_) runPendingPreview();
}

void KnowledgeSession::runPendingPreview() {
    if (previewRunning_ || !previewPending_ || currentNoteId_.isEmpty()) return;
    previewPending_ = false;
    previewRunning_ = true;
    const quint64 revision = previewRevision_;
    const QByteArray expectedRaw = currentRaw_;
    const QString expectedSha = currentSha256_;
    QString inputPath;
    if (!writeDerivedFile(QStringLiteral("preview-%1.md").arg(revision),
                          expectedRaw, &inputPath)) {
        previewRunning_ = false;
        previewAvailable_ = false;
        preview_ = DocumentPreview();
        setStatus(QStringLiteral("synapse.knowledge.status.preview-error"));
        emit previewChanged();
        if (initialAwaitingPreview_ && !initialSignalled_) {
            initialAwaitingPreview_ = false;
            initialSignalled_ = true;
            emit initialLoadFinished(false);
        }
        return;
    }
    runJson(docProvider_, {QStringLiteral("present"), inputPath,
            QStringLiteral("--input"), QStringLiteral("markdown"),
            QStringLiteral("--format"), QStringLiteral("json")},
            40 * 1024 * 1024, 30000,
            [this, revision, expectedRaw, expectedSha, inputPath](
                int exitCode, const QJsonObject &object, const QString &reason) {
        QFile::remove(inputPath);
        previewRunning_ = false;
        if (revision == previewRevision_) {
            DocumentPreview parsed;
            const bool valid = reason.isEmpty() && exitCode == 0
                && parsePreview(object, expectedRaw, expectedSha, &parsed);
            if (valid) {
                preview_ = std::move(parsed);
                previewAvailable_ = true;
            } else {
                preview_ = DocumentPreview();
                previewAvailable_ = false;
                setStatus(QStringLiteral("synapse.knowledge.status.preview-error"));
            }
            emit previewChanged();
            emit stateChanged();
            if (initialAwaitingPreview_ && !initialSignalled_) {
                initialAwaitingPreview_ = false;
                initialSignalled_ = true;
                emit initialLoadFinished(valid);
            }
        }
        if (previewPending_)
            QTimer::singleShot(0, this, [this]() { runPendingPreview(); });
    }, false);
}

bool KnowledgeSession::parsePreview(const QJsonObject &object,
                                    const QByteArray &expectedRaw,
                                    const QString &expectedSha,
                                    DocumentPreview *preview) const {
    if (!preview || !exactKeys(object, {QStringLiteral("schema"),
            QStringLiteral("format"), QStringLiteral("title"),
            QStringLiteral("sourceSha256"), QStringLiteral("sourceBytes"),
            QStringLiteral("frontmatter"), QStringLiteral("warnings"),
            QStringLiteral("blocks")})) return false;
    QString schema;
    QString format;
    DocumentPreview parsed;
    qint64 sourceBytes = 0;
    qint64 warningCount = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.doc.presentation/v1")
        || !boundedString(object, QStringLiteral("format"), 32, &format)
        || format != QStringLiteral("markdown")
        || !boundedString(object, QStringLiteral("title"), kMaximumTitleBytes,
                          &parsed.title)
        || !boundedString(object, QStringLiteral("sourceSha256"), 64,
                          &parsed.sourceSha256)
        || parsed.sourceSha256 != expectedSha
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &sourceBytes)
        || sourceBytes != expectedRaw.size()
        || !object.value(QStringLiteral("frontmatter")).isObject()
        || !boundedInteger(object, QStringLiteral("warnings"), 0,
                           kMaximumPreviewBlocks, &warningCount)
        || !object.value(QStringLiteral("blocks")).isArray()) return false;
    const QByteArray observedHash = QCryptographicHash::hash(
        expectedRaw, QCryptographicHash::Sha256).toHex();
    if (QString::fromLatin1(observedHash) != expectedSha) return false;

    const auto validBoundary = [&expectedRaw](qint64 offset) {
        if (offset < 0 || offset > expectedRaw.size()) return false;
        return offset == 0 || offset == expectedRaw.size()
            || (static_cast<unsigned char>(expectedRaw.at(offset)) & 0xc0U) != 0x80U;
    };
    const auto sourceText = [&expectedRaw, &validBoundary](
                                qint64 start, qint64 end, QString *text) {
        if (!text || start < 0 || end < start || end > expectedRaw.size()
            || !validBoundary(start) || !validBoundary(end)) return false;
        const QByteArray bytes = expectedRaw.mid(start, end - start);
        const QString decoded = QString::fromUtf8(bytes);
        if (decoded.toUtf8() != bytes) return false;
        *text = decoded;
        return true;
    };
    const auto isExternal = [](const QString &target) {
        return target.contains(QStringLiteral("://"))
            || target.startsWith(QStringLiteral("mailto:"))
            || target.startsWith(QStringLiteral("data:"));
    };
    const auto onlyWhitespace = [&expectedRaw](qint64 start, qint64 end) {
        if (start < 0 || end < start || end > expectedRaw.size()) return false;
        for (qint64 offset = start; offset < end; ++offset) {
            const char value = expectedRaw.at(offset);
            if (value != ' ' && value != '\t' && value != '\r' && value != '\n')
                return false;
        }
        return true;
    };

    const QJsonObject frontmatter =
        object.value(QStringLiteral("frontmatter")).toObject();
    if (!exactKeys(frontmatter, {QStringLiteral("present"),
            QStringLiteral("startByte"), QStringLiteral("endByte"),
            QStringLiteral("title")})
        || !boundedBoolean(frontmatter, QStringLiteral("present"),
                           &parsed.frontmatterPresent)
        || !boundedInteger(frontmatter, QStringLiteral("startByte"), 0,
                           sourceBytes, &parsed.frontmatterStartByte)
        || !boundedInteger(frontmatter, QStringLiteral("endByte"), 0,
                           sourceBytes, &parsed.frontmatterEndByte)
        || !boundedString(frontmatter, QStringLiteral("title"),
                          kMaximumTitleBytes, &parsed.frontmatterTitle)
        || parsed.frontmatterEndByte < parsed.frontmatterStartByte
        || !validBoundary(parsed.frontmatterStartByte)
        || !validBoundary(parsed.frontmatterEndByte)) return false;
    if (parsed.frontmatterPresent) {
        const bool startsAfterBom = parsed.frontmatterStartByte == 3
            && expectedRaw.startsWith(QByteArray("\xef\xbb\xbf", 3));
        if ((parsed.frontmatterStartByte != 0 && !startsAfterBom)
            || parsed.frontmatterEndByte <= parsed.frontmatterStartByte
            || expectedRaw.mid(parsed.frontmatterStartByte, 3)
                   != QByteArrayLiteral("---")
            || (!parsed.frontmatterTitle.isEmpty()
                && parsed.frontmatterTitle != parsed.title)) return false;
    } else if (parsed.frontmatterStartByte != 0
               || parsed.frontmatterEndByte != 0
               || !parsed.frontmatterTitle.isEmpty()) return false;

    const QJsonArray blocks = object.value(QStringLiteral("blocks")).toArray();
    if (blocks.size() > kMaximumPreviewBlocks
        || warningCount > blocks.size()) return false;
    static const QSet<QString> kinds = {QStringLiteral("heading"),
        QStringLiteral("paragraph"), QStringLiteral("list-item"),
        QStringLiteral("code"), QStringLiteral("quote"),
        QStringLiteral("image"), QStringLiteral("admonition"),
        QStringLiteral("rule"), QStringLiteral("warning")};
    static const QSet<QString> runKinds = {QStringLiteral("text"),
        QStringLiteral("emphasis"), QStringLiteral("strong"),
        QStringLiteral("code"), QStringLiteral("link"),
        QStringLiteral("wikilink"), QStringLiteral("embed"),
        QStringLiteral("image"), QStringLiteral("tag")};
    parsed.blocks.reserve(blocks.size());
    qint64 previousBlockEnd = parsed.frontmatterPresent
        ? parsed.frontmatterEndByte : 0;
    qint64 coverageEnd = previousBlockEnd;
    if (!parsed.frontmatterPresent
        && expectedRaw.startsWith(QByteArray("\xef\xbb\xbf", 3))) {
        previousBlockEnd = 3;
        coverageEnd = 3;
    }
    int observedWarnings = 0;
    int observedRuns = 0;
    for (const QJsonValue &value : blocks) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("kind"), QStringLiteral("level"),
                QStringLiteral("generated"), QStringLiteral("text"),
                QStringLiteral("target"), QStringLiteral("info"),
                QStringLiteral("startByte"), QStringLiteral("endByte"),
                QStringLiteral("textStartByte"), QStringLiteral("textEndByte"),
                QStringLiteral("runs")})) return false;
        DocumentPreviewBlock block;
        qint64 level = 0;
        if (!boundedString(item, QStringLiteral("kind"), 32, &block.kind)
            || !kinds.contains(block.kind)
            || !boundedInteger(item, QStringLiteral("level"), 0, 16, &level)
            || !boundedBoolean(item, QStringLiteral("generated"),
                               &block.generated)
            || !boundedString(item, QStringLiteral("text"),
                              kMaximumPreviewTextBytes, &block.text)
            || !boundedString(item, QStringLiteral("target"),
                              kMaximumValueBytes, &block.target)
            || !boundedString(item, QStringLiteral("info"),
                              kMaximumValueBytes, &block.info)
            || !boundedInteger(item, QStringLiteral("startByte"), 0,
                               sourceBytes, &block.startByte)
            || !boundedInteger(item, QStringLiteral("endByte"), 0,
                               sourceBytes, &block.endByte)
            || !boundedInteger(item, QStringLiteral("textStartByte"), 0,
                               sourceBytes, &block.textStartByte)
            || !boundedInteger(item, QStringLiteral("textEndByte"), 0,
                               sourceBytes, &block.textEndByte)
            || !item.value(QStringLiteral("runs")).isArray()) return false;
        block.level = static_cast<int>(level);
        if (block.startByte < previousBlockEnd
            || block.endByte < block.startByte
            || block.textStartByte < block.startByte
            || block.textEndByte < block.textStartByte
            || block.textEndByte > block.endByte
            || !validBoundary(block.startByte) || !validBoundary(block.endByte)
            || !validBoundary(block.textStartByte)
            || !validBoundary(block.textEndByte)) return false;
        previousBlockEnd = block.endByte;
        if (!block.generated) {
            if (!onlyWhitespace(coverageEnd, block.startByte)) return false;
            coverageEnd = block.endByte;
        }
        if ((block.kind == QStringLiteral("heading")
             && (block.level < 1 || block.level > 6))
            || (block.kind == QStringLiteral("list-item")
                && (block.level < 1 || block.level > 16))
            || (block.kind != QStringLiteral("heading")
                && block.kind != QStringLiteral("list-item") && block.level != 0))
            return false;
        const QJsonArray runs = item.value(QStringLiteral("runs")).toArray();
        if (runs.size() > kMaximumPreviewRuns - observedRuns) return false;
        block.runs.reserve(runs.size());
        qint64 previousRunEnd = block.textStartByte;
        QString concatenated;
        for (const QJsonValue &runValue : runs) {
            if (!runValue.isObject()) return false;
            const QJsonObject runObject = runValue.toObject();
            if (!exactKeys(runObject, {QStringLiteral("kind"),
                    QStringLiteral("text"), QStringLiteral("target"),
                    QStringLiteral("heading"), QStringLiteral("block"),
                    QStringLiteral("external"), QStringLiteral("startByte"),
                    QStringLiteral("endByte"), QStringLiteral("textStartByte"),
                    QStringLiteral("textEndByte")})) return false;
            DocumentPreviewRun run;
            if (!boundedString(runObject, QStringLiteral("kind"), 32, &run.kind)
                || !runKinds.contains(run.kind)
                || !boundedString(runObject, QStringLiteral("text"),
                                  kMaximumPreviewTextBytes, &run.text)
                || !boundedString(runObject, QStringLiteral("target"),
                                  kMaximumValueBytes, &run.target)
                || !boundedString(runObject, QStringLiteral("heading"),
                                  kMaximumValueBytes, &run.heading)
                || !boundedString(runObject, QStringLiteral("block"),
                                  kMaximumValueBytes, &run.block)
                || !boundedBoolean(runObject, QStringLiteral("external"),
                                   &run.external)
                || !boundedInteger(runObject, QStringLiteral("startByte"),
                                   block.textStartByte, block.textEndByte,
                                   &run.startByte)
                || !boundedInteger(runObject, QStringLiteral("endByte"),
                                   block.textStartByte, block.textEndByte,
                                   &run.endByte)
                || !boundedInteger(runObject, QStringLiteral("textStartByte"),
                                   block.textStartByte, block.textEndByte,
                                   &run.textStartByte)
                || !boundedInteger(runObject, QStringLiteral("textEndByte"),
                                   block.textStartByte, block.textEndByte,
                                   &run.textEndByte)
                || run.startByte < previousRunEnd || run.endByte < run.startByte
                || run.textStartByte < run.startByte
                || run.textEndByte < run.textStartByte
                || run.textEndByte > run.endByte
                || !validBoundary(run.startByte) || !validBoundary(run.endByte)
                || !validBoundary(run.textStartByte)
                || !validBoundary(run.textEndByte)) return false;
            QString sourceRunText;
            if (!sourceText(run.textStartByte, run.textEndByte, &sourceRunText)
                || sourceRunText != run.text
                || run.external != isExternal(run.target)) return false;
            const bool unlinked = run.kind == QStringLiteral("text")
                || run.kind == QStringLiteral("emphasis")
                || run.kind == QStringLiteral("strong")
                || run.kind == QStringLiteral("code");
            if ((unlinked && (!run.target.isEmpty() || !run.heading.isEmpty()
                              || !run.block.isEmpty() || run.external))
                || (run.kind == QStringLiteral("tag")
                    && (run.target.isEmpty() || !run.heading.isEmpty()
                        || !run.block.isEmpty() || run.external))) return false;
            previousRunEnd = run.endByte;
            concatenated += run.text;
            block.runs.append(std::move(run));
            observedRuns++;
        }
        if (block.generated) {
            if (block.kind != QStringLiteral("warning")
                || block.startByte != block.endByte
                || block.textStartByte != block.startByte
                || block.textEndByte != block.startByte
                || block.text.isEmpty() || !block.runs.isEmpty()) return false;
        } else if (block.kind == QStringLiteral("warning")) {
            return false;
        } else if (block.kind == QStringLiteral("code")) {
            QString sourceCode;
            if (!block.runs.isEmpty()
                || !sourceText(block.textStartByte, block.textEndByte,
                               &sourceCode)
                || sourceCode != block.text) return false;
        } else if (block.kind == QStringLiteral("rule")) {
            if (!block.runs.isEmpty() || !block.text.isEmpty()
                || !block.target.isEmpty() || !block.info.isEmpty()) return false;
        } else if (concatenated != block.text) {
            return false;
        }
        if (block.kind == QStringLiteral("image")) {
            if (block.runs.size() != 1
                || block.runs.first().kind != QStringLiteral("image")
                || block.target != block.runs.first().target) return false;
        } else if (!block.target.isEmpty()) {
            return false;
        }
        if (block.kind == QStringLiteral("list-item")) {
            if (block.info != QStringLiteral("ordered")
                && block.info != QStringLiteral("unordered")) return false;
        } else if (block.kind != QStringLiteral("code")
                   && block.kind != QStringLiteral("admonition")
                   && block.kind != QStringLiteral("warning")
                   && !block.info.isEmpty()) return false;
        if (block.kind == QStringLiteral("warning")) observedWarnings++;
        parsed.blocks.append(std::move(block));
    }
    if (observedWarnings != warningCount
        || !onlyWhitespace(coverageEnd, sourceBytes)) return false;
    parsed.sourceBytes = sourceBytes;
    parsed.warnings = static_cast<int>(warningCount);
    *preview = std::move(parsed);
    return true;
}

bool KnowledgeSession::parseGraph(const QJsonObject &object, const QString &scope,
                                  int depth) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("vaultSha256"),
            QStringLiteral("scope"), QStringLiteral("depth"),
            QStringLiteral("summary"), QStringLiteral("nodes"),
            QStringLiteral("edges"), QStringLiteral("unresolved")})) return false;
    QString schema;
    QString vaultSha;
    QString returnedScope;
    qint64 returnedDepth = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.graph/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &vaultSha)
        || vaultSha != vaultSha256_
        || !boundedString(object, QStringLiteral("scope"), kMaximumPathBytes - 1,
                          &returnedScope)
        || returnedScope != scope
        || !boundedInteger(object, QStringLiteral("depth"), 0, 8, &returnedDepth)
        || returnedDepth != depth
        || !object.value(QStringLiteral("summary")).isObject()
        || !object.value(QStringLiteral("nodes")).isArray()
        || !object.value(QStringLiteral("edges")).isArray()
        || !object.value(QStringLiteral("unresolved")).isArray()) return false;
    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("nodes"), QStringLiteral("edges"),
            QStringLiteral("edgeOccurrences"), QStringLiteral("unresolved")})) return false;
    qint64 nodes = 0;
    qint64 edges = 0;
    qint64 occurrences = 0;
    qint64 unresolved = 0;
    if (!boundedInteger(summary, QStringLiteral("nodes"), 1, 4096, &nodes)
        || !boundedInteger(summary, QStringLiteral("edges"), 0,
                           kMaximumReferences, &edges)
        || !boundedInteger(summary, QStringLiteral("edgeOccurrences"), 0,
                           kMaximumReferences, &occurrences)
        || occurrences < edges
        || !boundedInteger(summary, QStringLiteral("unresolved"), 0,
                           kMaximumReferences, &unresolved)) return false;
    const QJsonArray nodeValues = object.value(QStringLiteral("nodes")).toArray();
    const QJsonArray edgeValues = object.value(QStringLiteral("edges")).toArray();
    const QJsonArray unresolvedValues = object.value(QStringLiteral("unresolved")).toArray();
    if (nodeValues.size() != nodes || edgeValues.size() != edges
        || unresolvedValues.size() != unresolved) return false;
    bool foundScope = false;
    for (const QJsonValue &value : nodeValues) {
        if (!value.isObject()) return false;
        QString id;
        if (!boundedString(value.toObject(), QStringLiteral("id"),
                           kMaximumPathBytes - 1, &id)
            || !validRelativeId(id)) return false;
        if (id == scope) foundScope = true;
    }
    return foundScope;
}

bool KnowledgeSession::parseChartView(const QJsonObject &object) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("kind"),
            QStringLiteral("view"), QStringLiteral("bytes"),
            QStringLiteral("sha256"), QStringLiteral("opened")})) return false;
    QString schema;
    QString kind;
    QString view;
    QString sha;
    qint64 bytes = 0;
    return boundedString(object, QStringLiteral("schema"), 96, &schema)
        && schema == QStringLiteral("synapse.chart.view/v1")
        && boundedString(object, QStringLiteral("kind"), 32, &kind)
        && kind == QStringLiteral("knowledge-graph")
        && boundedString(object, QStringLiteral("view"), 32, &view)
        && view == QStringLiteral("global")
        && boundedInteger(object, QStringLiteral("bytes"), 1,
                          kMaximumGraphBytes, &bytes)
        && boundedString(object, QStringLiteral("sha256"), 64, &sha)
        && validSha256(sha)
        && object.value(QStringLiteral("opened")).isBool()
        && object.value(QStringLiteral("opened")).toBool();
}

void KnowledgeSession::openGraph() {
    if (!canOpenGraph()) return;
    const int depth = 2;
    const QString scope = currentNoteId_;
    const quint64 revision = ++graphRevision_;
    setStatus(QStringLiteral("synapse.knowledge.status.graph-building"));
    runJson(knowledgeProvider_, {QStringLiteral("graph"), vaultPath_,
            QStringLiteral("--scope"), scope, QStringLiteral("--depth"),
            QString::number(depth), QStringLiteral("--allow-invalid"),
            QStringLiteral("--format"), QStringLiteral("json")},
            kMaximumJsonOutput, 120000,
            [this, revision, scope](int exitCode, const QJsonObject &object,
                                    const QString &reason) {
        if (revision != graphRevision_) return;
        if (!reason.isEmpty() || exitCode != 0 || !parseGraph(object, scope, depth)) {
            setStatus(QStringLiteral("synapse.knowledge.status.graph-error"));
            emit graphOpened(false);
            return;
        }
        QByteArray graph = QJsonDocument(object).toJson(QJsonDocument::Compact);
        if (graph.isEmpty() || graph.size() > kMaximumGraphBytes) {
            setStatus(QStringLiteral("synapse.knowledge.status.graph-error"));
            emit graphOpened(false);
            return;
        }
        QString graphPath;
        if (!writeDerivedFile(QStringLiteral("graph-%1.json").arg(revision),
                              graph, &graphPath)) {
            setStatus(QStringLiteral("synapse.knowledge.status.graph-error"));
            emit graphOpened(false);
            return;
        }
        runJson(chartProvider_, {QStringLiteral("view"), graphPath,
                QStringLiteral("--format"), QStringLiteral("json")},
                1024 * 1024, 30000,
                [this, revision, graphPath](int chartExit,
                                            const QJsonObject &receipt,
                                            const QString &chartReason) {
            QFile::remove(graphPath);
            if (revision != graphRevision_) return;
            const bool valid = chartReason.isEmpty() && chartExit == 0
                && parseChartView(receipt);
            setStatus(valid ? QStringLiteral("synapse.knowledge.status.graph-opened")
                            : QStringLiteral("synapse.knowledge.status.graph-error"));
            emit graphOpened(valid);
        });
    });
}

void KnowledgeSession::stageDisplayText(const QString &text) {
    if (busy_ || conflicted_ || currentNoteId_.isEmpty()) return;
    const QString normalized = normalizeEditorDisplay(text);
    if (normalized == displayText_) return;
    if (!appendReplaceForDisplay(normalized)) {
        setStatus(QStringLiteral("synapse.knowledge.status.edit-rejected"));
        emit documentChanged(displayText_);
        emit operationFinished(false);
        return;
    }
    runPlan(PlanAction::Replace);
}

bool KnowledgeSession::appendReplaceForDisplay(const QString &text) {
    if (operations_.size() >= kMaximumOperations) return false;
    QJsonObject operation;
    QString normalized;
    if (!buildEditorReplacement(currentRaw_, displayText_, text,
                                kMaximumSourceBytes, &operation, &normalized)
        || normalized != text) return false;
    operations_.append(operation);

    QJsonObject plan;
    plan.insert(QStringLiteral("schema"), QStringLiteral("synapse.editor.plan/v1"));
    plan.insert(QStringLiteral("baseSha256"), baseSha256_);
    plan.insert(QStringLiteral("operations"), operations_);
    if (QJsonDocument(plan).toJson(QJsonDocument::Compact).size() > kMaximumPlanBytes) {
        operations_.removeLast();
        return false;
    }
    return true;
}

void KnowledgeSession::undo() { appendHistoryOperation(PlanAction::Undo); }
void KnowledgeSession::redo() { appendHistoryOperation(PlanAction::Redo); }

void KnowledgeSession::appendHistoryOperation(PlanAction action) {
    if (busy_ || conflicted_ || operations_.size() >= kMaximumOperations) return;
    if ((action == PlanAction::Undo && undoDepth_ <= 0)
        || (action == PlanAction::Redo && redoDepth_ <= 0)) return;
    QJsonObject operation;
    operation.insert(QStringLiteral("op"), action == PlanAction::Undo
        ? QStringLiteral("undo") : QStringLiteral("redo"));
    operations_.append(operation);
    runPlan(action);
}

void KnowledgeSession::save() {
    if (!canSave()) return;
    ++watchRevision_;
    runPlan(PlanAction::Save);
}

bool KnowledgeSession::writeCreateContent(const QByteArray &content,
                                          QString *pathOut) {
    if (!pathOut || !planDirectorySafe_ || content.size() > kMaximumSourceBytes)
        return false;
    const QString path = planDirectory_.filePath(
        QStringLiteral("create-%1.md").arg(createRevision_));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(content) != content.size()) {
        file.close();
        file.remove();
        return false;
    }
    file.close();
    *pathOut = path;
    return true;
}

bool KnowledgeSession::parseCreate(const QJsonObject &object,
                                   const QString &expectedId,
                                   const QByteArray &expectedContent) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("noteId"),
            QStringLiteral("sourceSha256"), QStringLiteral("sourceBytes"),
            QStringLiteral("mode"), QStringLiteral("created")})) return false;
    QString schema;
    QString noteId;
    QString sourceSha;
    qint64 sourceBytes = 0;
    qint64 mode = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.create/v1")
        || !boundedString(object, QStringLiteral("noteId"),
                          kMaximumPathBytes - 1, &noteId)
        || noteId != expectedId || !validRelativeId(noteId)
        || !boundedString(object, QStringLiteral("sourceSha256"), 64,
                          &sourceSha)
        || !validSha256(sourceSha)
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &sourceBytes)
        || sourceBytes != expectedContent.size()
        || !boundedInteger(object, QStringLiteral("mode"), 384, 384, &mode)
        || !object.value(QStringLiteral("created")).isBool()
        || !object.value(QStringLiteral("created")).toBool()) return false;
    return QString::fromLatin1(QCryptographicHash::hash(
        expectedContent, QCryptographicHash::Sha256).toHex()) == sourceSha;
}

void KnowledgeSession::createNote(const QString &id,
                                  const QString &initialText) {
    if (!canCreate() || !validRelativeId(id)
        || !validEditorText(initialText, kMaximumSourceBytes)) {
        setStatus(QStringLiteral("synapse.knowledge.status.create-invalid"));
        emit noteCreated(false, id);
        return;
    }
    const QByteArray content = initialText.toUtf8();
    const quint64 revision = ++createRevision_;
    QString contentPath;
    if (!writeCreateContent(content, &contentPath)) {
        setStatus(QStringLiteral("synapse.knowledge.status.create-error"));
        emit noteCreated(false, id);
        return;
    }
    setStatus(QStringLiteral("synapse.knowledge.status.creating"));
    runJson(editorProvider_, {QStringLiteral("create"), vaultPath_, id,
            QStringLiteral("--content-file"), contentPath,
            QStringLiteral("--write"), QStringLiteral("--format"),
            QStringLiteral("json")}, 64 * 1024, 30000,
            [this, revision, id, content, contentPath](
                int exitCode, const QJsonObject &object, const QString &reason) {
        QFile::remove(contentPath);
        if (revision != createRevision_) return;
        if (exitCode == 3) {
            setStatus(QStringLiteral("synapse.knowledge.status.create-conflict"));
            emit noteCreated(false, id);
            return;
        }
        const bool valid = reason.isEmpty() && exitCode == 0
            && parseCreate(object, id, content);
        if (!valid) {
            const bool definitelyNotStarted = reason
                == QStringLiteral("start-failed");
            setStatus(definitelyNotStarted
                ? QStringLiteral("synapse.knowledge.status.create-error")
                : QStringLiteral("synapse.knowledge.status.create-uncertain"));
            emit noteCreated(false, id);
            if (!definitelyNotStarted)
                refreshIndexAfterMutation(currentNoteId_);
            return;
        }
        clearSearch();
        setStatus(QStringLiteral("synapse.knowledge.status.created"), id);
        emit noteCreated(true, id);
        refreshIndexAfterMutation(id);
    });
}

bool KnowledgeSession::parseRename(const QJsonObject &object,
                                   const QString &sourceId,
                                   const QString &destinationId) const {
    if (!exactKeys(object, {QStringLiteral("schema"),
            QStringLiteral("sourceNoteId"),
            QStringLiteral("destinationNoteId"),
            QStringLiteral("sourceSha256"),
            QStringLiteral("sourceBytes"), QStringLiteral("renamed")}))
        return false;
    QString schema;
    QString returnedSource;
    QString returnedDestination;
    QString sourceSha;
    qint64 sourceBytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.rename/v1")
        || !boundedString(object, QStringLiteral("sourceNoteId"),
                          kMaximumPathBytes - 1, &returnedSource)
        || returnedSource != sourceId || !validRelativeId(returnedSource)
        || !boundedString(object, QStringLiteral("destinationNoteId"),
                          kMaximumPathBytes - 1, &returnedDestination)
        || returnedDestination != destinationId
        || returnedDestination == returnedSource
        || !validRelativeId(returnedDestination)
        || !boundedString(object, QStringLiteral("sourceSha256"), 64,
                          &sourceSha)
        || !validSha256(sourceSha) || sourceSha != baseSha256_
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &sourceBytes)
        || sourceBytes != baseRaw_.size()
        || !object.value(QStringLiteral("renamed")).isBool()
        || !object.value(QStringLiteral("renamed")).toBool()) return false;
    return QString::fromLatin1(QCryptographicHash::hash(
        baseRaw_, QCryptographicHash::Sha256).toHex()) == sourceSha;
}

QString KnowledgeSession::backlinkTarget(const QString &kind,
                                          const QString &sourceId,
                                          const QString &destinationId) {
    if (!validRelativeId(sourceId) || !validRelativeId(destinationId)) return {};
    if (kind == QStringLiteral("wikilink") || kind == QStringLiteral("embed")) {
        QString target = destinationId;
        target.chop(3);
        return target;
    }
    if (kind != QStringLiteral("markdown") && kind != QStringLiteral("image"))
        return {};
    QStringList sourceParts = sourceId.split(QLatin1Char('/'));
    QStringList destinationParts = destinationId.split(QLatin1Char('/'));
    sourceParts.removeLast();
    int common = 0;
    while (common < sourceParts.size() && common < destinationParts.size()
           && sourceParts.at(common) == destinationParts.at(common)) common++;
    QStringList relative;
    for (int index = common; index < sourceParts.size(); ++index)
        relative.append(QStringLiteral(".."));
    for (int index = common; index < destinationParts.size(); ++index)
        relative.append(destinationParts.at(index));
    return relative.join(QLatin1Char('/'));
}

void KnowledgeSession::renameNote(const QString &destinationId) {
    beginRename(destinationId, {});
}

void KnowledgeSession::renameNoteAndBacklinks(const QString &destinationId) {
    const QString sourceId = currentNoteId_;
    if (!canRenameWithBacklinks() || !validRelativeId(destinationId)
        || destinationId == sourceId) {
        setStatus(QStringLiteral("synapse.knowledge.status.rename-invalid"));
        emit noteRenamed(false, sourceId, destinationId);
        emit backlinksRewritten(false, 0, 0);
        return;
    }
    QMap<QString, QVector<BacklinkModel::Record>> grouped;
    for (int row = 0; row < backlinks_.rowCount(); ++row) {
        const BacklinkModel::Record *record = backlinks_.recordAt(row);
        if (!record || !validRelativeId(record->source)) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-error"));
            emit noteRenamed(false, sourceId, destinationId);
            emit backlinksRewritten(false, 0, 0);
            return;
        }
        grouped[record->source].append(*record);
    }
    if (grouped.isEmpty() || grouped.size() > kMaximumBacklinkFiles) {
        setStatus(QStringLiteral("synapse.knowledge.status.backlink-plan-error"));
        emit noteRenamed(false, sourceId, destinationId);
        emit backlinksRewritten(false, 0, 0);
        return;
    }

    auto rewrite = std::make_shared<BacklinkRewriteState>();
    rewrite->revision = ++renameRevision_;
    rewrite->sourceId = sourceId;
    rewrite->destinationId = destinationId;
    for (auto iterator = grouped.cbegin(); iterator != grouped.cend(); ++iterator) {
        const int noteRow = notes_.rowForId(iterator.key());
        const NoteModel::Record *note = notes_.recordAt(noteRow);
        if (!note || note->status != QStringLiteral("parsed")
            || !validSha256(note->sourceSha256)
            || note->sourceBytes < 0 || note->sourceBytes > kMaximumSourceBytes
            || rewrite->aggregateBaseBytes > kMaximumBacklinkBytes
                                           - note->sourceBytes) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-error"));
            emit noteRenamed(false, sourceId, destinationId);
            emit backlinksRewritten(false, 0, 0);
            return;
        }
        BacklinkRewriteFileState file;
        file.sourceId = iterator.key();
        file.effectiveId = file.sourceId == sourceId
            ? destinationId : file.sourceId;
        file.baseSha256 = note->sourceSha256;
        file.baseBytes = note->sourceBytes;
        file.links = iterator.value();
        std::sort(file.links.begin(), file.links.end(),
                  [](const BacklinkModel::Record &left,
                     const BacklinkModel::Record &right) {
            return left.startByte < right.startByte;
        });
        qint64 previousEnd = -1;
        for (const BacklinkModel::Record &link : file.links) {
            if (link.startByte < 0 || link.endByte <= link.startByte
                || link.endByte > file.baseBytes
                || (previousEnd >= 0 && link.startByte < previousEnd)
                || backlinkTarget(link.kind, file.effectiveId,
                                  destinationId).isEmpty()) {
                setStatus(QStringLiteral(
                    "synapse.knowledge.status.backlink-plan-error"));
                emit noteRenamed(false, sourceId, destinationId);
                emit backlinksRewritten(false, 0, 0);
                return;
            }
            previousEnd = link.endByte;
        }
        if (rewrite->replacements > kMaximumBacklinkReplacements
                                  - file.links.size()) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-error"));
            emit noteRenamed(false, sourceId, destinationId);
            emit backlinksRewritten(false, 0, 0);
            return;
        }
        rewrite->aggregateBaseBytes += file.baseBytes;
        rewrite->replacements += file.links.size();
        rewrite->files.append(std::move(file));
    }
    if (rewrite->replacements <= 0
        || rewrite->replacements > kMaximumBacklinkReplacements) {
        setStatus(QStringLiteral("synapse.knowledge.status.backlink-plan-error"));
        emit noteRenamed(false, sourceId, destinationId);
        emit backlinksRewritten(false, 0, 0);
        return;
    }
    backlinkRewrite_ = rewrite;
    clearSearch();
    ++watchRevision_;
    setStatus(QStringLiteral("synapse.knowledge.status.backlink-planning"));
    prepareNextBacklinkFile(rewrite);
}

bool KnowledgeSession::writeDocRewritePlan(
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        QString *pathOut) const {
    if (!rewrite || !pathOut || rewrite->currentFile < 0
        || rewrite->currentFile >= rewrite->files.size()) return false;
    const BacklinkRewriteFileState &file = rewrite->files.at(
        rewrite->currentFile);
    QJsonArray operations;
    for (const BacklinkModel::Record &link : file.links) {
        QJsonObject operation;
        operation.insert(QStringLiteral("kind"), link.kind);
        operation.insert(QStringLiteral("startByte"), link.startByte);
        operation.insert(QStringLiteral("endByte"), link.endByte);
        operation.insert(QStringLiteral("heading"), link.heading);
        operation.insert(QStringLiteral("block"), link.block);
        operation.insert(QStringLiteral("label"), link.label);
        operation.insert(QStringLiteral("newTarget"),
            backlinkTarget(link.kind, file.effectiveId,
                           rewrite->destinationId));
        operations.append(operation);
    }
    QJsonObject plan;
    plan.insert(QStringLiteral("schema"),
                QStringLiteral("synapse.doc.link-rewrite-plan/v1"));
    plan.insert(QStringLiteral("sourceSha256"), file.baseSha256);
    plan.insert(QStringLiteral("operations"), operations);
    const QByteArray data = QJsonDocument(plan).toJson(QJsonDocument::Compact);
    if (data.isEmpty() || data.size() > kMaximumPlanBytes) return false;
    return writeDerivedFile(QStringLiteral("backlink-doc-%1-%2.json")
        .arg(rewrite->revision).arg(rewrite->currentFile), data, pathOut);
}

bool KnowledgeSession::parseDocRewrite(
        const QJsonObject &object,
        const std::shared_ptr<BacklinkRewriteState> &rewrite) {
    if (!rewrite || rewrite->currentFile < 0
        || rewrite->currentFile >= rewrite->files.size()
        || !exactKeys(object, {QStringLiteral("schema"),
            QStringLiteral("sourceSha256"), QStringLiteral("sourceBytes"),
            QStringLiteral("operations")})) return false;
    BacklinkRewriteFileState &file = rewrite->files[rewrite->currentFile];
    QString schema;
    QString sourceSha;
    qint64 sourceBytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.doc.link-rewrite/v1")
        || !boundedString(object, QStringLiteral("sourceSha256"), 64,
                          &sourceSha)
        || sourceSha != file.baseSha256
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &sourceBytes)
        || sourceBytes != file.baseBytes
        || !object.value(QStringLiteral("operations")).isArray()) return false;
    const QJsonArray values = object.value(QStringLiteral("operations")).toArray();
    if (values.size() != file.links.size()) return false;
    QJsonArray editorOperations;
    qint64 previousEnd = -1;
    QByteArray result = file.raw;
    for (int index = values.size() - 1; index >= 0; --index) {
        if (!values.at(index).isObject()) return false;
        const QJsonObject operation = values.at(index).toObject();
        if (!exactKeys(operation, {QStringLiteral("kind"),
                QStringLiteral("linkStartByte"), QStringLiteral("linkEndByte"),
                QStringLiteral("startByte"), QStringLiteral("endByte"),
                QStringLiteral("before"), QStringLiteral("text")})) return false;
        const BacklinkModel::Record &link = file.links.at(index);
        QString kind;
        QString before;
        QString text;
        qint64 linkStart = 0, linkEnd = 0, start = 0, end = 0;
        if (!boundedString(operation, QStringLiteral("kind"), 16, &kind)
            || kind != link.kind
            || !boundedInteger(operation, QStringLiteral("linkStartByte"), 0,
                               file.baseBytes, &linkStart)
            || !boundedInteger(operation, QStringLiteral("linkEndByte"),
                               linkStart, file.baseBytes, &linkEnd)
            || linkStart != link.startByte || linkEnd != link.endByte
            || !boundedInteger(operation, QStringLiteral("startByte"), linkStart,
                               linkEnd, &start)
            || !boundedInteger(operation, QStringLiteral("endByte"), start + 1,
                               linkEnd, &end)
            || !boundedString(operation, QStringLiteral("before"),
                              kMaximumSourceBytes, &before)
            || !boundedString(operation, QStringLiteral("text"),
                              kMaximumSourceBytes, &text)
            || !validEditorText(before, kMaximumSourceBytes)
            || !validEditorText(text, kMaximumSourceBytes)
            || !utf8Boundary(file.raw, start) || !utf8Boundary(file.raw, end))
            return false;
        const QByteArray beforeBytes = before.toUtf8();
        const QByteArray textBytes = text.toUtf8();
        if (beforeBytes.size() != end - start
            || file.raw.mid(start, end - start) != beforeBytes
            || beforeBytes == textBytes) return false;
        QJsonObject editorOperation;
        editorOperation.insert(QStringLiteral("startByte"), start);
        editorOperation.insert(QStringLiteral("endByte"), end);
        editorOperation.insert(QStringLiteral("before"), before);
        editorOperation.insert(QStringLiteral("text"), text);
        editorOperations.prepend(editorOperation);
        result.replace(start, end - start, textBytes);
    }
    for (const QJsonValue &value : editorOperations) {
        const QJsonObject operation = value.toObject();
        const qint64 start = operation.value(QStringLiteral("startByte")).toInteger();
        const qint64 end = operation.value(QStringLiteral("endByte")).toInteger();
        if (previousEnd >= 0 && start < previousEnd) return false;
        previousEnd = end;
    }
    if (result.size() > kMaximumSourceBytes
        || !validEditorText(QString::fromUtf8(result), kMaximumSourceBytes)
        || QString::fromUtf8(result).toUtf8() != result) return false;
    const QString resultSha = QString::fromLatin1(QCryptographicHash::hash(
        result, QCryptographicHash::Sha256).toHex());
    if (!validSha256(resultSha) || resultSha == file.baseSha256
        || rewrite->aggregateResultBytes > kMaximumBacklinkBytes - result.size())
        return false;
    file.editorOperations = editorOperations;
    file.resultSha256 = resultSha;
    file.resultBytes = result.size();
    rewrite->aggregateResultBytes += result.size();
    return true;
}

void KnowledgeSession::prepareNextBacklinkFile(
        const std::shared_ptr<BacklinkRewriteState> &rewrite) {
    if (!rewrite || backlinkRewrite_ != rewrite
        || rewrite->revision != renameRevision_) return;
    if (rewrite->currentFile >= rewrite->files.size()) {
        QString planPath;
        if (!writeBacklinkTransactionPlan(rewrite, &planPath)) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-error"));
            emit noteRenamed(false, rewrite->sourceId,
                             rewrite->destinationId);
            emit backlinksRewritten(false, 0, 0);
            backlinkRewrite_.reset();
            startWatcher();
            return;
        }
        rewrite->transactionPlanPath = planPath;
        beginRename(rewrite->destinationId, rewrite);
        return;
    }
    BacklinkRewriteFileState &file = rewrite->files[rewrite->currentFile];
    const QString path = sourcePath(file.sourceId);
    if (path.isEmpty()) {
        setStatus(QStringLiteral("synapse.knowledge.status.backlink-plan-error"));
        emit noteRenamed(false, rewrite->sourceId, rewrite->destinationId);
        emit backlinksRewritten(false, 0, 0);
        backlinkRewrite_.reset();
        startWatcher();
        return;
    }
    runJson(editorProvider_, {QStringLiteral("inspect"), path,
            QStringLiteral("--format"), QStringLiteral("json")},
            kMaximumJsonOutput, 15000,
            [this, rewrite, path](int exitCode, const QJsonObject &object,
                                 const QString &reason) {
        if (backlinkRewrite_ != rewrite
            || rewrite->revision != renameRevision_) return;
        BacklinkRewriteFileState &current = rewrite->files[
            rewrite->currentFile];
        QByteArray raw;
        QString sha;
        if (!reason.isEmpty() || exitCode != 0
            || !parseDocument(object, &raw, &sha)
            || sha != current.baseSha256 || raw.size() != current.baseBytes) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-conflict"));
            emit noteRenamed(false, rewrite->sourceId,
                             rewrite->destinationId);
            emit backlinksRewritten(false, 0, 0);
            backlinkRewrite_.reset();
            startWatcher();
            return;
        }
        current.raw = raw;
        QString docPlanPath;
        if (!writeDocRewritePlan(rewrite, &docPlanPath)) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-plan-error"));
            emit noteRenamed(false, rewrite->sourceId,
                             rewrite->destinationId);
            emit backlinksRewritten(false, 0, 0);
            backlinkRewrite_.reset();
            startWatcher();
            return;
        }
        runJson(docProvider_, {QStringLiteral("rewrite-links"), path,
                QStringLiteral("--plan"), docPlanPath,
                QStringLiteral("--format"), QStringLiteral("json")},
                kMaximumJsonOutput, 30000,
                [this, rewrite, docPlanPath](int docExit,
                        const QJsonObject &docObject,
                        const QString &docReason) {
            QFile::remove(docPlanPath);
            if (backlinkRewrite_ != rewrite
                || rewrite->revision != renameRevision_) return;
            if (!docReason.isEmpty() || docExit != 0
                || !parseDocRewrite(docObject, rewrite)) {
                setStatus(QStringLiteral(
                    "synapse.knowledge.status.backlink-plan-error"));
                emit noteRenamed(false, rewrite->sourceId,
                                 rewrite->destinationId);
                emit backlinksRewritten(false, 0, 0);
                backlinkRewrite_.reset();
                startWatcher();
                return;
            }
            rewrite->currentFile++;
            prepareNextBacklinkFile(rewrite);
        });
    });
}

bool KnowledgeSession::writeBacklinkTransactionPlan(
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        QString *pathOut) const {
    if (!rewrite || !pathOut || rewrite->files.isEmpty()
        || rewrite->files.size() > kMaximumBacklinkFiles
        || rewrite->replacements <= 0
        || rewrite->replacements > kMaximumBacklinkReplacements) return false;
    QVector<int> order;
    order.reserve(rewrite->files.size());
    for (int index = 0; index < rewrite->files.size(); ++index)
        order.append(index);
    std::sort(order.begin(), order.end(), [rewrite](int left, int right) {
        const QByteArray leftId = rewrite->files.at(left).effectiveId.toUtf8();
        const QByteArray rightId = rewrite->files.at(right).effectiveId.toUtf8();
        return std::strcmp(leftId.constData(), rightId.constData()) < 0;
    });
    QJsonArray files;
    QString previousId;
    for (int index : order) {
        const BacklinkRewriteFileState &file = rewrite->files.at(index);
        if (!validRelativeId(file.effectiveId) || file.effectiveId == previousId
            || !validSha256(file.baseSha256)
            || !validSha256(file.resultSha256)
            || file.editorOperations.isEmpty()) return false;
        QJsonObject item;
        item.insert(QStringLiteral("noteId"), file.effectiveId);
        item.insert(QStringLiteral("baseSha256"), file.baseSha256);
        item.insert(QStringLiteral("baseBytes"), file.baseBytes);
        item.insert(QStringLiteral("operations"), file.editorOperations);
        files.append(item);
        previousId = file.effectiveId;
    }
    QJsonObject plan;
    plan.insert(QStringLiteral("schema"),
                QStringLiteral("synapse.editor.backlink-rewrite-plan/v1"));
    plan.insert(QStringLiteral("sourceNoteId"), rewrite->sourceId);
    plan.insert(QStringLiteral("destinationNoteId"), rewrite->destinationId);
    plan.insert(QStringLiteral("files"), files);
    const QByteArray data = QJsonDocument(plan).toJson(QJsonDocument::Compact);
    if (data.isEmpty() || data.size() > kMaximumPlanBytes) return false;
    rewrite->transactionPlanSha256 = QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    return validSha256(rewrite->transactionPlanSha256)
        && writeDerivedFile(QStringLiteral("backlink-transaction-%1.json")
                            .arg(rewrite->revision), data, pathOut);
}

void KnowledgeSession::beginRename(
        const QString &destinationId,
        const std::shared_ptr<BacklinkRewriteState> &rewrite) {
    const QString sourceId = currentNoteId_;
    const bool rewriteValid = rewrite && backlinkRewrite_ == rewrite
        && rewrite->sourceId == sourceId
        && rewrite->destinationId == destinationId
        && rewrite->revision == renameRevision_
        && !rewrite->transactionPlanPath.isEmpty();
    if ((!rewrite && !canRename())
        || (rewrite && (!rewriteValid || busy_ || dirty_ || conflicted_))
        || !validRelativeId(destinationId) || destinationId == sourceId) {
        setStatus(QStringLiteral("synapse.knowledge.status.rename-invalid"));
        emit noteRenamed(false, sourceId, destinationId);
        if (rewrite) {
            QFile::remove(rewrite->transactionPlanPath);
            emit backlinksRewritten(false, 0, 0);
            backlinkRewrite_.reset();
        }
        return;
    }
    if (!rewrite) {
        clearSearch();
        ++watchRevision_;
    }
    const quint64 revision = rewrite ? rewrite->revision : ++renameRevision_;
    setStatus(QStringLiteral("synapse.knowledge.status.renaming"));
    runJson(editorProvider_, {QStringLiteral("rename"), vaultPath_, sourceId,
            destinationId, QStringLiteral("--base-sha256"), baseSha256_,
            QStringLiteral("--write"), QStringLiteral("--format"),
            QStringLiteral("json")}, 64 * 1024, 30000,
            [this, revision, sourceId, destinationId, rewrite](
                    int exitCode, const QJsonObject &object,
                    const QString &reason) {
        if (revision != renameRevision_) return;
        if (exitCode == 3) {
            setStatus(QStringLiteral("synapse.knowledge.status.rename-conflict"));
            emit noteRenamed(false, sourceId, destinationId);
            if (rewrite) {
                QFile::remove(rewrite->transactionPlanPath);
                emit backlinksRewritten(false, 0, 0);
                backlinkRewrite_.reset();
            }
            startWatcher();
            return;
        }
        const bool valid = reason.isEmpty() && exitCode == 0
            && parseRename(object, sourceId, destinationId);
        if (!valid) {
            const bool definitelyNotStarted = reason
                == QStringLiteral("start-failed");
            if (!definitelyNotStarted) setConflict();
            setStatus(definitelyNotStarted
                ? QStringLiteral("synapse.knowledge.status.rename-error")
                : QStringLiteral("synapse.knowledge.status.rename-uncertain"));
            emit noteRenamed(false, sourceId, destinationId);
            if (rewrite) {
                QFile::remove(rewrite->transactionPlanPath);
                emit backlinksRewritten(false, 0, 0);
                backlinkRewrite_.reset();
            }
            if (definitelyNotStarted) startWatcher();
            else refreshIndexAfterMutation(destinationId, sourceId);
            return;
        }
        setConflict();
        emit noteRenamed(true, sourceId, destinationId);
        if (rewrite) {
            setStatus(QStringLiteral(
                "synapse.knowledge.status.backlink-preview"));
            runBacklinkTransactionPreview(rewrite);
        } else {
            setStatus(QStringLiteral("synapse.knowledge.status.renamed"),
                      destinationId);
            refreshIndexAfterMutation(destinationId, sourceId);
        }
    });
}

bool KnowledgeSession::parseBacklinkRewrite(
        const QJsonObject &object,
        const std::shared_ptr<BacklinkRewriteState> &rewrite,
        bool expectWrite) const {
    if (!rewrite || !exactKeys(object, {QStringLiteral("schema"),
            QStringLiteral("sourceNoteId"), QStringLiteral("destinationNoteId"),
            QStringLiteral("planSha256"), QStringLiteral("files"),
            QStringLiteral("replacements"), QStringLiteral("wrote"),
            QStringLiteral("results")})) return false;
    QString schema, source, destination, planSha;
    qint64 files = 0, replacements = 0;
    bool wrote = false;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.backlink-rewrite/v1")
        || !boundedString(object, QStringLiteral("sourceNoteId"),
                          kMaximumPathBytes - 1, &source)
        || source != rewrite->sourceId
        || !boundedString(object, QStringLiteral("destinationNoteId"),
                          kMaximumPathBytes - 1, &destination)
        || destination != rewrite->destinationId
        || !boundedString(object, QStringLiteral("planSha256"), 64, &planSha)
        || planSha != rewrite->transactionPlanSha256
        || !boundedInteger(object, QStringLiteral("files"), 1,
                           kMaximumBacklinkFiles, &files)
        || files != rewrite->files.size()
        || !boundedInteger(object, QStringLiteral("replacements"), 1,
                           kMaximumBacklinkReplacements, &replacements)
        || replacements != rewrite->replacements
        || !boundedBoolean(object, QStringLiteral("wrote"), &wrote)
        || wrote != expectWrite
        || !object.value(QStringLiteral("results")).isArray()) return false;
    const QJsonArray values = object.value(QStringLiteral("results")).toArray();
    if (values.size() != files) return false;
    QSet<QString> seen;
    QString previousId;
    qint64 observedReplacements = 0;
    for (const QJsonValue &value : values) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("noteId"),
                QStringLiteral("baseSha256"), QStringLiteral("resultSha256"),
                QStringLiteral("baseBytes"), QStringLiteral("resultBytes"),
                QStringLiteral("replacements")})) return false;
        QString id, baseSha, resultSha;
        qint64 baseBytes = 0, resultBytes = 0, itemReplacements = 0;
        if (!boundedString(item, QStringLiteral("noteId"),
                           kMaximumPathBytes - 1, &id)
            || !validRelativeId(id) || seen.contains(id)
            || (!previousId.isEmpty()
                && std::strcmp(id.toUtf8().constData(),
                               previousId.toUtf8().constData()) <= 0)
            || !boundedString(item, QStringLiteral("baseSha256"), 64, &baseSha)
            || !boundedString(item, QStringLiteral("resultSha256"), 64,
                              &resultSha)
            || !validSha256(baseSha) || !validSha256(resultSha)
            || !boundedInteger(item, QStringLiteral("baseBytes"), 0,
                               kMaximumSourceBytes, &baseBytes)
            || !boundedInteger(item, QStringLiteral("resultBytes"), 0,
                               kMaximumSourceBytes, &resultBytes)
            || !boundedInteger(item, QStringLiteral("replacements"), 1,
                               kMaximumBacklinkReplacements,
                               &itemReplacements)) return false;
        const BacklinkRewriteFileState *expected = nullptr;
        for (const BacklinkRewriteFileState &file : rewrite->files)
            if (file.effectiveId == id) { expected = &file; break; }
        if (!expected || baseSha != expected->baseSha256
            || resultSha != expected->resultSha256
            || baseBytes != expected->baseBytes
            || resultBytes != expected->resultBytes
            || itemReplacements != expected->editorOperations.size()) return false;
        seen.insert(id);
        previousId = id;
        observedReplacements += itemReplacements;
    }
    return observedReplacements == replacements;
}

void KnowledgeSession::runBacklinkTransactionPreview(
        const std::shared_ptr<BacklinkRewriteState> &rewrite) {
    if (!rewrite || backlinkRewrite_ != rewrite
        || rewrite->revision != renameRevision_) return;
    const QStringList previewArguments = {QStringLiteral("rewrite-backlinks"),
        vaultPath_, QStringLiteral("--plan"), rewrite->transactionPlanPath,
        QStringLiteral("--format"), QStringLiteral("json")};
    runJson(editorProvider_, previewArguments, kMaximumJsonOutput, 30000,
            [this, rewrite, previewArguments](int exitCode,
                    const QJsonObject &object, const QString &reason) {
        if (backlinkRewrite_ != rewrite
            || rewrite->revision != renameRevision_) return;
        if (exitCode == 3 || !reason.isEmpty() || exitCode != 0
            || !parseBacklinkRewrite(object, rewrite, false)) {
            QFile::remove(rewrite->transactionPlanPath);
            setStatus(exitCode == 3
                ? QStringLiteral("synapse.knowledge.status.backlink-conflict")
                : QStringLiteral("synapse.knowledge.status.backlink-error"));
            emit backlinksRewritten(false, rewrite->files.size(),
                                     rewrite->replacements);
            backlinkRewrite_.reset();
            refreshIndexAfterMutation(rewrite->destinationId,
                                      rewrite->sourceId);
            return;
        }
        QStringList writeArguments = previewArguments;
        writeArguments.insert(writeArguments.size() - 2,
                              QStringLiteral("--write"));
        setStatus(QStringLiteral("synapse.knowledge.status.backlink-writing"));
        runJson(editorProvider_, writeArguments, kMaximumJsonOutput, 120000,
                [this, rewrite](int writeExit, const QJsonObject &writeObject,
                                const QString &writeReason) {
            QFile::remove(rewrite->transactionPlanPath);
            if (backlinkRewrite_ != rewrite
                || rewrite->revision != renameRevision_) return;
            const bool valid = writeReason.isEmpty() && writeExit == 0
                && parseBacklinkRewrite(writeObject, rewrite, true);
            if (valid) {
                setStatus(QStringLiteral(
                    "synapse.knowledge.status.renamed-backlinks"),
                    rewrite->destinationId);
                emit backlinksRewritten(true, rewrite->files.size(),
                                         rewrite->replacements);
            } else {
                setStatus(writeExit == 3
                    ? QStringLiteral(
                        "synapse.knowledge.status.backlink-conflict")
                    : QStringLiteral(
                        "synapse.knowledge.status.backlink-uncertain"));
                emit backlinksRewritten(false, rewrite->files.size(),
                                         rewrite->replacements);
            }
            const QString destination = rewrite->destinationId;
            const QString source = rewrite->sourceId;
            backlinkRewrite_.reset();
            refreshIndexAfterMutation(destination, source);
        });
    });
}

bool KnowledgeSession::prepareAttachmentSource(
        const QString &sourcePath, quint64 revision,
        QString *temporaryPath, QString *sourceSha256,
        qint64 *sourceBytes) const {
    if (!temporaryPath || !sourceSha256 || !sourceBytes || !planDirectorySafe_
        || sourcePath.isEmpty() || sourcePath.contains(QChar::Null)
        || sourcePath.toUtf8().size() >= kMaximumPathBytes) return false;
    const QFileInfo information(sourcePath);
    if (!information.isAbsolute() || information.isSymLink()
        || !information.isFile() || information.size() < 0
        || information.size() > kMaximumAttachmentBytes) return false;

    QFile source(sourcePath);
    const QString destinationPath = planDirectory_.filePath(
        QStringLiteral("attachment-%1.source").arg(revision));
    QFile destination(destinationPath);
    if (!source.open(QIODevice::ReadOnly)
        || !destination.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || !destination.setPermissions(QFileDevice::ReadOwner
                                       | QFileDevice::WriteOwner)) {
        source.close();
        destination.close();
        destination.remove();
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 total = 0;
    bool valid = true;
    while (!source.atEnd()) {
        const QByteArray block = source.read(1024 * 1024);
        if (block.isEmpty() && source.error() != QFileDevice::NoError) {
            valid = false;
            break;
        }
        if (block.isEmpty()) break;
        total += block.size();
        if (total > kMaximumAttachmentBytes
            || destination.write(block) != block.size()) {
            valid = false;
            break;
        }
        hash.addData(block);
    }
    if (source.error() != QFileDevice::NoError || total != information.size()
        || !destination.flush()) valid = false;
    source.close();
    destination.close();
    if (!valid) {
        destination.remove();
        return false;
    }
    *sourceSha256 = QString::fromLatin1(hash.result().toHex());
    if (!validSha256(*sourceSha256)) {
        QFile::remove(destinationPath);
        return false;
    }
    *temporaryPath = destinationPath;
    *sourceBytes = total;
    return true;
}

bool KnowledgeSession::parseAttachment(
        const QJsonObject &object, const QString &destinationId,
        const QString &sourceSha256, qint64 sourceBytes,
        const QString &collision, bool writeResult,
        bool *imported, bool *deduplicated) const {
    if (!imported || !deduplicated
        || !exactKeys(object, {QStringLiteral("schema"),
            QStringLiteral("attachmentId"), QStringLiteral("sourceSha256"),
            QStringLiteral("sourceBytes"), QStringLiteral("mode"),
            QStringLiteral("collision"), QStringLiteral("imported"),
            QStringLiteral("deduplicated")})) return false;
    QString schema;
    QString returnedId;
    QString returnedSha;
    QString returnedCollision;
    qint64 returnedBytes = 0;
    qint64 mode = 0;
    bool wasImported = false;
    bool wasDeduplicated = false;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.attachment-import/v1")
        || !boundedString(object, QStringLiteral("attachmentId"),
                          kMaximumPathBytes - 1, &returnedId)
        || returnedId != destinationId || !validAttachmentId(returnedId)
        || !boundedString(object, QStringLiteral("sourceSha256"), 64,
                          &returnedSha)
        || returnedSha != sourceSha256 || !validSha256(returnedSha)
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumAttachmentBytes, &returnedBytes)
        || returnedBytes != sourceBytes
        || !boundedInteger(object, QStringLiteral("mode"), 384, 384, &mode)
        || !boundedString(object, QStringLiteral("collision"), 16,
                          &returnedCollision)
        || returnedCollision != collision
        || !boundedBoolean(object, QStringLiteral("imported"), &wasImported)
        || !boundedBoolean(object, QStringLiteral("deduplicated"),
                           &wasDeduplicated)
        || (wasImported && wasDeduplicated)) return false;
    if (writeResult) {
        if (collision == QStringLiteral("fail")) {
            if (!wasImported || wasDeduplicated) return false;
        } else if (wasImported == wasDeduplicated) return false;
    } else if (wasImported
               || (wasDeduplicated
                   && collision != QStringLiteral("deduplicate"))) return false;
    *imported = wasImported;
    *deduplicated = wasDeduplicated;
    return true;
}

void KnowledgeSession::reconcileAttachment(
        quint64 revision, const QString &temporaryPath,
        const QString &destinationId, const QString &sourceSha256,
        qint64 sourceBytes) {
    runJson(editorProvider_, {QStringLiteral("import-attachment"), vaultPath_,
            destinationId, QStringLiteral("--source-file"), temporaryPath,
            QStringLiteral("--source-sha256"), sourceSha256,
            QStringLiteral("--collision"), QStringLiteral("deduplicate"),
            QStringLiteral("--format"), QStringLiteral("json")},
            64 * 1024, 30000,
            [this, revision, temporaryPath, destinationId,
             sourceSha256, sourceBytes](int exitCode,
                    const QJsonObject &object, const QString &reason) {
        QFile::remove(temporaryPath);
        if (revision != attachmentRevision_) return;
        bool imported = false;
        bool deduplicated = false;
        const bool present = reason.isEmpty() && exitCode == 0
            && parseAttachment(object, destinationId, sourceSha256, sourceBytes,
                               QStringLiteral("deduplicate"), false,
                               &imported, &deduplicated)
            && !imported && deduplicated;
        setStatus(present
            ? QStringLiteral("synapse.knowledge.status.attachment-reconciled")
            : QStringLiteral("synapse.knowledge.status.attachment-uncertain"),
            destinationId);
        emit attachmentImported(false, destinationId, present);
    });
}

void KnowledgeSession::importAttachment(const QString &sourcePath,
                                        const QString &destinationId,
                                        bool deduplicate) {
    if (!canImportAttachment() || !validAttachmentId(destinationId)) {
        setStatus(QStringLiteral("synapse.knowledge.status.attachment-invalid"));
        emit attachmentImported(false, destinationId, false);
        return;
    }
    const quint64 revision = ++attachmentRevision_;
    QString temporaryPath;
    QString sourceSha256;
    qint64 sourceBytes = 0;
    if (!prepareAttachmentSource(sourcePath, revision, &temporaryPath,
                                 &sourceSha256, &sourceBytes)) {
        setStatus(QStringLiteral("synapse.knowledge.status.attachment-invalid"));
        emit attachmentImported(false, destinationId, false);
        return;
    }
    const QString collision = deduplicate ? QStringLiteral("deduplicate")
                                          : QStringLiteral("fail");
    const QStringList previewArguments = {QStringLiteral("import-attachment"),
        vaultPath_, destinationId, QStringLiteral("--source-file"), temporaryPath,
        QStringLiteral("--source-sha256"), sourceSha256,
        QStringLiteral("--collision"), collision,
        QStringLiteral("--format"), QStringLiteral("json")};
    setStatus(QStringLiteral("synapse.knowledge.status.attachment-importing"),
              destinationId);
    runJson(editorProvider_, previewArguments, 64 * 1024, 30000,
            [this, revision, temporaryPath, destinationId, sourceSha256,
             sourceBytes, collision, previewArguments](
                    int exitCode, const QJsonObject &object,
                    const QString &reason) {
        if (revision != attachmentRevision_) {
            QFile::remove(temporaryPath);
            return;
        }
        if (exitCode == 3) {
            QFile::remove(temporaryPath);
            setStatus(QStringLiteral(
                "synapse.knowledge.status.attachment-conflict"), destinationId);
            emit attachmentImported(false, destinationId, false);
            return;
        }
        bool imported = false;
        bool deduplicated = false;
        if (!reason.isEmpty() || exitCode != 0
            || !parseAttachment(object, destinationId, sourceSha256, sourceBytes,
                                collision, false, &imported, &deduplicated)) {
            QFile::remove(temporaryPath);
            setStatus(QStringLiteral("synapse.knowledge.status.attachment-error"),
                      destinationId);
            emit attachmentImported(false, destinationId, false);
            return;
        }
        if (deduplicated) {
            QFile::remove(temporaryPath);
            setStatus(QStringLiteral(
                "synapse.knowledge.status.attachment-deduplicated"),
                destinationId);
            emit attachmentImported(true, destinationId, true);
            return;
        }
        QStringList writeArguments = previewArguments;
        writeArguments.insert(writeArguments.size() - 2,
                              QStringLiteral("--write"));
        runJson(editorProvider_, writeArguments, 64 * 1024, 30000,
                [this, revision, temporaryPath, destinationId, sourceSha256,
                 sourceBytes, collision](int writeExitCode,
                        const QJsonObject &writeObject,
                        const QString &writeReason) {
            if (revision != attachmentRevision_) {
                QFile::remove(temporaryPath);
                return;
            }
            if (writeExitCode == 3) {
                QFile::remove(temporaryPath);
                setStatus(QStringLiteral(
                    "synapse.knowledge.status.attachment-conflict"),
                    destinationId);
                emit attachmentImported(false, destinationId, false);
                return;
            }
            bool wasImported = false;
            bool wasDeduplicated = false;
            const bool valid = writeReason.isEmpty() && writeExitCode == 0
                && parseAttachment(writeObject, destinationId, sourceSha256,
                                   sourceBytes, collision, true,
                                   &wasImported, &wasDeduplicated);
            if (valid) {
                QFile::remove(temporaryPath);
                setStatus(wasDeduplicated
                    ? QStringLiteral(
                        "synapse.knowledge.status.attachment-deduplicated")
                    : QStringLiteral(
                        "synapse.knowledge.status.attachment-imported"),
                    destinationId);
                emit attachmentImported(true, destinationId, wasDeduplicated);
                return;
            }
            if (writeReason == QStringLiteral("start-failed")) {
                QFile::remove(temporaryPath);
                setStatus(QStringLiteral(
                    "synapse.knowledge.status.attachment-error"), destinationId);
                emit attachmentImported(false, destinationId, false);
                return;
            }
            setStatus(QStringLiteral(
                "synapse.knowledge.status.attachment-uncertain"), destinationId);
            reconcileAttachment(revision, temporaryPath, destinationId,
                                sourceSha256, sourceBytes);
        });
    });
}

void KnowledgeSession::reload() {
    if (currentNoteId_.isEmpty() || busy_) return;
    loadNotes(currentNoteId_, false);
}

bool KnowledgeSession::writePlanFile(QString *pathOut) {
    if (!planDirectorySafe_ || operations_.isEmpty()
        || operations_.size() > kMaximumOperations) return false;
    QJsonObject plan;
    plan.insert(QStringLiteral("schema"), QStringLiteral("synapse.editor.plan/v1"));
    plan.insert(QStringLiteral("baseSha256"), baseSha256_);
    plan.insert(QStringLiteral("operations"), operations_);
    const QByteArray data = QJsonDocument(plan).toJson(QJsonDocument::Compact);
    if (data.size() > kMaximumPlanBytes) return false;
    const QString path = planDirectory_.filePath(QStringLiteral("plan.json"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(data) != data.size()) {
        file.close();
        file.remove();
        return false;
    }
    file.close();
    *pathOut = path;
    return true;
}

void KnowledgeSession::runPlan(PlanAction action) {
    QString planPath;
    if (!writePlanFile(&planPath)) {
        if (action != PlanAction::Save && !operations_.isEmpty()) operations_.removeLast();
        setStatus(QStringLiteral("synapse.knowledge.status.edit-rejected"));
        emit documentChanged(displayText_);
        emit operationFinished(false);
        return;
    }
    const bool write = action == PlanAction::Save;
    const QString path = sourcePath(currentNoteId_);
    QStringList arguments = {QStringLiteral("apply"), path, QStringLiteral("--plan"),
                             planPath};
    if (write) arguments.append(QStringLiteral("--write"));
    arguments.append({QStringLiteral("--format"), QStringLiteral("json")});
    runJson(editorProvider_, arguments, kMaximumJsonOutput, write ? 30000 : 15000,
            [this, action, write](int exitCode, const QJsonObject &object,
                                 const QString &reason) {
        QByteArray raw;
        QString sha;
        bool changed = false;
        bool wrote = false;
        int undoDepth = 0;
        int redoDepth = 0;
        if (exitCode == 3) {
            if (action != PlanAction::Save && !operations_.isEmpty())
                operations_.removeLast();
            setConflict();
            emit operationFinished(false);
            return;
        }
        if (!reason.isEmpty() || exitCode != 0
            || !parseResult(object, write, &raw, &sha, &changed, &wrote,
                            &undoDepth, &redoDepth)) {
            if (action == PlanAction::Save) setConflict();
            else if (!operations_.isEmpty()) operations_.removeLast();
            if (action != PlanAction::Save)
                setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit documentChanged(displayText_);
            emit operationFinished(false);
            return;
        }
        const SourceProjection projection = projectEditorSource(raw);
        if (!projection.valid) {
            if (action == PlanAction::Save) setConflict();
            else if (!operations_.isEmpty()) operations_.removeLast();
            if (action != PlanAction::Save)
                setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit documentChanged(displayText_);
            emit operationFinished(false);
            return;
        }
        currentRaw_ = raw;
        currentSha256_ = sha;
        displayText_ = projection.text;
        undoDepth_ = undoDepth;
        redoDepth_ = redoDepth;
        dirty_ = changed;
        if (write) {
            if (!wrote) {
                setStatus(QStringLiteral("synapse.knowledge.status.save-failed"));
                emit operationFinished(false);
                return;
            }
            baseRaw_ = currentRaw_;
            baseSha256_ = currentSha256_;
            operations_ = QJsonArray();
            undoDepth_ = 0;
            redoDepth_ = 0;
            dirty_ = false;
            conflicted_ = false;
            setStatus(QStringLiteral("synapse.knowledge.status.saved"));
            startWatcher();
            refreshIndexAfterMutation(currentNoteId_);
        } else if (conflicted_) {
            setStatus(QStringLiteral("synapse.knowledge.status.external-conflict"));
        } else {
            setStatus(changed ? QStringLiteral("synapse.knowledge.status.modified")
                              : QStringLiteral("synapse.knowledge.status.ready"));
        }
        emit documentChanged(displayText_);
        emit stateChanged();
        requestPreview();
        emit operationFinished(true);
    });
}

bool KnowledgeSession::parseResult(const QJsonObject &object, bool expectWrite,
                                   QByteArray *rawOut, QString *shaOut,
                                   bool *changedOut, bool *wroteOut,
                                   int *undoDepthOut, int *redoDepthOut) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("baseSha256"),
            QStringLiteral("resultSha256"), QStringLiteral("baseBytes"),
            QStringLiteral("resultBytes"), QStringLiteral("changed"),
            QStringLiteral("wrote"), QStringLiteral("summary"),
            QStringLiteral("text")})) return false;
    QString schema;
    QString baseSha;
    QString resultSha;
    QString text;
    qint64 baseBytes = 0;
    qint64 resultBytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.result/v1")
        || !boundedString(object, QStringLiteral("baseSha256"), 64, &baseSha)
        || baseSha != baseSha256_
        || !boundedString(object, QStringLiteral("resultSha256"), 64, &resultSha)
        || !validSha256(resultSha)
        || !boundedInteger(object, QStringLiteral("baseBytes"), 0,
                           kMaximumSourceBytes, &baseBytes)
        || baseBytes != baseRaw_.size()
        || !boundedInteger(object, QStringLiteral("resultBytes"), 0,
                           kMaximumSourceBytes, &resultBytes)
        || !object.value(QStringLiteral("changed")).isBool()
        || !object.value(QStringLiteral("wrote")).isBool()
        || !object.value(QStringLiteral("summary")).isObject()
        || !boundedString(object, QStringLiteral("text"), kMaximumSourceBytes, &text)
        || !validEditorText(text, kMaximumSourceBytes)) return false;
    const QByteArray raw = text.toUtf8();
    if (raw.size() != resultBytes
        || QString::fromLatin1(QCryptographicHash::hash(raw,
                QCryptographicHash::Sha256).toHex()) != resultSha) return false;
    const bool changed = object.value(QStringLiteral("changed")).toBool();
    const bool wrote = object.value(QStringLiteral("wrote")).toBool();
    if (changed != (resultSha != baseSha256_) || (!expectWrite && wrote)
        || (expectWrite && changed && !wrote)) return false;

    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("operations"),
            QStringLiteral("replacements"), QStringLiteral("undos"),
            QStringLiteral("redos"), QStringLiteral("undoDepth"),
            QStringLiteral("redoDepth")})) return false;
    qint64 operationCount = 0;
    qint64 replacementCount = 0;
    qint64 undoCount = 0;
    qint64 redoCount = 0;
    qint64 undoDepth = 0;
    qint64 redoDepth = 0;
    if (!boundedInteger(summary, QStringLiteral("operations"), 0,
                         kMaximumOperations, &operationCount)
        || operationCount != operations_.size()
        || !boundedInteger(summary, QStringLiteral("replacements"), 0,
                           kMaximumOperations, &replacementCount)
        || !boundedInteger(summary, QStringLiteral("undos"), 0,
                           kMaximumOperations, &undoCount)
        || !boundedInteger(summary, QStringLiteral("redos"), 0,
                           kMaximumOperations, &redoCount)
        || !boundedInteger(summary, QStringLiteral("undoDepth"), 0,
                           kMaximumOperations, &undoDepth)
        || !boundedInteger(summary, QStringLiteral("redoDepth"), 0,
                           kMaximumOperations, &redoDepth)
        || replacementCount + undoCount + redoCount != operationCount) return false;
    qint64 expectedReplacements = 0;
    qint64 expectedUndos = 0;
    qint64 expectedRedos = 0;
    for (const QJsonValue &value : operations_) {
        if (!value.isObject()) return false;
        const QString op = value.toObject().value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("replace")) expectedReplacements++;
        else if (op == QStringLiteral("undo")) expectedUndos++;
        else if (op == QStringLiteral("redo")) expectedRedos++;
        else return false;
    }
    if (replacementCount != expectedReplacements || undoCount != expectedUndos
        || redoCount != expectedRedos) return false;
    *rawOut = raw;
    *shaOut = resultSha;
    *changedOut = changed;
    *wroteOut = wrote;
    *undoDepthOut = static_cast<int>(undoDepth);
    *redoDepthOut = static_cast<int>(redoDepth);
    return true;
}

void KnowledgeSession::refreshIndexAfterMutation(const QString &retainedNote,
                                                 const QString &fallbackNote) {
    runJson(knowledgeProvider_, {QStringLiteral("index"), vaultPath_,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, 1024 * 1024, 120000,
            [this, retainedNote, fallbackNote](
                    int exitCode, const QJsonObject &object,
                    const QString &reason) {
        QString schema;
        QString sha;
        if (!reason.isEmpty() || exitCode != 0
            || !exactKeys(object, {QStringLiteral("schema"),
                    QStringLiteral("vaultSha256"), QStringLiteral("summary")})
            || !boundedString(object, QStringLiteral("schema"), 96, &schema)
            || schema != QStringLiteral("synapse.knowledge.index/v1")
            || !boundedString(object, QStringLiteral("vaultSha256"), 64, &sha)
            || !validSha256(sha)
            || !object.value(QStringLiteral("summary")).isObject()) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
        if (!exactKeys(summary, {QStringLiteral("notes"), QStringLiteral("sourceBytes"),
                QStringLiteral("refreshedNotes"), QStringLiteral("reusedNotes"),
                QStringLiteral("removedNotes"), QStringLiteral("invalidNotes")})) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        qint64 notes = 0;
        qint64 bytes = 0;
        qint64 refreshed = 0;
        qint64 reused = 0;
        qint64 removed = 0;
        qint64 invalid = 0;
        if (!boundedInteger(summary, QStringLiteral("notes"), 0, kMaximumNotes, &notes)
            || !boundedInteger(summary, QStringLiteral("sourceBytes"), 0,
                               512LL * 1024LL * 1024LL, &bytes)
            || !boundedInteger(summary, QStringLiteral("refreshedNotes"), 0,
                               kMaximumNotes, &refreshed)
            || !boundedInteger(summary, QStringLiteral("reusedNotes"), 0,
                               kMaximumNotes, &reused)
            || !boundedInteger(summary, QStringLiteral("removedNotes"), 0,
                               kMaximumNotes, &removed)
            || !boundedInteger(summary, QStringLiteral("invalidNotes"), 0,
                               kMaximumNotes, &invalid)
            || refreshed + reused != notes || invalid > notes) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        emit indexRefreshed(static_cast<int>(refreshed), static_cast<int>(reused));
        loadNotes(retainedNote, false, fallbackNote);
    });
}

void KnowledgeSession::startWatcher() {
    if (currentNoteId_.isEmpty() || conflicted_) return;
    const quint64 revision = ++watchRevision_;
    const QString id = currentNoteId_;
    const QString sha = baseSha256_;
    const QString path = sourcePath(id);
    runJson(editorProvider_, {QStringLiteral("watch"), path,
            QStringLiteral("--base-sha256"), sha, QStringLiteral("--timeout-ms"),
            QStringLiteral("1000"), QStringLiteral("--format"),
            QStringLiteral("json")}, 16 * 1024, 3000,
            [this, revision, id, sha](int exitCode, const QJsonObject &object,
                                     const QString &reason) {
        if (revision != watchRevision_ || id != currentNoteId_
            || sha != baseSha256_) return;
        bool changed = false;
        if (!reason.isEmpty() || exitCode != 0 || !parseWatch(object, &changed)) {
            setConflict();
            return;
        }
        if (changed) setConflict();
        else QTimer::singleShot(0, this, [this, revision]() {
            if (revision == watchRevision_) startWatcher();
        });
    }, false);
}

bool KnowledgeSession::parseWatch(const QJsonObject &object, bool *changed) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("baseSha256"),
            QStringLiteral("timeoutMs"), QStringLiteral("changed")})) return false;
    QString schema;
    QString sha;
    qint64 timeout = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.watch/v1")
        || !boundedString(object, QStringLiteral("baseSha256"), 64, &sha)
        || sha != baseSha256_
        || !boundedInteger(object, QStringLiteral("timeoutMs"), 1000, 1000, &timeout)
        || !object.value(QStringLiteral("changed")).isBool()) return false;
    *changed = object.value(QStringLiteral("changed")).toBool();
    return true;
}

void KnowledgeSession::setConflict() {
    ++watchRevision_;
    if (conflicted_) return;
    conflicted_ = true;
    setStatus(QStringLiteral("synapse.knowledge.status.external-conflict"));
    emit stateChanged();
}

void KnowledgeSession::setBusy(bool value) {
    if (busy_ == value) return;
    busy_ = value;
    emit stateChanged();
}

void KnowledgeSession::setStatus(const QString &messageId, const QString &argument) {
    statusMessageId_ = messageId;
    statusArgument_ = argument;
    emit statusChanged();
}

QString KnowledgeSession::sourcePath(const QString &id) const {
    if (vaultPath_.isEmpty() || !validRelativeId(id)) return {};
    const QString candidate = QDir::cleanPath(QDir(vaultPath_).absoluteFilePath(id));
    const QString prefix = vaultPath_ == QStringLiteral("/")
        ? QStringLiteral("/") : vaultPath_ + QLatin1Char('/');
    if (!candidate.startsWith(prefix) || candidate.toUtf8().size() >= kMaximumPathBytes)
        return {};
    return candidate;
}

bool KnowledgeSession::validRelativeId(const QString &id) {
    const QByteArray encoded = id.toUtf8();
    if (id.isEmpty() || id.startsWith(QLatin1Char('/')) || id.contains(QChar::Null)
        || encoded.size() >= kMaximumPathBytes || QString::fromUtf8(encoded) != id)
        return false;
    for (const QChar character : id) {
        const ushort value = character.unicode();
        if (value < 0x20U || value == 0x7fU) return false;
    }
    const QStringList parts = id.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if (parts.isEmpty() || parts.size() > 64) return false;
    for (const QString &part : parts)
        if (part.isEmpty() || part.startsWith(QLatin1Char('.'))
            || part == QStringLiteral("..")) return false;
    return parts.last().size() > 3
        && parts.last().endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
}

bool KnowledgeSession::validAttachmentId(const QString &id) {
    const QByteArray encoded = id.toUtf8();
    if (id.isEmpty() || id.startsWith(QLatin1Char('/')) || id.contains(QChar::Null)
        || encoded.size() >= kMaximumPathBytes || QString::fromUtf8(encoded) != id)
        return false;
    for (const QChar character : id) {
        const ushort value = character.unicode();
        if (value < 0x20U || value == 0x7fU) return false;
    }
    const QStringList parts = id.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if (parts.isEmpty() || parts.size() > 64) return false;
    for (const QString &part : parts)
        if (part.isEmpty() || part.startsWith(QLatin1Char('.'))
            || part == QStringLiteral("..")) return false;
    return !parts.last().endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
}

bool KnowledgeSession::validSha256(const QString &value) {
    static const QRegularExpression expression(QStringLiteral("^[0-9a-f]{64}$"));
    return expression.match(value).hasMatch();
}

bool KnowledgeSession::exactKeys(const QJsonObject &object, const QStringList &keys) {
    QSet<QString> expected(keys.begin(), keys.end());
    QSet<QString> actual;
    for (auto iterator = object.begin(); iterator != object.end(); ++iterator)
        actual.insert(iterator.key());
    return actual == expected;
}
