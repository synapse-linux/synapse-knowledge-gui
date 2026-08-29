// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_SOURCE_PROJECTION_H
#define SYNAPSE_KNOWLEDGE_GUI_SOURCE_PROJECTION_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

struct SourceProjection {
    QString text;
    QVector<qint64> rawBoundaries;
    QByteArray newline;
    bool valid = false;
};

bool validEditorText(const QString &text, int maximumUtf8Bytes);
QString normalizeEditorDisplay(const QString &text);
SourceProjection projectEditorSource(const QByteArray &raw);
bool buildEditorReplacement(const QByteArray &currentRaw,
                            const QString &currentDisplay,
                            const QString &requestedDisplay,
                            int maximumUtf8Bytes,
                            QJsonObject *operation,
                            QString *normalizedDisplay);

#endif
