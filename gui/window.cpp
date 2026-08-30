// SPDX-License-Identifier: MIT
#include "window.h"

#include "localization.h"
#include "models.h"
#include "session.h"

#include <QAbstractButton>
#include <QAction>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>

namespace {

class NoteFilterProxy final : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override {
        const QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);
        const QString needle = filterRegularExpression().pattern();
        if (needle.isEmpty()) return true;
        return sourceModel()->data(index, NoteModel::TitleRole).toString()
                   .contains(needle, Qt::CaseInsensitive)
            || sourceModel()->data(index, NoteModel::IdRole).toString()
                   .contains(needle, Qt::CaseInsensitive)
            || sourceModel()->data(index, NoteModel::TagsRole).toStringList()
                   .join(QLatin1Char(' ')).contains(needle, Qt::CaseInsensitive);
    }
};

} // namespace

KnowledgeWindow::KnowledgeWindow(KnowledgeSession *session,
                                 LocalizationManager *localization,
                                 QWidget *parent)
    : QMainWindow(parent), session_(session), localization_(localization) {
    resize(1180, 760);
    setMinimumSize(760, 480);

    QToolBar *toolbar = addToolBar(QStringLiteral("main"));
    toolbar->setMovable(false);
    newAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_FileIcon),
                                    QString());
    renameAction_ = toolbar->addAction(
        style()->standardIcon(QStyle::SP_FileDialogContentsView), QString());
    renameBacklinksAction_ = toolbar->addAction(
        style()->standardIcon(QStyle::SP_ArrowRight), QString());
    importAttachmentAction_ = toolbar->addAction(
        style()->standardIcon(QStyle::SP_DialogOpenButton), QString());
    saveAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_DialogSaveButton),
                                     QString());
    undoAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_ArrowBack), QString());
    redoAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_ArrowForward), QString());
    reloadAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_BrowserReload), QString());
    graphAction_ = toolbar->addAction(style()->standardIcon(QStyle::SP_FileDialogDetailedView),
                                      QString());
    newAction_->setObjectName(QStringLiteral("newNoteAction"));
    renameAction_->setObjectName(QStringLiteral("renameNoteAction"));
    renameBacklinksAction_->setObjectName(
        QStringLiteral("renameBacklinksAction"));
    importAttachmentAction_->setObjectName(
        QStringLiteral("importAttachmentAction"));
    saveAction_->setObjectName(QStringLiteral("saveAction"));
    undoAction_->setObjectName(QStringLiteral("undoAction"));
    redoAction_->setObjectName(QStringLiteral("redoAction"));
    reloadAction_->setObjectName(QStringLiteral("reloadAction"));
    graphAction_->setObjectName(QStringLiteral("graphAction"));
    newAction_->setShortcut(QKeySequence::New);
    renameAction_->setShortcut(QKeySequence(Qt::Key_F2));
    saveAction_->setShortcut(QKeySequence::Save);
    undoAction_->setShortcut(QKeySequence::Undo);
    redoAction_->setShortcut(QKeySequence::Redo);
    reloadAction_->setShortcut(QKeySequence::Refresh);
    toolbar->addSeparator();
    localeLabel_ = new QLabel(toolbar);
    localeBox_ = new QComboBox(toolbar);
    localeBox_->addItems(localization_->availableLocales());
    localeBox_->setMaximumWidth(140);
    toolbar->addWidget(localeLabel_);
    toolbar->addWidget(localeBox_);

    auto *splitter = new QSplitter(this);
    auto *left = new QWidget(splitter);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(10, 10, 6, 10);
    notesLabel_ = new QLabel(left);
    search_ = new QLineEdit(left);
    search_->setObjectName(QStringLiteral("vaultSearch"));
    notes_ = new QListView(left);
    notes_->setObjectName(QStringLiteral("noteList"));
    notes_->setSelectionMode(QAbstractItemView::SingleSelection);
    notes_->setUniformItemSizes(true);
    notes_->setTextElideMode(Qt::ElideMiddle);
    notes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    noteFilter_ = new NoteFilterProxy(this);
    noteFilter_->setSourceModel(session_->notes());
    noteFilter_->setDynamicSortFilter(true);
    notes_->setModel(noteFilter_);
    notesLabel_->setBuddy(notes_);
    leftLayout->addWidget(notesLabel_);
    leftLayout->addWidget(search_);
    leftLayout->addWidget(notes_, 1);

    auto *right = new QWidget(splitter);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(6, 10, 10, 10);
    documentLabel_ = new QLabel(right);
    QFont heading = documentLabel_->font();
    heading.setPointSizeF(heading.pointSizeF() + 2.0);
    heading.setBold(true);
    documentLabel_->setFont(heading);
    documentLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    banner_ = new QLabel(right);
    banner_->setWordWrap(true);
    banner_->setStyleSheet(QStringLiteral(
        "QLabel { background: #503331; color: #fff1e8; padding: 8px; border-radius: 5px; }"));
    banner_->hide();
    documentTabs_ = new QTabWidget(right);
    documentTabs_->setObjectName(QStringLiteral("documentTabs"));
    editor_ = new QPlainTextEdit(documentTabs_);
    editor_->setObjectName(QStringLiteral("sourceEditor"));
    editor_->setUndoRedoEnabled(false);
    editor_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    editor_->setTabStopDistance(editor_->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    preview_ = new QTextBrowser(documentTabs_);
    preview_->setObjectName(QStringLiteral("documentPreview"));
    preview_->setOpenLinks(false);
    preview_->setOpenExternalLinks(false);
    preview_->setReadOnly(true);
    preview_->setTextInteractionFlags(Qt::TextSelectableByKeyboard
                                      | Qt::TextSelectableByMouse);
    documentTabs_->addTab(editor_, QString());
    documentTabs_->addTab(preview_, QString());
    documentTabs_->setCurrentWidget(preview_);
    backlinksLabel_ = new QLabel(right);
    backlinks_ = new QListView(right);
    backlinks_->setModel(session_->backlinks());
    backlinks_->setMaximumHeight(145);
    backlinks_->setUniformItemSizes(true);
    backlinksLabel_->setBuddy(backlinks_);
    rightLayout->addWidget(documentLabel_);
    rightLayout->addWidget(banner_);
    rightLayout->addWidget(documentTabs_, 1);
    rightLayout->addWidget(backlinksLabel_);
    rightLayout->addWidget(backlinks_);

    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({280, 900});
    setCentralWidget(splitter);

    editTimer_ = new QTimer(this);
    editTimer_->setSingleShot(true);
    editTimer_->setInterval(90);
    searchTimer_ = new QTimer(this);
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(300);

    connect(search_, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (text.trimmed().isEmpty()) {
            searchTimer_->stop();
            session_->clearSearch();
        } else {
            searchTimer_->start();
        }
    });
    connect(searchTimer_, &QTimer::timeout, this, [this]() {
        session_->searchVault(search_->text());
    });
    bindNoteSelection();
    connect(backlinks_, &QListView::doubleClicked, this, [this](const QModelIndex &index) {
        const QString id = session_->backlinks()->data(index, BacklinkModel::SourceRole).toString();
        if ((session_->dirty() || hasPendingEdit()) && !confirmDiscard()) return;
        editTimer_->stop();
        pendingSave_ = false;
        session_->openNote(id, true);
    });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this]() {
        if (!applyingDocument_) {
            editTimer_->start();
            updateState();
        }
    });
    connect(editTimer_, &QTimer::timeout, this, [this]() {
        session_->stageDisplayText(editor_->toPlainText());
    });
    connect(newAction_, &QAction::triggered,
            this, &KnowledgeWindow::promptCreateNote);
    connect(renameAction_, &QAction::triggered,
            this, &KnowledgeWindow::promptRenameNote);
    connect(renameBacklinksAction_, &QAction::triggered,
            this, &KnowledgeWindow::promptRenameBacklinks);
    connect(importAttachmentAction_, &QAction::triggered,
            this, &KnowledgeWindow::promptImportAttachment);
    connect(saveAction_, &QAction::triggered, this, [this]() {
        if (hasPendingEdit()) {
            editTimer_->stop();
            pendingSave_ = true;
            session_->stageDisplayText(editor_->toPlainText());
        } else {
            session_->save();
        }
    });
    connect(undoAction_, &QAction::triggered, session_, &KnowledgeSession::undo);
    connect(redoAction_, &QAction::triggered, session_, &KnowledgeSession::redo);
    connect(reloadAction_, &QAction::triggered, this, [this]() {
        if ((!session_->dirty() && !hasPendingEdit()) || confirmDiscard()) {
            editTimer_->stop();
            pendingSave_ = false;
            session_->reload();
        }
    });
    connect(graphAction_, &QAction::triggered, session_, &KnowledgeSession::openGraph);
    connect(session_, &KnowledgeSession::documentChanged,
            this, &KnowledgeWindow::updateDocument);
    connect(session_, &KnowledgeSession::stateChanged,
            this, &KnowledgeWindow::updateState);
    connect(session_, &KnowledgeSession::previewChanged,
            this, &KnowledgeWindow::updatePreview);
    connect(session_, &KnowledgeSession::statusChanged,
            this, &KnowledgeWindow::updateStatus);
    connect(session_, &KnowledgeSession::operationFinished, this, [this](bool success) {
        if (!pendingSave_) return;
        pendingSave_ = false;
        if (success && session_->dirty() && !session_->conflicted()) session_->save();
    });
    connect(session_, &KnowledgeSession::notesChanged, this, [this]() {
        selectCurrentNote();
        updateState();
    });
    connect(session_, &KnowledgeSession::searchResultsChanged,
            this, &KnowledgeWindow::showSearchResults);
    connect(session_, &KnowledgeSession::indexRefreshed, this,
            [this](int refreshed, int reused) {
        statusBar()->showMessage(localization_->text(
            "synapse.knowledge.status.index-refreshed").arg(refreshed).arg(reused), 5000);
    });
    connect(localization_, &LocalizationManager::localeChanged,
            this, &KnowledgeWindow::retranslate);
    connect(localeBox_, &QComboBox::currentTextChanged, this,
            [this](const QString &locale) {
        if (!locale.isEmpty() && locale != localization_->currentLocale())
            localization_->setLocale(locale);
    });

    const int localeIndex = localeBox_->findText(localization_->currentLocale());
    if (localeIndex >= 0) localeBox_->setCurrentIndex(localeIndex);
    retranslate();
    updatePreview();
    updateState();
}

