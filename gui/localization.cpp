// SPDX-License-Identifier: GPL-3.0-or-later
#include "localization.h"

#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QRegularExpression>

LocalizationManager::LocalizationManager(QObject *parent) : QObject(parent) {}

QString LocalizationManager::currentLocale() const { return currentLocale_; }
QStringList LocalizationManager::availableLocales() const { return locales_; }

bool LocalizationManager::loadLocaleList() {
    QFile file(QStringLiteral(":/i18n/locales.txt"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4096) return false;
    const QString content = QString::fromUtf8(file.readAll());
    const QStringList lines = content.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    static const QRegularExpression identifier(
        QStringLiteral("^[A-Za-z]{2,3}(?:_[A-Za-z0-9]{2,8}|@[A-Za-z0-9]{2,16})?$") );
    QStringList parsed;
    for (const QString &line : lines) {
        const QString value = line.trimmed();
        if (!identifier.match(value).hasMatch() || parsed.contains(value)) return false;
        parsed.append(value);
    }
    if (parsed.size() != 64 || !parsed.contains(QStringLiteral("en_US"))) return false;
    locales_ = parsed;
    return true;
}

QString LocalizationManager::normalize(const QString &requestedLocale) const {
    QString value = requestedLocale.trimmed();
    const int encoding = value.indexOf(QLatin1Char('.'));
    if (encoding >= 0) value.truncate(encoding);
    value.replace(QLatin1Char('-'), QLatin1Char('_'));
    for (const QString &locale : locales_)
        if (locale.compare(value, Qt::CaseInsensitive) == 0) return locale;
    const QString base = value.section(QLatin1Char('_'), 0, 0);
    for (const QString &locale : locales_)
        if (!locale.contains(QLatin1Char('_')) && !locale.contains(QLatin1Char('@'))
            && locale.compare(base, Qt::CaseInsensitive) == 0) return locale;
    if (base.compare(QStringLiteral("en"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("en_US");
    return QStringLiteral("en_US");
}

bool LocalizationManager::initialize(const QString &requestedLocale) {
    if (!loadLocaleList()) return false;
    const QString requested = requestedLocale.isEmpty() ? QLocale::system().name()
                                                         : requestedLocale;
    return setLocale(requested);
}

bool LocalizationManager::setLocale(const QString &requestedLocale) {
    if (locales_.isEmpty()) return false;
    const QString selected = normalize(requestedLocale);
    QCoreApplication::removeTranslator(&localeTranslator_);
    QCoreApplication::removeTranslator(&fallbackTranslator_);
    if (!fallbackTranslator_.load(QStringLiteral(":/i18n/synapse-knowledge_en_US.qm")))
        return false;
    QCoreApplication::installTranslator(&fallbackTranslator_);
    if (selected != QStringLiteral("en_US")) {
        const QString resource = QStringLiteral(":/i18n/synapse-knowledge_%1.qm").arg(selected);
        if (!localeTranslator_.load(resource)) {
            currentLocale_ = QStringLiteral("en_US");
            emit localeChanged();
            return true;
        }
        QCoreApplication::installTranslator(&localeTranslator_);
    }
    currentLocale_ = selected;
    emit localeChanged();
    return true;
}

QString LocalizationManager::text(const char *translationId) const {
    return qtTrId(translationId);
}
