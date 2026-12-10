#pragma once

#include <QLocale>
#include <QMap>
#include <QString>
#include <QVector>

namespace wayloom {

struct LanguageEntry {
    QString code;       // "auto", "tr", "en", "de", ...
    QString nativeName; // "Türkçe", "English", "Deutsch", ...
};

class I18n {
public:
    static I18n &instance();

    static QVector<LanguageEntry> supportedLanguages();
    void setLanguage(const QString &code);
    QString currentLanguageCode() const { return m_requestedCode; }
    QString resolvedLanguageCode() const { return m_resolvedCode; }
    QLocale activeLocale() const { return m_locale; }

    QString t(const QString &key) const;
    QString toUpper(const QString &text) const;
    QString translateTag(const QString &rawTag) const;

private:
    I18n();
    void loadTable(const QString &code);

    QString m_requestedCode = QStringLiteral("auto");
    QString m_resolvedCode = QStringLiteral("en");
    QLocale m_locale = QLocale(QLocale::English);
    QMap<QString, QString> m_en;
    QMap<QString, QString> m_active;
};

inline QString L(const char *key) {
    return I18n::instance().t(QString::fromLatin1(key));
}

inline QString LU(const char *key) {
    return I18n::instance().toUpper(I18n::instance().t(QString::fromLatin1(key)));
}

} // namespace wayloom