void KnowledgeWindow::closeEvent(QCloseEvent *event) {
    if ((session_->dirty() || hasPendingEdit()) && !confirmDiscard()) {
        event->ignore();
        return;
    }
    editTimer_->stop();
    event->accept();
}

bool KnowledgeWindow::hasPendingEdit() const {
    return !applyingDocument_ && !session_->currentNoteId().isEmpty()
        && editor_->toPlainText() != session_->displayText();
}

void KnowledgeWindow::promptCreateNote() {
    if (!session_->canCreate() || hasPendingEdit()) return;
    bool accepted = false;
    QString id = QInputDialog::getText(
        this, localization_->text("synapse.knowledge.prompt.create.title"),
        localization_->text("synapse.knowledge.prompt.create.label"),
        QLineEdit::Normal, QString(), &accepted).trimmed();
    if (!accepted || id.isEmpty()) return;
    if (!id.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        id += QStringLiteral(".md");
    QString title = id.section(QLatin1Char('/'), -1);
    title.chop(3);
    const QString initial = QStringLiteral("# ") + title + QStringLiteral("\n\n");
    session_->createNote(id, initial);
}

void KnowledgeWindow::promptRenameNote() {
    if (!session_->canRename() || hasPendingEdit()) return;
    bool accepted = false;
    QString id = QInputDialog::getText(
        this, localization_->text("synapse.knowledge.prompt.rename.title"),
        localization_->text("synapse.knowledge.prompt.rename.label"),
        QLineEdit::Normal, session_->currentNoteId(), &accepted).trimmed();
    if (!accepted || id.isEmpty()) return;
    if (!id.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        id += QStringLiteral(".md");
    session_->renameNote(id);
}

void KnowledgeWindow::promptRenameBacklinks() {
    if (!session_->canRenameWithBacklinks() || hasPendingEdit()) return;
    bool accepted = false;
    QString id = QInputDialog::getText(
        this, localization_->text(
            "synapse.knowledge.prompt.rename-backlinks.title"),
        localization_->text(
            "synapse.knowledge.prompt.rename-backlinks.label"),
        QLineEdit::Normal, session_->currentNoteId(), &accepted).trimmed();
    if (!accepted || id.isEmpty()) return;
    if (!id.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        id += QStringLiteral(".md");
    session_->renameNoteAndBacklinks(id);
}

void KnowledgeWindow::promptImportAttachment() {
    if (!session_->canImportAttachment() || hasPendingEdit()) return;
    const QString source = QFileDialog::getOpenFileName(
        this, localization_->text(
            "synapse.knowledge.prompt.attachment.source-title"));
    if (source.isEmpty()) return;
    bool accepted = false;
    const QString suggested = QFileInfo(source).fileName();
    const QString id = QInputDialog::getText(
        this, localization_->text(
            "synapse.knowledge.prompt.attachment.destination-title"),
        localization_->text(
            "synapse.knowledge.prompt.attachment.destination-label"),
        QLineEdit::Normal, suggested, &accepted).trimmed();
    if (!accepted || id.isEmpty()) return;
    const QStringList policies = {
        localization_->text(
            "synapse.knowledge.prompt.attachment.collision-fail"),
        localization_->text(
            "synapse.knowledge.prompt.attachment.collision-deduplicate")};
    bool policyAccepted = false;
    const QString policy = QInputDialog::getItem(
        this, localization_->text(
            "synapse.knowledge.prompt.attachment.collision-title"),
        localization_->text(
            "synapse.knowledge.prompt.attachment.collision-label"),
        policies, 0, false, &policyAccepted);
    if (!policyAccepted) return;
    session_->importAttachment(source, id, policy == policies.at(1));
}

bool KnowledgeWindow::confirmDiscard() {
    QMessageBox dialog(QMessageBox::Warning,
        localization_->text("synapse.knowledge.prompt.discard.title"),
        localization_->text("synapse.knowledge.prompt.discard.text"),
        QMessageBox::NoButton, this);
    QAbstractButton *discard = dialog.addButton(
        localization_->text("synapse.knowledge.action.discard"),
        QMessageBox::DestructiveRole);
    QAbstractButton *cancel = dialog.addButton(
        localization_->text("synapse.knowledge.action.cancel"),
        QMessageBox::RejectRole);
    dialog.setDefaultButton(qobject_cast<QPushButton *>(cancel));
    dialog.exec();
    return dialog.clickedButton() == discard;
}

void KnowledgeWindow::bindNoteSelection() {
    QObject::disconnect(noteSelectionConnection_);
    noteSelectionConnection_ = connect(
        notes_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &current) {
        if (selectingDocument_ || !current.isValid()) return;
        const QString id = selectedNoteId(current);
        if (id.isEmpty() || id == session_->currentNoteId()) return;
        if ((session_->dirty() || hasPendingEdit()) && !confirmDiscard()) {
            selectCurrentNote();
            return;
        }
        editTimer_->stop();
        pendingSave_ = false;
        if (!session_->openNote(id, true)) selectCurrentNote();
    });
}

QString KnowledgeWindow::selectedNoteId(const QModelIndex &index) const {
    if (!index.isValid()) return {};
    if (usingSearchResults_)
        return session_->searchResults()->data(
            index, SearchResultModel::IdRole).toString();
    const QModelIndex source = noteFilter_->mapToSource(index);
    return session_->notes()->data(source, NoteModel::IdRole).toString();
}

void KnowledgeWindow::showSearchResults() {
    const bool useResults = session_->searchActive();
    if (usingSearchResults_ != useResults) {
        usingSearchResults_ = useResults;
        notes_->setModel(useResults ? static_cast<QAbstractItemModel *>(
                                      session_->searchResults())
                                    : static_cast<QAbstractItemModel *>(noteFilter_));
        notes_->setUniformItemSizes(!useResults);
        notes_->setWordWrap(useResults);
        bindNoteSelection();
    }
    if (useResults && search_->text() != session_->searchQuery()) {
        const QSignalBlocker blocker(search_);
        search_->setText(session_->searchQuery());
    } else if (!useResults && !search_->text().isEmpty()) {
        const QSignalBlocker blocker(search_);
        search_->clear();
    }
    selectCurrentNote();
    updateState();
}

void KnowledgeWindow::selectCurrentNote() {
    QModelIndex visible;
    if (usingSearchResults_) {
        const int row = session_->searchResults()->rowForId(session_->currentNoteId());
        if (row >= 0) visible = session_->searchResults()->index(row, 0);
    } else {
        const int row = session_->notes()->rowForId(session_->currentNoteId());
        if (row >= 0) {
            const QModelIndex source = session_->notes()->index(row, 0);
            visible = noteFilter_->mapFromSource(source);
        }
    }
    if (!visible.isValid()) {
        selectingDocument_ = true;
        notes_->clearSelection();
        notes_->setCurrentIndex({});
        selectingDocument_ = false;
        return;
    }
    selectingDocument_ = true;
    notes_->setCurrentIndex(visible);
    notes_->scrollTo(visible);
    selectingDocument_ = false;
}

void KnowledgeWindow::updateDocument(const QString &text) {
    const int position = editor_->textCursor().position();
    applyingDocument_ = true;
    editor_->setPlainText(text);
    QTextCursor cursor = editor_->textCursor();
    cursor.setPosition(std::min(position, static_cast<int>(text.size())));
    editor_->setTextCursor(cursor);
    applyingDocument_ = false;
    selectCurrentNote();
    updateState();
}

void KnowledgeWindow::updatePreview() {
    if (session_->previewAvailable()) {
        renderDocumentPreview(session_->preview(), preview_->document());
    } else if (session_->currentNoteId().isEmpty()) {
        preview_->clear();
    } else if (session_->statusMessageId()
               == QStringLiteral("synapse.knowledge.status.preview-error")) {
        preview_->setPlainText(localization_->text(
            "synapse.knowledge.preview.unavailable"));
    } else {
        preview_->setPlainText(localization_->text(
            "synapse.knowledge.preview.loading"));
    }
}

void KnowledgeWindow::updateState() {
    editor_->setReadOnly(session_->busy() || session_->conflicted()
                         || session_->currentNoteId().isEmpty());
    const bool pending = hasPendingEdit();
    newAction_->setEnabled(session_->canCreate() && !pending);
    renameAction_->setEnabled(session_->canRename() && !pending);
    renameBacklinksAction_->setEnabled(
        session_->canRenameWithBacklinks() && !pending);
    importAttachmentAction_->setEnabled(
        session_->canImportAttachment() && !pending);
    saveAction_->setEnabled(session_->canSave()
        || (!session_->busy() && !session_->conflicted() && pending));
    undoAction_->setEnabled(!pending && session_->canUndo());
    redoAction_->setEnabled(!pending && session_->canRedo());
    reloadAction_->setEnabled(!session_->busy() && !session_->currentNoteId().isEmpty());
    graphAction_->setEnabled(session_->canOpenGraph() && !pending);
    search_->setEnabled(!session_->busy());
    notes_->setEnabled(!session_->busy());
    documentLabel_->setText(session_->currentNoteId().isEmpty()
        ? localization_->text("synapse.knowledge.document.untitled")
        : session_->currentTitle() + QStringLiteral("  ·  ") + session_->currentNoteId());
    if (session_->conflicted()) {
        banner_->setText(localization_->text("synapse.knowledge.banner.conflict"));
        banner_->show();
    } else if (session_->currentStatus() == QStringLiteral("invalid")) {
        banner_->setText(localization_->text("synapse.knowledge.banner.invalid"));
        banner_->show();
    } else {
        banner_->hide();
    }
    updateStatus();
}

void KnowledgeWindow::updateStatus() {
    if (session_->statusMessageId().isEmpty()) return;
    QString text = localization_->text(session_->statusMessageId().toUtf8().constData());
    if (!session_->statusArgument().isEmpty()) text = text.arg(session_->statusArgument());
    statusBar()->showMessage(text);
}

void KnowledgeWindow::retranslate() {
    setWindowTitle(localization_->text("synapse.knowledge.window.title"));
    notesLabel_->setText(localization_->text("synapse.knowledge.notes.label"));
    search_->setPlaceholderText(localization_->text("synapse.knowledge.search.placeholder"));
    backlinksLabel_->setText(localization_->text("synapse.knowledge.backlinks.label"));
    newAction_->setText(localization_->text("synapse.knowledge.action.new"));
    renameAction_->setText(localization_->text("synapse.knowledge.action.rename"));
    renameBacklinksAction_->setText(localization_->text(
        "synapse.knowledge.action.rename-backlinks"));
    importAttachmentAction_->setText(localization_->text(
        "synapse.knowledge.action.import-attachment"));
    saveAction_->setText(localization_->text("synapse.knowledge.action.save"));
    undoAction_->setText(localization_->text("synapse.knowledge.action.undo"));
    redoAction_->setText(localization_->text("synapse.knowledge.action.redo"));
    reloadAction_->setText(localization_->text("synapse.knowledge.action.reload"));
    graphAction_->setText(localization_->text("synapse.knowledge.action.graph"));
    documentTabs_->setTabText(0, localization_->text("synapse.knowledge.source.label"));
    documentTabs_->setTabText(1, localization_->text("synapse.knowledge.preview.label"));
    localeLabel_->setText(localization_->text("synapse.knowledge.locale.label")
                          + QStringLiteral(": "));
    localeLabel_->setBuddy(localeBox_);
    notes_->setAccessibleName(localization_->text("synapse.knowledge.notes.label"));
    search_->setAccessibleName(localization_->text("synapse.knowledge.search.placeholder"));
    editor_->setAccessibleName(localization_->text("synapse.knowledge.source.label"));
    preview_->setAccessibleName(localization_->text("synapse.knowledge.preview.label"));
    newAction_->setToolTip(localization_->text("synapse.knowledge.action.new"));
    renameAction_->setToolTip(localization_->text("synapse.knowledge.action.rename"));
    renameBacklinksAction_->setToolTip(localization_->text(
        "synapse.knowledge.action.rename-backlinks"));
    importAttachmentAction_->setToolTip(localization_->text(
        "synapse.knowledge.action.import-attachment"));
    graphAction_->setToolTip(localization_->text("synapse.knowledge.action.graph"));
    backlinks_->setAccessibleName(localization_->text("synapse.knowledge.backlinks.label"));
    localeBox_->setAccessibleName(localization_->text("synapse.knowledge.locale.label"));
    const QLocale locale(localization_->currentLocale());
    setLayoutDirection(locale.textDirection() == Qt::RightToLeft
                       ? Qt::RightToLeft : Qt::LeftToRight);
    updatePreview();
    updateState();
}
