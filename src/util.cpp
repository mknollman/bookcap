#include "util.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

namespace bookcap {

Area parseArea(const QString &text) {
    static const QRegularExpression pattern(
        R"(^\s*(-?\d+)[\s,]+(-?\d+)\s+(\d+)\s*[x ]\s*(\d+)\s*$)");
    const auto match = pattern.match(text.trimmed());
    if (!match.hasMatch())
        return {};

    Area area;
    area.x = match.captured(1).toInt();
    area.y = match.captured(2).toInt();
    area.w = match.captured(3).toInt();
    area.h = match.captured(4).toInt();
    return area.valid() ? area : Area{};
}

WindowTarget findTargetWindow(const QByteArray &clientsJson, const Area &area,
                              const QString &excludeClass) {
    const QJsonArray clients = QJsonDocument::fromJson(clientsJson).array();
    const QRect wanted = area.rect();

    WindowTarget best;
    qint64 bestOverlap = 0;
    for (const auto &value : clients) {
        const QJsonObject client = value.toObject();
        if (client.value("mapped").toBool(false) == false)
            continue;
        if (client.value("hidden").toBool(false))
            continue;
        if (client.value("class").toString().compare(excludeClass, Qt::CaseInsensitive) == 0)
            continue;

        const QJsonArray at = client.value("at").toArray();
        const QJsonArray size = client.value("size").toArray();
        if (at.size() != 2 || size.size() != 2)
            continue;
        const QRect rect(at.at(0).toInt(), at.at(1).toInt(), size.at(0).toInt(), size.at(1).toInt());
        if (!rect.isValid())
            continue;

        const QRect intersection = rect.intersected(wanted);
        const qint64 overlap = qint64(intersection.width()) * intersection.height();
        if (overlap <= 0)
            continue;
        if (overlap > bestOverlap) {
            bestOverlap = overlap;
            best.address = client.value("address").toString();
            best.stableId = client.value("stableId").toString();
            best.appClass = client.value("class").toString();
            best.title = client.value("title").toString();
            best.rect = rect;
        }
    }
    best.found = bestOverlap > 0 && !best.address.isEmpty();
    return best;
}

double parseRmse(const QString &output) {
    static const QRegularExpression parenthesised(R"(\(([0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)\)\s*$)");
    static const QRegularExpression plain(R"(^\s*([0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)\s*$)");

    const QString text = output.trimmed();
    auto match = parenthesised.match(text);
    if (!match.hasMatch())
        match = plain.match(text);
    if (!match.hasMatch())
        return 1.0;
    bool ok = false;
    const double value = match.captured(1).toDouble(&ok);
    return ok ? value : 1.0;
}

// Kindle Cloud Reader's dark theme is light text on black. Inverting those
// pages makes a book-like PDF and reads better on paper; colourful pages
// (covers, illustrations) are left alone.
bool looksLikeDarkPage(const QImage &page) {
    const QImage small = page.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    double lightness = 0;
    double saturation = 0;
    int count = 0;
    for (int y = 0; y < small.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const QColor color(line[x]);
            lightness += color.lightnessF();
            saturation += color.saturationF();
            ++count;
        }
    }
    if (count == 0)
        return false;
    return lightness / count < 0.3 && saturation / count < 0.08;
}

bool looksLikeEndOfBook(const QString &text) {
    QString normalized = text.toLower();
    normalized.replace(QChar(0x2019), '\'');
    normalized.replace(QChar(0x2018), '\'');
    normalized.replace(QRegularExpression(R"(\s+)"), " ");

    // The card is a handful of words; a chapter that happens to contain one of
    // these phrases will be much longer.
    if (normalized.split(' ', Qt::SkipEmptyParts).size() > 80)
        return false;

    static const QStringList needles = {
        "you've reached the end",
        "you have reached the end",
        "reached the end of this book",
        "end of your sample",
        "end of this sample",
        "before you go",
        "back to top",
        "the end of this book",
    };
    for (const auto &needle : needles)
        if (normalized.contains(needle))
            return true;
    return false;
}

QString uniqueFilePath(const QString &path) {
    if (!QFileInfo::exists(path))
        return path;

    const QFileInfo info(path);
    const QString directory = info.absolutePath();
    const QString base = info.completeBaseName();
    const QString extension = info.suffix();
    for (int n = 2; n < 10000; ++n) {
        const QString candidate =
            directory + "/" + base + "-" + QString::number(n) +
            (extension.isEmpty() ? QString() : "." + extension);
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
    return path;
}

QString expandHome(const QString &path) {
    if (path == "~")
        return QDir::homePath();
    if (path.startsWith("~/"))
        return QDir::homePath() + path.mid(1);
    return path;
}

QString stateDirectory() {
    return QDir::homePath() + "/.local/state/bookcap";
}

QString stopFile() {
    return stateDirectory() + "/stop";
}

}  // namespace bookcap
