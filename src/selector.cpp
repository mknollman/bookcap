#include "selector.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQuickItem>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>

#include <LayerShellQt/window.h>

#include "theme.h"

Selector::Selector(Theme *theme, QObject *parent) : QObject(parent), m_theme(theme) {}

Selector::~Selector() {
    close();
}

bool Selector::start(Mode mode) {
    close();
    m_mode = mode;

    const QString grim = QStandardPaths::findExecutable("grim");
    if (grim.isEmpty()) {
        emit failed(tr("grim is missing, so the screen cannot be captured for selection."));
        return false;
    }

    const QList<QScreen *> screens = QGuiApplication::screens();
    QString error;
    for (QScreen *screen : screens) {
        const QString name = screen->name();
        if (name.isEmpty())
            continue;
        const QString imagePath = QDir::tempPath() +
                                  QString("/bookcap-select-%1-%2.png")
                                      .arg(QCoreApplication::applicationPid())
                                      .arg(name);
        QFile::remove(imagePath);
        QProcess grab;
        grab.start(grim, {"-o", name, "-t", "png", imagePath});
        if (!grab.waitForStarted(3000) || !grab.waitForFinished(8000) ||
            grab.exitStatus() != QProcess::NormalExit || grab.exitCode() != 0 ||
            !QFile::exists(imagePath)) {
            error = QString::fromUtf8(grab.readAllStandardError()).trimmed();
            QFile::remove(imagePath);
            continue;
        }

        auto *view = new QQuickView();
        view->setColor(Qt::black);
        view->setResizeMode(QQuickView::SizeRootObjectToView);
        // Layer-shell sizes the surface from the compositor's configure event,
        // which Qt does not turn into a window resize on its own; tell the
        // view its size up front so the QML root is not 0x0 and paints nothing.
        view->resize(screen->geometry().size());
        view->setFlags(Qt::FramelessWindowHint);

        if (auto *layer = LayerShellQt::Window::get(view)) {
            layer->setLayer(LayerShellQt::Window::LayerOverlay);
            LayerShellQt::Window::Anchors anchors;
            anchors |= LayerShellQt::Window::AnchorTop;
            anchors |= LayerShellQt::Window::AnchorBottom;
            anchors |= LayerShellQt::Window::AnchorLeft;
            anchors |= LayerShellQt::Window::AnchorRight;
            layer->setAnchors(anchors);
            layer->setExclusiveZone(-1);
            layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
            layer->setScreen(screen);
            layer->setScope(QStringLiteral("bookcap-selector"));
        } else {
            error = tr("Layer-shell is not available, so the selector cannot cover the screen.");
            delete view;
            QFile::remove(imagePath);
            continue;
        }

        QQmlContext *context = view->rootContext();
        context->setContextProperty("theme", m_theme);
        context->setContextProperty("selector", this);
        context->setContextProperty("mode", mode == Mode::Area ? QStringLiteral("area")
                                                               : QStringLiteral("point"));
        context->setContextProperty("monitorX", screen->geometry().x());
        context->setContextProperty("monitorY", screen->geometry().y());
        context->setContextProperty("imageUrl", QUrl::fromLocalFile(imagePath));

        view->setSource(QUrl(QStringLiteral("qrc:/Selector.qml")));
        if (view->status() != QQuickView::Ready) {
            error = tr("Could not load the selection overlay.");
            delete view;
            QFile::remove(imagePath);
            continue;
        }
        view->show();
        view->requestActivate();
        m_views.append({view, imagePath});
    }

    if (m_views.isEmpty()) {
        if (!error.isEmpty())
            emit failed(tr("Could not open the selection overlay: %1").arg(error));
        else
            emit failed(tr("No screen was available to select from."));
        return false;
    }
    return true;
}

void Selector::acceptArea(qreal x, qreal y, qreal w, qreal h) {
    const QRect area(qRound(x), qRound(y), qRound(w), qRound(h));
    close();
    if (area.width() < 4 || area.height() < 4) {
        emit cancelled();
        return;
    }
    emit areaPicked(area);
}

void Selector::acceptPoint(qreal x, qreal y) {
    const QPoint point(qRound(x), qRound(y));
    close();
    emit pointPicked(point);
}

void Selector::cancel() {
    if (m_views.isEmpty())
        return;
    close();
    emit cancelled();
}

void Selector::close() {
    const QList<View> views = m_views;
    m_views.clear();
    for (const View &entry : views) {
        if (entry.view) {
            entry.view->hide();
            entry.view->deleteLater();
        }
        if (!entry.imagePath.isEmpty())
            QFile::remove(entry.imagePath);
    }
}
