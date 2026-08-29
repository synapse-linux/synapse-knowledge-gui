// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_DOC_PREVIEW_H
#define SYNAPSE_KNOWLEDGE_GUI_DOC_PREVIEW_H

#include <QString>
#include <QVector>

class QTextDocument;

struct DocumentPreviewRun {
    QString kind;
    QString text;
    QString target;
    QString heading;
    QString block;
    bool external = false;
    qint64 startByte = 0;
    qint64 endByte = 0;
    qint64 textStartByte = 0;
    qint64 textEndByte = 0;
};

struct DocumentPreviewBlock {
    QString kind;
    int level = 0;
    bool generated = false;
    QString text;
    QString target;
    QString info;
    qint64 startByte = 0;
    qint64 endByte = 0;
    qint64 textStartByte = 0;
    qint64 textEndByte = 0;
    QVector<DocumentPreviewRun> runs;
};

struct DocumentPreview {
    QString title;
    QString sourceSha256;
    qint64 sourceBytes = 0;
    bool frontmatterPresent = false;
    qint64 frontmatterStartByte = 0;
    qint64 frontmatterEndByte = 0;
    QString frontmatterTitle;
    int warnings = 0;
    QVector<DocumentPreviewBlock> blocks;
};

void renderDocumentPreview(const DocumentPreview &preview, QTextDocument *document);

#endif
