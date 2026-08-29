// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_JSON_COMMAND_H
#define SYNAPSE_KNOWLEDGE_GUI_JSON_COMMAND_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>

class QObject;

using BoundedJsonCallback =
    std::function<void(int, const QJsonObject &, const QString &)>;

void runBoundedJsonCommand(QObject *owner, const QString &program,
                           const QStringList &arguments, int outputLimit,
                           int timeoutMs, BoundedJsonCallback callback);

#endif
