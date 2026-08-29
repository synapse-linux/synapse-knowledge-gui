// SPDX-License-Identifier: GPL-3.0-or-later
#include "models.h"

#include <utility>

NoteModel::NoteModel(QObject *parent) : QAbstractListModel(parent) {}

int NoteModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : records_.size();
}

QVariant NoteModel::data(const QModelIndex &index, int role) const {
    const Record *record = recordAt(index.row());
    if (!record || index.column() != 0) return {};
    switch (role) {
    case Qt::DisplayRole:
        return record->title.isEmpty() ? record->id
            : record->title + QStringLiteral("  ·  ") + record->id;
    case Qt::ToolTipRole:
        return record->id;
    case IdRole:
        return record->id;
    case TitleRole:
        return record->title;
    case StatusRole:
        return record->status;
    case SourceSha256Role:
        return record->sourceSha256;
    case SourceBytesRole:
        return record->sourceBytes;
    case AliasesRole:
        return record->aliases;
    case TagsRole:
        return record->tags;
    default:
        return {};
    }
}

QHash<int, QByteArray> NoteModel::roleNames() const {
    return {{IdRole, "id"}, {TitleRole, "title"}, {StatusRole, "status"},
            {SourceSha256Role, "sourceSha256"}, {SourceBytesRole, "sourceBytes"},
            {AliasesRole, "aliases"}, {TagsRole, "tags"}};
}

void NoteModel::replace(QVector<Record> records) {
    beginResetModel();
    records_ = std::move(records);
    endResetModel();
}

const NoteModel::Record *NoteModel::recordAt(int row) const {
    return row >= 0 && row < records_.size() ? &records_.at(row) : nullptr;
}

int NoteModel::rowForId(const QString &id) const {
    for (int row = 0; row < records_.size(); ++row)
        if (records_.at(row).id == id) return row;
    return -1;
}

SearchResultModel::SearchResultModel(QObject *parent) : QAbstractListModel(parent) {}

int SearchResultModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : records_.size();
}

QVariant SearchResultModel::data(const QModelIndex &index, int role) const {
    const Record *record = recordAt(index.row());
    if (!record || index.column() != 0) return {};
    switch (role) {
    case Qt::DisplayRole: {
        const QString heading = record->title.isEmpty() ? record->id
            : record->title + QStringLiteral("  ·  ") + record->id;
        return record->snippet.isEmpty() ? heading
            : heading + QLatin1Char('\n') + record->snippet.simplified();
    }
    case Qt::ToolTipRole:
        return record->id;
    case IdRole:
        return record->id;
    case TitleRole:
        return record->title;
    case StatusRole:
        return record->status;
    case SourceSha256Role:
        return record->sourceSha256;
    case SourceBytesRole:
        return record->sourceBytes;
    case RankRole:
        return record->rank;
    case SnippetRole:
        return record->snippet;
    case SnippetStartByteRole:
        return record->snippetStartByte;
    case SnippetEndByteRole:
        return record->snippetEndByte;
    case MatchStartByteRole:
        return record->matchStartByte;
    case MatchEndByteRole:
        return record->matchEndByte;
    default:
        return {};
    }
}

QHash<int, QByteArray> SearchResultModel::roleNames() const {
    return {{IdRole, "id"}, {TitleRole, "title"}, {StatusRole, "status"},
            {SourceSha256Role, "sourceSha256"}, {SourceBytesRole, "sourceBytes"},
            {RankRole, "rank"}, {SnippetRole, "snippet"},
            {SnippetStartByteRole, "snippetStartByte"},
            {SnippetEndByteRole, "snippetEndByte"},
            {MatchStartByteRole, "matchStartByte"},
            {MatchEndByteRole, "matchEndByte"}};
}

void SearchResultModel::replace(QVector<Record> records) {
    beginResetModel();
    records_ = std::move(records);
    endResetModel();
}

void SearchResultModel::clear() { replace({}); }

const SearchResultModel::Record *SearchResultModel::recordAt(int row) const {
    return row >= 0 && row < records_.size() ? &records_.at(row) : nullptr;
}

int SearchResultModel::rowForId(const QString &id) const {
    for (int row = 0; row < records_.size(); ++row)
        if (records_.at(row).id == id) return row;
    return -1;
}

BacklinkModel::BacklinkModel(QObject *parent) : QAbstractListModel(parent) {}

int BacklinkModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : records_.size();
}

QVariant BacklinkModel::data(const QModelIndex &index, int role) const {
    const Record *record = recordAt(index.row());
    if (!record || index.column() != 0) return {};
    switch (role) {
    case Qt::DisplayRole:
        return record->label.isEmpty() ? record->source
                                       : record->source + QStringLiteral(" — ") + record->label;
    case Qt::ToolTipRole:
        return record->source;
    case SourceRole:
        return record->source;
    case KindRole:
        return record->kind;
    case HeadingRole:
        return record->heading;
    case BlockRole:
        return record->block;
    case LabelRole:
        return record->label;
    case StartByteRole:
        return record->startByte;
    case EndByteRole:
        return record->endByte;
    default:
        return {};
    }
}

QHash<int, QByteArray> BacklinkModel::roleNames() const {
    return {{SourceRole, "source"}, {KindRole, "kind"}, {HeadingRole, "heading"},
            {BlockRole, "block"}, {LabelRole, "label"},
            {StartByteRole, "startByte"}, {EndByteRole, "endByte"}};
}

void BacklinkModel::replace(QVector<Record> records) {
    beginResetModel();
    records_ = std::move(records);
    endResetModel();
}

const BacklinkModel::Record *BacklinkModel::recordAt(int row) const {
    return row >= 0 && row < records_.size() ? &records_.at(row) : nullptr;
}
