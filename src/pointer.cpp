#include "pointer.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>

#include <cerrno>
#include <cstring>
#include <ctime>

#include <wayland-client.h>

#include "wlr-virtual-pointer-client-protocol.h"

namespace {

struct WaylandState {
    wl_seat *seat = nullptr;
    zwlr_virtual_pointer_manager_v1 *manager = nullptr;
};

void handleGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface,
                  uint32_t version) {
    auto *state = static_cast<WaylandState *>(data);
    if (std::strcmp(interface, wl_seat_interface.name) == 0 && !state->seat) {
        state->seat = static_cast<wl_seat *>(
            wl_registry_bind(registry, name, &wl_seat_interface, version < 5 ? version : 5));
    } else if (std::strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0 &&
               !state->manager) {
        state->manager = static_cast<zwlr_virtual_pointer_manager_v1 *>(wl_registry_bind(
            registry, name, &zwlr_virtual_pointer_manager_v1_interface, 1));
    }
}

void handleGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener kRegistryListener = {handleGlobal, handleGlobalRemove};

uint32_t nowMs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint32_t(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

// One short-lived virtual pointer on a private Wayland connection. Keeping it
// separate from Qt's connection means clicks never depend on the app window
// being focused or even mapped.
class VirtualPointer {
public:
    VirtualPointer() {
        m_display = wl_display_connect(nullptr);
        if (!m_display)
            return;
        wl_registry *registry = wl_display_get_registry(m_display);
        wl_registry_add_listener(registry, &kRegistryListener, &m_state);
        wl_display_roundtrip(m_display);
        if (!m_state.manager) {
            wl_registry_destroy(registry);
            return;
        }
        m_pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(m_state.manager,
                                                                           m_state.seat);
        m_registry = registry;
        wl_display_roundtrip(m_display);
    }

    ~VirtualPointer() {
        if (m_pointer)
            zwlr_virtual_pointer_v1_destroy(m_pointer);
        if (m_state.manager)
            zwlr_virtual_pointer_manager_v1_destroy(m_state.manager);
        if (m_registry)
            wl_registry_destroy(m_registry);
        if (m_state.seat)
            wl_seat_destroy(m_state.seat);
        if (m_display) {
            wl_display_roundtrip(m_display);
            wl_display_disconnect(m_display);
        }
    }

    bool ok() const { return m_display && m_pointer; }

    void moveBy(double dx, double dy) {
        if (!m_pointer)
            return;
        zwlr_virtual_pointer_v1_motion(m_pointer, nowMs(), wl_fixed_from_double(dx),
                                       wl_fixed_from_double(dy));
        zwlr_virtual_pointer_v1_frame(m_pointer);
        wl_display_roundtrip(m_display);
        // The compositor applies input on its own tick; a short pause keeps a
        // click from landing at the old position.
        QThread::msleep(40);
    }

    void button(uint32_t state) {
        if (!m_pointer)
            return;
        constexpr uint32_t kButtonLeft = 0x110;  // BTN_LEFT
        zwlr_virtual_pointer_v1_button(m_pointer, nowMs(), kButtonLeft, state);
        zwlr_virtual_pointer_v1_frame(m_pointer);
        wl_display_roundtrip(m_display);
    }

private:
    wl_display *m_display = nullptr;
    wl_registry *m_registry = nullptr;
    WaylandState m_state;
    zwlr_virtual_pointer_v1 *m_pointer = nullptr;
};

bool moveTo(VirtualPointer &pointer, const QPoint &target, QString *error) {
    // The compositor applies pointer motion a frame or two later, so after
    // each relative move wait until the position actually changes (or stops
    // changing) before measuring what is left. Recomputing the delta every
    // round makes the move converge even when updates are slow.
    for (int attempt = 0; attempt < 6; ++attempt) {
        QPoint current;
        if (!bookcap::cursorPosition(&current)) {
            if (error)
                *error = QStringLiteral("Could not read the pointer position (hyprctl cursorpos).");
            return false;
        }
        const QPoint delta = target - current;
        if (delta.manhattanLength() <= 1)
            return true;
        pointer.moveBy(delta.x(), delta.y());
        const QPoint before = current;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 250) {
            QThread::msleep(20);
            QPoint now;
            if (!bookcap::cursorPosition(&now))
                break;
            if (now != before)
                break;
        }
    }
    QPoint current;
    if (bookcap::cursorPosition(&current) && (current - target).manhattanLength() <= 2)
        return true;
    if (error)
        *error = QStringLiteral("Could not move the pointer to %1,%2.").arg(target.x()).arg(target.y());
    return false;
}

}  // namespace

namespace bookcap {

bool cursorPosition(QPoint *position) {
    QProcess process;
    process.start(QStringLiteral("hyprctl"), {QStringLiteral("cursorpos")});
    if (!process.waitForStarted(3000) || !process.waitForFinished(3000))
        return false;
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return false;
    static const QRegularExpression pattern(R"(^\s*(-?\d+)\s*,\s*(-?\d+)\s*$)");
    const auto match = pattern.match(QString::fromUtf8(process.readAllStandardOutput()));
    if (!match.hasMatch())
        return false;
    if (position)
        *position = QPoint(match.captured(1).toInt(), match.captured(2).toInt());
    return true;
}

bool moveCursorTo(const QPoint &target, QString *error) {
    VirtualPointer pointer;
    if (!pointer.ok()) {
        if (error)
            *error = QStringLiteral("This compositor does not offer a virtual pointer.");
        return false;
    }
    return moveTo(pointer, target, error);
}

bool clickAt(const QPoint &target, QString *error) {
    VirtualPointer pointer;
    if (!pointer.ok()) {
        if (error)
            *error = QStringLiteral("This compositor does not offer a virtual pointer.");
        return false;
    }
    if (!moveTo(pointer, target, error))
        return false;
    pointer.button(WL_POINTER_BUTTON_STATE_PRESSED);
    QThread::msleep(50);
    pointer.button(WL_POINTER_BUTTON_STATE_RELEASED);
    return true;
}

bool drag(const QPoint &from, const QPoint &to, QString *error) {
    VirtualPointer pointer;
    if (!pointer.ok()) {
        if (error)
            *error = QStringLiteral("This compositor does not offer a virtual pointer.");
        return false;
    }
    if (!moveTo(pointer, from, error))
        return false;
    pointer.button(WL_POINTER_BUTTON_STATE_PRESSED);
    QThread::msleep(50);
    const int steps = 12;
    for (int step = 1; step <= steps; ++step) {
        const QPoint point = from + (to - from) * step / steps;
        QPoint current;
        if (cursorPosition(&current) && current != point)
            pointer.moveBy(point.x() - current.x(), point.y() - current.y());
    }
    QThread::msleep(60);
    pointer.button(WL_POINTER_BUTTON_STATE_RELEASED);
    return true;
}

}  // namespace bookcap
