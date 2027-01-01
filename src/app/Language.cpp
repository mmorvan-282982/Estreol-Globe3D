/**
 * @file
 * @brief Implémentation du choix de la langue.
 */
#include "Language.h"
#include "AppConfig.h"
#include <QCoreApplication>
#include <QDebug>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

static const char kKey[] = "interface/langue";

QList<Language> languages() {
    return {{QStringLiteral("en"), QStringLiteral("English")}, {QStringLiteral("fr"), QStringLiteral("Français")}, {QStringLiteral("es"), QStringLiteral("Español")}};
}

QString savedLanguage() {
    const QList<Language> known = languages();
    const QString code = QSettings(configPath(), QSettings::IniFormat).value(QLatin1String(kKey)).toString();
    for (const Language& l : known)
        if (l.code == code) return code;
    return known.first().code;
}

void saveLanguage(const QString& code) { QSettings(configPath(), QSettings::IniFormat).setValue(QLatin1String(kKey), code); }

void installLanguage(const QString& code) {
    static QList<QTranslator*> installed;   // ceux de la langue précédente
    for (QTranslator* old : std::as_const(installed)) {
        QCoreApplication::removeTranslator(old);
        delete old;
    }
    installed.clear();
    const auto install = [](QTranslator* t) { QCoreApplication::installTranslator(t); installed.append(t); };
    QLocale::setDefault(QLocale(code));
    if (code != QLatin1String("en")) {   // Qt est écrit en anglais
        auto* qt = new QTranslator(QCoreApplication::instance());
        const QString deployed = QCoreApplication::applicationDirPath() + QStringLiteral("/translations");   // rempli par windeployqt
        if (qt->load(QStringLiteral("qt_") + code, deployed) || qt->load(QStringLiteral("qtbase_") + code, deployed)
            || qt->load(QStringLiteral("qtbase_") + code, QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            install(qt);
        else delete qt;
    }
    if (code == QLatin1String("fr")) return;   // langue des sources
    auto* own = new QTranslator(QCoreApplication::instance());
    if (own->load(QStringLiteral(":/i18n/estreol_") + code + QStringLiteral(".qm"))) install(own);
    else { qWarning().noquote() << "Translation not found:" << code; delete own; }
}
