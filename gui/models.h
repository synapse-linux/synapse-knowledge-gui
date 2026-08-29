// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_MODELS_H
#define SYNAPSE_KNOWLEDGE_GUI_MODELS_H

#include <QAbstractListModel>
#include <QStringList>
#include <QVector>

class NoteModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        StatusRole,
        SourceSha256Role,
        SourceBytesRole,
        AliasesRole,
        TagsRole
    };

    struct Record {
        QString id;
        QString title;
        QString status;
        QString sourceSha256;
        qint64 sourceBytes = 0;
        QStringList aliases;
        QStringList tags;
    };

    explicit NoteModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void replace(QVector<Record> records);
    const Record *recordAt(int row) const;
    int rowForId(const QString &id) const;

private:
    QVector<Record> records_;
};

class SearchResultModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        StatusRole,
        SourceSha256Role,
        SourceBytesRole,
        RankRole,
        SnippetRole,
        SnippetStartByteRole,
        SnippetEndByteRole,
        MatchStartByteRole,
        MatchEndByteRole
    };

    struct Record {
        QString id;
        QString title;
        QString status;
        QString sourceSha256;
        qint64 sourceBytes = 0;
        qint64 rank = 0;
        QString snippet;
        qint64 snippetStartByte = 0;
        qint64 snippetEndByte = 0;
        qint64 matchStartByte = 0;
        qint64 matchEndByte = 0;
    };

    explicit SearchResultModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void replace(QVector<Record> records);
    void clear();
    const Record *recordAt(int row) const;
    int rowForId(const QString &id) const;

private:
    QVector<Record> records_;
};

class BacklinkModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        SourceRole = Qt::UserRole + 1,
        KindRole,
        HeadingRole,
        BlockRole,
        LabelRole,
        StartByteRole,
        EndByteRole
    };

    struct Record {
        QString source;
        QString kind;
        QString heading;
        QString block;
        QString label;
        qint64 startByte = 0;
        qint64 endByte = 0;
    };

    explicit BacklinkModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void replace(QVector<Record> records);
    const Record *recordAt(int row) const;

private:
    QVector<Record> records_;
};

#endif
