// Pointer clicks without root, so BookCap can press an on-screen "Next page"
// button in any reader. Uses Hyprland's wlr virtual-pointer protocol over a
// separate Wayland connection.
#pragma once

#include <QPoint>
#include <QString>

namespace bookcap {

// Reads the current pointer position in Hyprland layout coordinates.
bool cursorPosition(QPoint *position);

// Moves the pointer to (x, y) without clicking.
bool moveCursorTo(const QPoint &target, QString *error = nullptr);

// Moves the pointer to (x, y) and left-clicks there.
bool clickAt(const QPoint &target, QString *error = nullptr);

// Presses, moves through the given points, and releases the left button.
bool drag(const QPoint &from, const QPoint &to, QString *error = nullptr);

}  // namespace bookcap
