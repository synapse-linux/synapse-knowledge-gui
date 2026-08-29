// SPDX-License-Identifier: GPL-3.0-or-later
#include "source_projection.h"

#include <algorithm>

namespace {

bool utf16Boundary(const QString &text, int index) {
    if (index <= 0 || index >= text.size()) return true;
    return !(text.at(index - 1).isHighSurrogate() && text.at(index).isLowSurrogate());
}

} // namespace

bool validEditorText(const QString &text, int maximumUtf8Bytes) {
    if (text.size() > maximumUtf8Bytes || text.contains(QChar::Null)) return false;
    for (int index = 0; index < text.size(); ++index) {
        const QChar value = text.at(index);
        if (value.isHighSurrogate()) {
            if (index + 1 >= text.size() || !text.at(index + 1).isLowSurrogate()) return false;
            index++;
        } else if (value.isLowSurrogate()) {
            return false;
        }
    }
    return text.toUtf8().size() <= maximumUtf8Bytes;
}

QString normalizeEditorDisplay(const QString &text) {
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return normalized;
}

SourceProjection projectEditorSource(const QByteArray &raw) {
    SourceProjection projection;
    projection.rawBoundaries.append(0);
    int offset = 0;
    if (raw.startsWith(QByteArray("\xef\xbb\xbf", 3))) {
        offset = 3;
        projection.rawBoundaries[0] = 3;
    }
    int crlf = 0;
    int bareNewline = 0;
    while (offset < raw.size()) {
        const unsigned char first = static_cast<unsigned char>(raw.at(offset));
        if (first == 0U) return projection;
        if (first == '\r') {
            int consumed = 1;
            if (offset + 1 < raw.size() && raw.at(offset + 1) == '\n') {
                consumed = 2;
                crlf++;
            } else {
                bareNewline++;
            }
            projection.text.append(QLatin1Char('\n'));
            offset += consumed;
            projection.rawBoundaries.append(offset);
            continue;
        }
        if (first == '\n') {
            bareNewline++;
            projection.text.append(QLatin1Char('\n'));
            offset++;
            projection.rawBoundaries.append(offset);
            continue;
        }
        int length = 0;
        if (first < 0x80U) length = 1;
        else if ((first & 0xe0U) == 0xc0U) length = 2;
        else if ((first & 0xf0U) == 0xe0U) length = 3;
        else if ((first & 0xf8U) == 0xf0U) length = 4;
        else return projection;
        if (offset + length > raw.size()) return projection;
        const QByteArray encoded = raw.mid(offset, length);
        const QString scalar = QString::fromUtf8(encoded);
        if (scalar.isEmpty() || scalar.toUtf8() != encoded) return projection;
        offset += length;
        for (int index = 0; index < scalar.size(); ++index) {
            projection.text.append(scalar.at(index));
            projection.rawBoundaries.append(index + 1 == scalar.size() ? offset : -1);
        }
    }
    projection.newline = crlf > bareNewline ? QByteArray("\r\n") : QByteArray("\n");
    projection.valid = projection.rawBoundaries.size() == projection.text.size() + 1;
    return projection;
}

bool buildEditorReplacement(const QByteArray &currentRaw,
                            const QString &currentDisplay,
                            const QString &requestedDisplay,
                            int maximumUtf8Bytes,
                            QJsonObject *operation,
                            QString *normalizedDisplay) {
    const QString requested = normalizeEditorDisplay(requestedDisplay);
    if (!operation || !normalizedDisplay
        || !validEditorText(requested, maximumUtf8Bytes)) return false;
    const SourceProjection projection = projectEditorSource(currentRaw);
    if (!projection.valid || projection.text != currentDisplay
        || requested == currentDisplay) return false;

    int prefix = 0;
    const int common = std::min(currentDisplay.size(), requested.size());
    while (prefix < common && currentDisplay.at(prefix) == requested.at(prefix)) prefix++;
    while (prefix > 0 && (!utf16Boundary(currentDisplay, prefix)
                          || !utf16Boundary(requested, prefix)
                          || projection.rawBoundaries.at(prefix) < 0)) prefix--;

    int suffix = 0;
    while (suffix < currentDisplay.size() - prefix
           && suffix < requested.size() - prefix
           && currentDisplay.at(currentDisplay.size() - 1 - suffix)
              == requested.at(requested.size() - 1 - suffix)) suffix++;
    while (suffix > 0) {
        const int oldEnd = currentDisplay.size() - suffix;
        const int newEnd = requested.size() - suffix;
        if (utf16Boundary(currentDisplay, oldEnd)
            && utf16Boundary(requested, newEnd)
            && projection.rawBoundaries.at(oldEnd) >= 0) break;
        suffix--;
    }

    const int oldEnd = currentDisplay.size() - suffix;
    const int newEnd = requested.size() - suffix;
    if (prefix > oldEnd || prefix > newEnd
        || projection.rawBoundaries.at(prefix) < 0
        || projection.rawBoundaries.at(oldEnd) < 0) return false;
    QString inserted = requested.mid(prefix, newEnd - prefix);
    if (projection.newline == QByteArray("\r\n"))
        inserted.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    if (inserted.toUtf8().size() > maximumUtf8Bytes) return false;

    operation->insert(QStringLiteral("op"), QStringLiteral("replace"));
    operation->insert(QStringLiteral("startByte"), projection.rawBoundaries.at(prefix));
    operation->insert(QStringLiteral("endByte"), projection.rawBoundaries.at(oldEnd));
    operation->insert(QStringLiteral("text"), inserted);
    *normalizedDisplay = requested;
    return true;
}
