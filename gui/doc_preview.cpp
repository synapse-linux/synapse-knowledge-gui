// SPDX-License-Identifier: GPL-3.0-or-later
#include "doc_preview.h"

#include <QGuiApplication>
#include <QFontDatabase>
#include <QPalette>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>

namespace {

void beginBlock(QTextCursor *cursor, const QTextBlockFormat &block,
                const QTextCharFormat &character) {
    if (!cursor->atStart()) cursor->insertBlock();
    cursor->setBlockFormat(block);
    cursor->setCharFormat(character);
}

QTextBlockFormat baseBlock() {
    QTextBlockFormat block;
    block.setTopMargin(5.0);
    block.setBottomMargin(7.0);
    block.setLineHeight(125.0, QTextBlockFormat::ProportionalHeight);
    return block;
}

QTextCharFormat runFormat(const DocumentPreviewRun &run,
                          const QTextCharFormat &base) {
    QTextCharFormat format = base;
    if (run.kind == QStringLiteral("emphasis")) {
        format.setFontItalic(true);
    } else if (run.kind == QStringLiteral("strong")) {
        format.setFontWeight(QFont::Bold);
    } else if (run.kind == QStringLiteral("code")) {
        format.setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        format.setFontFixedPitch(true);
    } else if (run.kind == QStringLiteral("link")
               || run.kind == QStringLiteral("wikilink")
               || run.kind == QStringLiteral("embed")
               || run.kind == QStringLiteral("image")) {
        format.setFontUnderline(true);
        format.setForeground(QGuiApplication::palette().color(QPalette::Link));
        if (run.kind == QStringLiteral("embed")
            || run.kind == QStringLiteral("image"))
            format.setFontWeight(QFont::DemiBold);
    } else if (run.kind == QStringLiteral("tag")) {
        format.setFontWeight(QFont::DemiBold);
    }
    return format;
}

void insertRuns(QTextCursor *cursor, const DocumentPreviewBlock &item,
                const QTextCharFormat &base) {
    if (item.runs.isEmpty()) {
        cursor->insertText(item.text, base);
        return;
    }
    for (const DocumentPreviewRun &run : item.runs) {
        const QTextCharFormat format = runFormat(run, base);
        if (run.kind == QStringLiteral("embed"))
            cursor->insertText(QStringLiteral("◈ "), format);
        else if (run.kind == QStringLiteral("image")
                 && item.kind != QStringLiteral("image"))
            cursor->insertText(QStringLiteral("▣ "), format);
        cursor->insertText(run.text, format);
    }
}

} // namespace

void renderDocumentPreview(const DocumentPreview &preview, QTextDocument *document) {
    if (!document) return;
    document->clear();
    document->setDocumentMargin(22.0);
    QTextCursor cursor(document);

    for (const DocumentPreviewBlock &item : preview.blocks) {
        QTextBlockFormat block = baseBlock();
        QTextCharFormat character;
        QString prefix;
        QString suffix;

        if (item.kind == QStringLiteral("heading")) {
            const int level = std::clamp(item.level, 1, 6);
            character.setFontWeight(QFont::Bold);
            character.setFontPointSize(20.0 - static_cast<double>(level - 1) * 1.8);
            block.setTopMargin(level == 1 ? 18.0 : 13.0);
            block.setBottomMargin(8.0);
        } else if (item.kind == QStringLiteral("list-item")) {
            block.setLeftMargin(18.0 + static_cast<double>(item.level - 1) * 12.0);
            prefix = item.info == QStringLiteral("ordered")
                ? QStringLiteral("1.  ") : QStringLiteral("•  ");
        } else if (item.kind == QStringLiteral("code")) {
            character.setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            block.setLeftMargin(14.0);
            block.setRightMargin(14.0);
            block.setTopMargin(9.0);
            block.setBottomMargin(9.0);
            prefix = item.info.isEmpty() ? QString() : item.info + QStringLiteral("\n");
        } else if (item.kind == QStringLiteral("quote")) {
            character.setFontItalic(true);
            block.setLeftMargin(24.0);
            prefix = QStringLiteral("❯  ");
        } else if (item.kind == QStringLiteral("image")) {
            character.setFontWeight(QFont::DemiBold);
            block.setLeftMargin(14.0);
            prefix = QStringLiteral("▣  ");
            if (!item.target.isEmpty()) suffix = QStringLiteral("\n") + item.target;
        } else if (item.kind == QStringLiteral("admonition")) {
            character.setFontWeight(QFont::DemiBold);
            block.setLeftMargin(14.0);
            prefix = item.info.isEmpty() ? QStringLiteral("◆  ")
                                         : QStringLiteral("◆  ") + item.info
                                               + QStringLiteral(" — ");
        } else if (item.kind == QStringLiteral("warning")) {
            character.setFontWeight(QFont::DemiBold);
            block.setLeftMargin(14.0);
            prefix = QStringLiteral("⚠  ");
        } else if (item.kind == QStringLiteral("rule")) {
            character.setFontWeight(QFont::Light);
            beginBlock(&cursor, block, character);
            cursor.insertText(QString(40, QChar(0x2500)));
            continue;
        }

        beginBlock(&cursor, block, character);
        cursor.insertText(prefix, character);
        insertRuns(&cursor, item, character);
        cursor.insertText(suffix, character);
    }

    cursor.movePosition(QTextCursor::Start);
}
