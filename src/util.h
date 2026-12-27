// Small, side-effect free helpers shared by the scanner and the tests.
#pragma once

#include <QByteArray>
#include <QImage>
#include <QRect>
#include <QString>

namespace bookcap {

// A screen region in Hyprland layout coordinates. slurp prints those, and grim
// captures them, so the two agree even across monitors with different scales.
struct Area {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool valid() const { return w > 0 && h > 0; }
    QRect rect() const { return QRect(x, y, w, h); }
    QString grimGeometry() const { return QString("%1,%2 %3x%4").arg(x).arg(y).arg(w).arg(h); }
    QString display() const { return QString("%1 × %2 at %3, %4").arg(w).arg(h).arg(x).arg(y); }
};

// True when the area lies (almost entirely) inside one of the monitors the
// compositor currently reports. A selection remembered from another monitor
// layout must not be reused once screens are unplugged or rearranged.
bool areaOnScreen(const Area &area, const QByteArray &monitorsJson,
                  double minCoverage = 0.9);

// Reads slurp's "x y w h" (also "x,y wxh"). An empty or unusable selection is
// an invalid Area rather than an error, because cancelling slurp is normal.
Area parseArea(const QString &text);

struct WindowTarget {
    QString address;
    QString stableId;
    QString appClass;
    QString title;
    QRect rect;
    bool found = false;
};

// Picks the visible window that best covers the area, ignoring our own window.
// A page area almost always sits inside the reader window; choosing by overlap
// keeps working when the window is partially off screen.
WindowTarget findTargetWindow(const QByteArray &clientsJson, const Area &area,
                              const QString &excludeClass);

// ImageMagick prints "1234.5 (0.0193)" for RMSE. Returns the normalized value,
// or a value >= 1 when the output cannot be read (so callers treat it as
// "images differ" and never stop early).
double parseRmse(const QString &output);

// Kindle Cloud Reader's dark theme is light text on black. Such a page is
// inverted before OCR so the PDF looks like a paper book; colourful pages
// (covers, illustrations) are left as they are.
bool looksLikeDarkPage(const QImage &page);

// Kindle Cloud Reader ends a book with a UI card instead of a page. Treating
// that card as a page would put "You've reached the end" in the PDF, so it is
// recognised from OCR text. Only short pages are considered, since those
// phrases can legitimately appear inside a real book.
bool looksLikeEndOfBook(const QString &text);

// voxtype prints progress lines to stdout before the recognised text. Strip
// those so only the transcript lands in the saved file.
QString cleanTranscriptionOutput(const QString &output);

// Returns path, or path with -2, -3, ... before the extension when it is taken.
// Nothing is ever overwritten.
QString uniqueFilePath(const QString &path);

QString expandHome(const QString &path);

// ~/.local/state/bookcap; created on demand by the scanner.
QString stateDirectory();
// The file `bookcap stop` touches to stop a running scan from a terminal.
QString stopFile();

}  // namespace bookcap
