import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 780
    height: 760
    minimumWidth: 560
    minimumHeight: 520
    visible: true
    title: qsTr("bookcap")
    color: theme.background

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.primary: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property string banner: ""
    property bool typing: outputField.activeFocus || languageField.activeFocus

    // Once the surface exists, ask Hyprland to float it. A tiled window would
    // shrink the reader and move the page area out from under the selection.
    Timer {
        interval: 400
        running: true
        repeat: false
        onTriggered: backend.placeWindow()
    }

    Timer {
        id: placeTimer
        interval: 120
        repeat: false
        onTriggered: backend.placeWindow()
    }

    function formatTime(seconds) {
        const m = Math.floor(seconds / 60)
        const s = seconds % 60
        return m + ":" + (s < 10 ? "0" + s : s)
    }

    function showBanner(text) {
        window.banner = text
        bannerTimer.restart()
    }

    Connections {
        target: backend
        // Hide rather than minimize: a hidden surface cannot be captured and
        // stops taking part in tiling, so the reader keeps its full size.
        function onMinimizeRequested() { window.hide() }
        function onRestoreRequested() {
            window.show()
            window.raise()
            window.requestActivate()
            // Hiding the window unmaps it, and Hyprland re-tiles a remapped
            // window: put it back to floating before it can squeeze the reader.
            placeTimer.restart()
        }
        function onFailed(message) { window.showBanner(message) }
        function onFinished(path) {
            if (path !== "")
                window.showBanner(qsTr("Saved to %1").arg(path))
        }
    }

    Timer {
        id: bannerTimer
        interval: 7000
        onTriggered: window.banner = ""
    }

    Shortcut {
        sequence: "A"
        enabled: !backend.running && !window.typing
        onActivated: backend.selectArea()
    }
    Shortcut {
        sequence: "Space"
        enabled: !backend.running && !window.typing
        onActivated: backend.startScan()
    }
    Shortcut {
        sequence: "S"
        enabled: backend.running
        onActivated: backend.cancelScan()
    }
    Shortcut {
        sequence: "?"
        onActivated: window.helpVisible = !window.helpVisible
    }
    Shortcut {
        sequence: "Q"
        enabled: !backend.running && !window.typing
        onActivated: Qt.quit()
    }
    Shortcut {
        sequences: [StandardKey.Cancel]
        onActivated: window.helpVisible = false
    }

    component SectionLabel: Label {
        font.pixelSize: 11
        font.letterSpacing: 1.5
        font.capitalization: Font.AllUppercase
        font.weight: Font.DemiBold
        color: theme.accent
    }

    component Card: Rectangle {
        id: card
        Layout.fillWidth: true
        implicitHeight: cardColumn.implicitHeight + 32
        radius: Math.min(theme.radius, 10)
        color: Qt.lighter(theme.background, 1.18)
        border.width: 1
        border.color: Qt.lighter(theme.background, 1.4)

        default property alias content: cardColumn.data

        ColumnLayout {
            // Sized from the card, never anchored to it, so the card can ask
            // the layout for its implicit height without a binding loop.
            id: cardColumn
            x: 16
            y: 16
            width: parent.width - 32
            spacing: 10
        }
    }

    Flickable {
        id: scroller
        anchors.fill: parent
        contentWidth: width
        contentHeight: contentColumn.implicitHeight + 44
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
                id: contentColumn
                x: 22
                y: 22
                width: scroller.width - 44
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    ColumnLayout {
                        spacing: 2
                        Label {
                            text: "bookcap"
                            font.pixelSize: 30
                            font.weight: Font.DemiBold
                            color: theme.foreground
                        }
                        Label {
                            text: qsTr("Turn the pages of a web book reader into one searchable PDF")
                            font.pixelSize: 13
                            color: theme.foreground
                            opacity: 0.6
                        }
                    }
                    Item { Layout.fillWidth: true }
                    Button {
                        text: "?"
                        flat: true
                        font.pixelSize: 18
                        onClicked: window.helpVisible = true
                    }
                }

                Card {
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Rectangle {
                            width: 24
                            height: 24
                            radius: 12
                            color: theme.accent
                            Label {
                                anchors.centerIn: parent
                                text: "1"
                                font.bold: true
                                font.pixelSize: 12
                                color: theme.accentForeground
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Open your book in Kindle Cloud Reader, go to page one, and leave the reader in page view. bookcap hides itself, focuses the reader window, and turns pages with the Right arrow key.")
                            wrapMode: Text.WordWrap
                            color: theme.foreground
                            opacity: 0.85
                        }
                    }
                }

                Card {
                    RowLayout {
                        Layout.fillWidth: true
                        SectionLabel { text: qsTr("Page area") }
                        Item { Layout.fillWidth: true }
                        Label {
                            visible: backend.areaValid
                            text: backend.areaText
                            font.pixelSize: 12
                            color: theme.foreground
                            opacity: 0.5
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 14

                        Rectangle {
                            Layout.preferredWidth: 250
                            Layout.preferredHeight: 170
                            radius: Math.min(theme.radius, 6)
                            color: Qt.lighter(theme.background, 1.1)
                            border.width: 1
                            border.color: Qt.lighter(theme.background, 1.5)

                            Image {
                                anchors.fill: parent
                                anchors.margins: 8
                                source: backend.previewUrl
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                cache: false
                                visible: backend.areaValid
                            }
                            Label {
                                anchors.centerIn: parent
                                width: parent.width - 30
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                visible: !backend.areaValid
                                text: qsTr("No page area selected")
                                color: theme.foreground
                                opacity: 0.45
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 10

                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: theme.foreground
                                opacity: 0.75
                                text: backend.areaValid
                                    ? qsTr("Check the preview. If it includes the browser toolbar or the Kindle sidebar, select a tighter box.")
                                    : qsTr("Drag a box around the page text only — not the browser toolbar or the Kindle sidebar. The box is remembered between runs.")
                            }

                            Button {
                                text: backend.areaValid ? qsTr("Select again (A)")
                                                        : qsTr("Select page area (A)")
                                highlighted: !backend.areaValid
                                enabled: !backend.running
                                onClicked: backend.selectArea()
                            }
                        }
                    }
                }

                Card {
                    SectionLabel { text: qsTr("Output") }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Label {
                                text: qsTr("PDF file")
                                font.pixelSize: 11
                                color: theme.foreground
                                opacity: 0.55
                            }
                            TextField {
                                id: outputField
                                Layout.fillWidth: true
                                text: backend.output
                                enabled: !backend.running
                                selectByMouse: true
                                // Long paths scroll to the cursor; show the
                                // beginning of the path while it is idle.
                                onActiveFocusChanged: if (!activeFocus) cursorPosition = 0
                                Component.onCompleted: cursorPosition = 0
                                onEditingFinished: backend.output = text
                            }
                        }

                        ColumnLayout {
                            Layout.preferredWidth: 120
                            spacing: 4
                            Label {
                                text: qsTr("Language")
                                font.pixelSize: 11
                                color: theme.foreground
                                opacity: 0.55
                            }
                            TextField {
                                id: languageField
                                Layout.fillWidth: true
                                text: backend.language
                                enabled: !backend.running
                                selectByMouse: true
                                onEditingFinished: backend.language = text
                            }
                        }
                    }
                }

                Card {
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 14

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Label {
                                text: backend.status
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                                color: theme.foreground
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text !== ""
                                text: backend.detail
                                wrapMode: Text.WordWrap
                                font.pixelSize: 12
                                color: theme.foreground
                                opacity: 0.65
                            }
                            Label {
                                visible: backend.running || backend.pages > 0
                                text: qsTr("%1 pages · %2 elapsed")
                                          .arg(backend.pages)
                                          .arg(window.formatTime(backend.seconds))
                                font.pixelSize: 13
                                color: theme.accent
                            }
                        }

                        Button {
                            text: qsTr("Start scanning (Space)")
                            highlighted: true
                            enabled: backend.areaValid && backend.problems.length === 0
                            visible: !backend.running
                            onClicked: backend.startScan()
                        }
                        Button {
                            text: qsTr("Stop (S)")
                            visible: backend.running
                            onClicked: backend.cancelScan()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: backend.hasResult
                        spacing: 10

                        Label {
                            Layout.fillWidth: true
                            text: backend.resultPath
                            elide: Text.ElideMiddle
                            font.pixelSize: 12
                            color: theme.foreground
                            opacity: 0.6
                        }
                        Button {
                            text: qsTr("Open PDF")
                            enabled: backend.hasResult
                            onClicked: backend.openResult()
                        }
                        Button {
                            text: qsTr("Show captures")
                            flat: true
                            enabled: backend.hasResult
                            onClicked: backend.openSession()
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: backend.problems.length > 0
                    implicitHeight: problemColumn.implicitHeight + 24
                    radius: Math.min(theme.radius, 8)
                    color: Qt.rgba(1, 0.35, 0.15, 0.12)
                    border.width: 1
                    border.color: Qt.rgba(1, 0.35, 0.15, 0.35)

                    ColumnLayout {
                        id: problemColumn
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 4
                        Label {
                            text: qsTr("bookcap needs a few things before it can scan:")
                            font.weight: Font.DemiBold
                            color: theme.foreground
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "• " + backend.problems.join("\n• ")
                            wrapMode: Text.WordWrap
                            color: theme.foreground
                            opacity: 0.8
                        }
                    }
                }

        }
    }

    Rectangle {
        id: bannerBox
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 18
        width: Math.min(window.width - 60, 520)
        height: bannerLabel.implicitHeight + 22
        radius: Math.min(theme.radius, 8)
        color: theme.accent
        visible: window.banner !== ""
        z: 50

        Label {
            id: bannerLabel
            anchors.fill: parent
            anchors.margins: 11
            text: window.banner
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.WordWrap
            elide: Text.ElideMiddle
            color: theme.accentForeground
            font.pixelSize: 12
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.7)
        visible: window.helpVisible
        z: 100

        MouseArea {
            anchors.fill: parent
            onClicked: window.helpVisible = false
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 60, 440)
            height: helpColumn.implicitHeight + 40
            radius: Math.min(theme.radius, 12)
            color: Qt.lighter(theme.background, 1.3)
            border.width: 1
            border.color: Qt.lighter(theme.background, 1.6)

            ColumnLayout {
                id: helpColumn
                anchors.fill: parent
                anchors.margins: 20
                spacing: 10

                Label {
                    text: qsTr("Shortcuts")
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: theme.foreground
                }

                GridLayout {
                    columns: 2
                    columnSpacing: 24
                    rowSpacing: 6

                    Label { text: "A"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Select the page area"); color: theme.foreground }
                    Label { text: "Space"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Start scanning"); color: theme.foreground }
                    Label { text: "S"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Stop scanning"); color: theme.foreground }
                    Label { text: "?"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("This list"); color: theme.foreground }
                    Label { text: "Q"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Quit"); color: theme.foreground }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: theme.foreground
                    opacity: 0.6
                    text: qsTr("A scan can also be stopped from a terminal with “bookcap stop”. Captured pages and a plain-text copy stay in the session folder.")
                }
            }
        }
    }
}
