// A snip-style screen selector. Each monitor gets a frozen screenshot in a
// layer-shell overlay; the user drags a box (or clicks a point) and the result
// comes back in Hyprland layout coordinates. Built in because slurp's overlay
// does not appear on Hyprland 0.57.
#pragma once

#include <QList>
#include <QObject>
#include <QPoint>
#include <QQuickView>
#include <QRect>

class Theme;

class Selector : public QObject {
    Q_OBJECT

public:
    enum class Mode { Area, Point };

    explicit Selector(Theme *theme, QObject *parent = nullptr);
    ~Selector() override;

    bool start(Mode mode);
    bool active() const { return !m_views.isEmpty(); }

public slots:
    // Called from Selector.qml with coordinates already in layout space.
    void acceptArea(qreal x, qreal y, qreal w, qreal h);
    void acceptPoint(qreal x, qreal y);
    void cancel();

signals:
    void areaPicked(const QRect &area);
    void pointPicked(const QPoint &point);
    void cancelled();
    void failed(const QString &message);

private:
    struct View {
        QQuickView *view = nullptr;
        QString imagePath;
    };

    void close();

    Theme *m_theme = nullptr;
    QList<View> m_views;
    Mode m_mode = Mode::Area;
};
