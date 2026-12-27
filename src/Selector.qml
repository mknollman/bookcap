import QtQuick
import QtQuick.Controls

// Full-output frozen screenshot with a rubber-band selection. The same root
// item also handles "point" mode for picking the reader's Next button.
Item {
    id: root
    focus: true

    property real startX: -1
    property real startY: -1
    property real cursorX: 0
    property real cursorY: 0
    property bool dragging: startX >= 0
    property real selX: dragging ? Math.min(startX, cursorX) : 0
    property real selY: dragging ? Math.min(startY, cursorY) : 0
    property real selW: dragging ? Math.abs(cursorX - startX) : 0
    property real selH: dragging ? Math.abs(cursorY - startY) : 0

    Component.onCompleted: forceActiveFocus()

    Image {
        anchors.fill: parent
        source: imageUrl
        fillMode: Image.Stretch
        cache: false
        smooth: true
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.55)
    }

    // Undimmed copy inside the rubber band.
    Item {
        x: root.selX
        y: root.selY
        width: root.selW
        height: root.selH
        visible: root.dragging && root.selW > 0 && root.selH > 0
        clip: true

        Image {
            x: -root.selX
            y: -root.selY
            width: root.width
            height: root.height
            source: imageUrl
            fillMode: Image.Stretch
            cache: false
            smooth: true
        }
    }

    Rectangle {
        visible: root.dragging
        x: root.selX
        y: root.selY
        width: root.selW
        height: root.selH
        color: "transparent"
        border.color: theme.accent
        border.width: 2
    }

    Rectangle {
        visible: root.dragging && root.selW > 70 && root.selH > 28
        x: Math.min(root.selX + root.selW - width - 6, root.width - width - 8)
        y: root.selY + 6
        width: sizeLabel.implicitWidth + 14
        height: sizeLabel.implicitHeight + 8
        radius: Math.min(theme.radius, 6)
        color: theme.accent

        Label {
            id: sizeLabel
            anchors.centerIn: parent
            text: Math.round(root.selW) + " × " + Math.round(root.selH)
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: theme.accentForeground
        }
    }

    // Hint bar.
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 28
        width: hintLabel.implicitWidth + 32
        height: hintLabel.implicitHeight + 18
        radius: Math.min(theme.radius, 8)
        color: Qt.rgba(0, 0, 0, 0.72)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.18)

        Label {
            id: hintLabel
            anchors.centerIn: parent
            text: mode === "point"
                  ? qsTr("Click the reader's Next page button  ·  Esc cancels")
                  : qsTr("Drag to select the page area  ·  Esc or right-click cancels")
            font.pixelSize: 14
            color: "#ffffff"
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: mode === "point" ? Qt.PointingHandCursor : Qt.CrossCursor

        onPressed: (event) => {
            if (event.button === Qt.RightButton) {
                selector.cancel()
                return
            }
            if (mode === "point") {
                selector.acceptPoint(monitorX + event.x, monitorY + event.y)
                return
            }
            root.startX = event.x
            root.startY = event.y
            root.cursorX = event.x
            root.cursorY = event.y
        }

        onPositionChanged: (event) => {
            if (!root.dragging)
                return
            root.cursorX = Math.max(0, Math.min(root.width, event.x))
            root.cursorY = Math.max(0, Math.min(root.height, event.y))
        }

        onReleased: (event) => {
            if (mode !== "area" || !root.dragging || event.button !== Qt.LeftButton)
                return
            const w = Math.abs(root.cursorX - root.startX)
            const h = Math.abs(root.cursorY - root.startY)
            if (w >= 8 && h >= 8)
                selector.acceptArea(monitorX + root.selX, monitorY + root.selY, w, h)
            else {
                root.startX = -1
                root.startY = -1
            }
        }

        onCanceled: {
            root.startX = -1
            root.startY = -1
        }
    }

    Keys.onEscapePressed: selector.cancel()
    Shortcut {
        sequence: "Escape"
        onActivated: selector.cancel()
    }
}
