// SPDX-License-Identifier: MIT
#ifndef SYNAPSE_KNOWLEDGE_GUI_WINDOW_H
#define SYNAPSE_KNOWLEDGE_GUI_WINDOW_H

#include <QMainWindow>
#include <QMetaObject>

class QAction;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QModelIndex;
class QPlainTextEdit;
class QSortFilterProxyModel;
class QTabWidget;
class QTextBrowser;
class QTimer;
class KnowledgeSession;
class LocalizationManager;

class KnowledgeWindow final : public QMainWindow {
public:
    KnowledgeWindow(KnowledgeSession *session, LocalizationManager *localization,
                    QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    bool confirmDiscard();
    bool hasPendingEdit() const;
    void promptCreateNote();
    void promptRenameNote();
    void promptRenameBacklinks();
    void promptImportAttachment();
    void bindNoteSelection();
    QString selectedNoteId(const QModelIndex &index) const;
    void showSearchResults();
    void selectCurrentNote();
    void updateDocument(const QString &text);
    void updatePreview();
    void updateState();
    void updateStatus();
    void retranslate();

    KnowledgeSession *session_ = nullptr;
    LocalizationManager *localization_ = nullptr;
    QSortFilterProxyModel *noteFilter_ = nullptr;
    QLineEdit *search_ = nullptr;
    QListView *notes_ = nullptr;
    QListView *backlinks_ = nullptr;
    QLabel *notesLabel_ = nullptr;
    QLabel *backlinksLabel_ = nullptr;
    QLabel *documentLabel_ = nullptr;
    QLabel *banner_ = nullptr;
    QLabel *localeLabel_ = nullptr;
    QPlainTextEdit *editor_ = nullptr;
    QTextBrowser *preview_ = nullptr;
    QTabWidget *documentTabs_ = nullptr;
    QComboBox *localeBox_ = nullptr;
    QAction *newAction_ = nullptr;
    QAction *renameAction_ = nullptr;
    QAction *renameBacklinksAction_ = nullptr;
    QAction *importAttachmentAction_ = nullptr;
    QAction *saveAction_ = nullptr;
    QAction *undoAction_ = nullptr;
    QAction *redoAction_ = nullptr;
    QAction *reloadAction_ = nullptr;
    QAction *graphAction_ = nullptr;
    QTimer *editTimer_ = nullptr;
    QTimer *searchTimer_ = nullptr;
    bool applyingDocument_ = false;
    bool selectingDocument_ = false;
    bool pendingSave_ = false;
    bool usingSearchResults_ = false;
    QMetaObject::Connection noteSelectionConnection_;
};

#endif
