#include "translator.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

Translator::Translator(const QString &languageFile, const QString &catalogDirectory,
                       QObject *parent)
    : QTranslator(parent),
      m_languageFile(languageFile.isEmpty() ? QDir::homePath() + "/.config/omarchy/language"
                                            : languageFile),
      m_catalogDirectory(catalogDirectory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Translator::reload);
    reload();
}

// One registry code on the first line; anything else, or no file, is English.
QString Translator::readLanguage(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return "en";
    const QString code = QString::fromUtf8(file.readLine()).trimmed();
    static const QRegularExpression valid("^[a-z]{2,3}(-[A-Za-z]{2})?$");
    return valid.match(code).hasMatch() ? code : "en";
}

QString Translator::pluralCategory(const QString &language, long long count) {
    const long long n = count < 0 ? -count : count, n10 = n % 10, n100 = n % 100;
    const bool millions = n != 0 && n % 1000000 == 0;
    const bool teens = n100 >= 12 && n100 <= 14;
    auto in = [&](std::initializer_list<const char *> codes) {
        for (const char *c : codes)
            if (language == QLatin1String(c))
                return true;
        return false;
    };
    if (in({"ja", "ko", "zh-CN", "zh-TW", "th", "vi", "id", "ms"}))
        return "other";
    if (in({"hi", "bn", "fa", "si"}))
        return n <= 1 ? "one" : "other";
    if (in({"fr", "pt-BR"}))
        return n <= 1 ? "one" : millions ? "many" : "other";
    if (in({"ca", "es-MX", "it", "pt"}))
        return n == 1 ? "one" : millions ? "many" : "other";
    if (language == "fil")
        return (n10 == 4 || n10 == 6 || n10 == 9) ? "other" : "one";
    if (language == "is")
        return n10 == 1 && n100 != 11 ? "one" : "other";
    if (in({"cs", "sk"}))
        return n == 1 ? "one" : n >= 2 && n <= 4 ? "few" : "other";
    if (language == "pl")
        return n == 1 ? "one" : n10 >= 2 && n10 <= 4 && !teens ? "few" : "many";
    if (in({"ru", "uk"}))
        return n10 == 1 && n100 != 11 ? "one" : n10 >= 2 && n10 <= 4 && !teens ? "few" : "many";
    if (in({"hr", "sr"}))
        return n10 == 1 && n100 != 11 ? "one" : n10 >= 2 && n10 <= 4 && !teens ? "few" : "other";
    if (language == "sl")
        return n100 == 1 ? "one" : n100 == 2 ? "two" : n100 >= 3 && n100 <= 4 ? "few" : "other";
    if (language == "lt")
        return n100 >= 11 && n100 <= 19 ? "other" : n10 == 1 ? "one" : n10 >= 2 ? "few" : "other";
    if (language == "lv")
        return n10 == 0 || (n100 >= 11 && n100 <= 19) ? "zero" : n10 == 1 ? "one" : "other";
    if (language == "ro")
        return n == 1 ? "one" : n == 0 || (n100 >= 1 && n100 <= 19) ? "few" : "other";
    return n == 1 ? "one" : "other";
}

QLocale Translator::formatLocale(const QString &language) {
    QString code = language;
    if (code == "en")
        code = "en_US";
    return QLocale(code);
}

QString Translator::translate(const char *context, const char *sourceText,
                              const char *disambiguation, int n) const {
    Q_UNUSED(context);
    Q_UNUSED(disambiguation);

    const auto it = m_strings.constFind(QString::fromUtf8(sourceText));
    if (it == m_strings.constEnd())
        return {};

    const QJsonValue value = *it;
    auto fill = [n](QString text) {
        if (n >= 0)
            text.replace("%n", QString::number(n));
        return text;
    };
    if (value.isString())
        return fill(value.toString());
    if (value.isObject() && n >= 0) {
        const QJsonObject forms = value.toObject();
        const QJsonValue chosen = forms.contains(pluralCategory(m_language, n))
                                      ? forms.value(pluralCategory(m_language, n))
                                      : forms.value("other");
        if (chosen.isString())
            return fill(chosen.toString());
    }
    return {};
}

void Translator::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    QString ancestor = m_languageFile;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    for (const auto &path : {ancestor, QFileInfo(ancestor).absolutePath(), m_languageFile})
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const QString language = readLanguage(m_languageFile);
    if (!QFileInfo::exists(m_catalogDirectory) && m_catalogDirectory.startsWith(":")) {
        // Bundled catalogs are compiled in; nothing to watch.
    } else if (QFileInfo::exists(m_catalogDirectory)) {
        m_watcher.addPath(m_catalogDirectory);
    }

    QHash<QString, QJsonValue> strings;
    if (language != "en") {
        QFile file(m_catalogDirectory + "/" + language + ".json");
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
            for (auto it = object.constBegin(); it != object.constEnd(); ++it)
                strings.insert(it.key(), it.value());
        }
    }

    if (language != m_language || strings != m_strings) {
        m_language = language;
        m_strings = strings;
        QLocale::setDefault(formatLocale(language));
        if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
            const Qt::LayoutDirection direction =
                formatLocale(language).textDirection() == Qt::RightToLeft
                    ? Qt::RightToLeft
                    : Qt::LeftToRight;
            QGuiApplication::setLayoutDirection(direction);
        }
        emit changed();
    }
}
