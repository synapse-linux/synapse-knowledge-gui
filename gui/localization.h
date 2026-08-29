// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_LOCALIZATION_H
#define SYNAPSE_KNOWLEDGE_GUI_LOCALIZATION_H

#include <QObject>
#include <QStringList>
#include <QTranslator>

class LocalizationManager final : public QObject {
    Q_OBJECT

public:
    explicit LocalizationManager(QObject *parent = nullptr);

    QString currentLocale() const;
    QStringList availableLocales() const;
    bool initialize(const QString &requestedLocale);
    bool setLocale(const QString &requestedLocale);
    QString text(const char *translationId) const;

signals:
    void localeChanged();

private:
    QString normalize(const QString &requestedLocale) const;
    bool loadLocaleList();

    QTranslator fallbackTranslator_;
    QTranslator localeTranslator_;
    QStringList locales_;
    QString currentLocale_;
};

#endif
