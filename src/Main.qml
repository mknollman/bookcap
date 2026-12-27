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
    onActiveChanged: {
        if (!active)
            return
        backend.refreshProblems()
        // Don't let a text field grab focus on launch, or Space/A/S would be
        // typed into it instead of running the shortcut.
        if (!window.typing)
            scroller.forceActiveFocus()
    }

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.primary: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property string banner: ""
    property bool typing: outputField.activeFocus || languageField.activeFocus
                           || audioOutputField.activeFocus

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
            scroller.forceActiveFocus()
            // Hiding the window unmaps it, and Hyprland re-tiles a remapped
            // window: put it back to floating before it can squeeze the reader.
            placeTimer.restart()
        }
        function onModeChanged() {
            scroller.forceActiveFocus()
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
        sequence: "1"
        enabled: backend.mode === "" && !window.typing
        onActivated: backend.chooseMode("screen")
    }
    Shortcut {
        sequence: "2"
        enabled: backend.mode === "" && !window.typing
        onActivated: backend.chooseMode("audio")
    }
    Shortcut {
        sequence: "A"
        enabled: backend.mode === "screen" && !backend.running && !window.typing
        onActivated: backend.selectArea()
    }
    Shortcut {
        sequence: "N"
        enabled: backend.mode === "screen" && !backend.running && !window.typing
        onActivated: backend.selectNextButton()
    }
    Shortcut {
        sequence: "Space"
        enabled: !window.typing && (backend.mode === "audio"
                  || (backend.mode === "screen" && !backend.running))
        onActivated: {
            if (backend.mode === "audio") {
                if (backend.running)
                    backend.stopWork()
                else
                    backend.startRecording()
            } else if (backend.mode === "screen" && !backend.running) {
                backend.startScan()
            }
        }
    }
    Shortcut {
        sequence: "S"
        enabled: backend.running
        onActivated: backend.stopWork()
    }
    Shortcut {
        sequence: "Escape"
        enabled: !window.typing && !backend.running && backend.mode !== ""
        onActivated: backend.showChooser()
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

    component ProblemsBox: Rectangle {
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
                text: qsTr("bookcap needs a few things before it can continue:")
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

    Flickable {
        id: scroller
        anchors.fill: parent
        focus: true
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

            // ---------------------------------------------------------------
            // Start screen: choose what to capture.
            // ---------------------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: backend.mode === ""

                ColumnLayout {
                    spacing: 2
                    Label {
                        text: "bookcap"
                        font.pixelSize: 30
                        font.weight: Font.DemiBold
                        color: theme.foreground
                    }
                    Label {
                        text: qsTr("Turn a book on screen or an audiobook into a searchable PDF")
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

            Label {
                visible: backend.mode === ""
                Layout.fillWidth: true
                Layout.topMargin: 8
                text: qsTr("What are you capturing?")
                font.pixelSize: 18
                font.weight: Font.DemiBold
                color: theme.foreground
            }

            RowLayout {
                visible: backend.mode === ""
                Layout.fillWidth: true
                spacing: 14

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 230
                    radius: Math.min(theme.radius, 10)
                    color: Qt.lighter(theme.background, 1.18)
                    border.width: 2
                    border.color: screenMouse.containsMouse ? theme.accent
                                                           : Qt.lighter(theme.background, 1.45)

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 20
                        spacing: 10

                        SectionLabel { text: qsTr("1 · Book on screen") }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Capture pages from any reader, scanned book, or PDF on screen. Select the page area, then either click a Next button on screen or use a key. Pages are OCR'd into one searchable PDF.")
                            color: theme.foreground
                            opacity: 0.8
                            font.pixelSize: 13
                        }
                        Item { Layout.fillHeight: true }
                        Button {
                            Layout.fillWidth: true
                            text: qsTr("Capture a book on screen (1)")
                            highlighted: true
                            onClicked: backend.chooseMode("screen")
                        }
                    }

                    MouseArea {
                        id: screenMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        z: -1
                        onClicked: backend.chooseMode("screen")
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 230
                    radius: Math.min(theme.radius, 10)
                    color: Qt.lighter(theme.background, 1.18)
                    border.width: 2
                    border.color: audioMouse.containsMouse ? theme.accent
                                                          : Qt.lighter(theme.background, 1.45)

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 20
                        spacing: 10

                        SectionLabel { text: qsTr("2 · Audiobook") }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Record an audiobook playing on this computer (the sound coming out of your output, not the microphone) and transcribe it locally into a searchable PDF.")
                            color: theme.foreground
                            opacity: 0.8
                            font.pixelSize: 13
                        }
                        Item { Layout.fillHeight: true }
                        Button {
                            Layout.fillWidth: true
                            text: qsTr("Record an audiobook (2)")
                            highlighted: true
                            onClicked: backend.chooseMode("audio")
                        }
                    }

                    MouseArea {
                        id: audioMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        z: -1
                        onClicked: backend.chooseMode("audio")
                    }
                }
            }

            ProblemsBox { visible: backend.mode === "" && backend.problems.length > 0 }

            // ---------------------------------------------------------------
            // Screen-book mode
            // ---------------------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: backend.mode === "screen"

                ColumnLayout {
                    spacing: 2
                    Label {
                        text: "bookcap"
                        font.pixelSize: 30
                        font.weight: Font.DemiBold
                        color: theme.foreground
                    }
                    Label {
                        text: qsTr("Book on screen · one searchable PDF")
                        font.pixelSize: 13
                        color: theme.foreground
                        opacity: 0.6
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Change source (Esc)")
                    flat: true
                    enabled: !backend.running
                    onClicked: backend.showChooser()
                }
                Button {
                    text: "?"
                    flat: true
                    font.pixelSize: 18
                    onClicked: window.helpVisible = true
                }
            }

            // ---------------------------------------------------------------
            // Status / actions
            // ---------------------------------------------------------------
            Card {
                visible: backend.mode === "screen"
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
                            visible: backend.mode === "screen" && (backend.running || backend.pages > 0)
                            text: qsTr("%1 pages · %2 elapsed")
                                      .arg(backend.pages)
                                      .arg(window.formatTime(backend.seconds))
                            font.pixelSize: 13
                            color: theme.accent
                        }
                        Label {
                            visible: backend.mode === "audio" && (backend.running || backend.pages > 0)
                            text: backend.activity === "transcribing"
                                ? qsTr("%1 segments transcribed · %2 elapsed")
                                      .arg(backend.pages)
                                      .arg(window.formatTime(backend.seconds))
                                : qsTr("Recording · %1 elapsed")
                                      .arg(window.formatTime(backend.seconds))
                            font.pixelSize: 13
                            color: theme.accent
                        }
                    }

                    // Screen actions
                    Button {
                        text: qsTr("Start scanning (Space)")
                        highlighted: true
                        visible: backend.mode === "screen" && !backend.running
                        enabled: backend.areaValid && backend.problems.length === 0
                                 && (backend.turnMode !== "click" || backend.clickPointValid)
                        onClicked: backend.startScan()
                    }
                    Button {
                        text: qsTr("Stop (S)")
                        visible: backend.mode === "screen" && backend.running
                        onClicked: backend.stopWork()
                    }

                    // Audio actions
                    Button {
                        text: qsTr("Start recording (Space)")
                        highlighted: true
                        visible: backend.mode === "audio" && !backend.running
                        enabled: backend.problems.length === 0
                        onClicked: backend.startRecording()
                    }
                    Button {
                        text: qsTr("Stop & transcribe (Space)")
                        visible: backend.mode === "audio" && backend.activity === "recording"
                        onClicked: backend.stopWork()
                    }
                    Button {
                        text: qsTr("Stop & save (S)")
                        visible: backend.mode === "audio" && backend.activity === "transcribing"
                        onClicked: backend.stopWork()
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
                        text: backend.mode === "audio" ? qsTr("Show files") : qsTr("Show captures")
                        flat: true
                        enabled: backend.hasResult
                        onClicked: backend.openSession()
                    }
                }
            }

            Card {
                visible: backend.mode === "screen"
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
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
                        text: qsTr("Open the book in any reader on screen — Kindle Cloud Reader, Google Books, a PDF or scanned book viewer — at page one, in single-page view. BookCap hides itself, turns the pages, and reads each one with OCR.")
                        wrapMode: Text.WordWrap
                        color: theme.foreground
                        opacity: 0.85
                    }
                }
            }

            Card {
                visible: backend.mode === "screen"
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
                                ? qsTr("Check the preview. If it includes the browser toolbar or a reader sidebar, select a tighter box.")
                                : qsTr("Press the button and drag a box around the page text on the screen — not the browser toolbar or a reader sidebar. The box may be on any monitor.")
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
                visible: backend.mode === "screen"
                SectionLabel { text: qsTr("Turning pages") }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        text: qsTr("Next button on screen")
                        highlighted: backend.turnMode === "click"
                        enabled: !backend.running
                        onClicked: backend.turnMode = "click"
                    }
                    Button {
                        text: qsTr("Keyboard key")
                        highlighted: backend.turnMode === "key"
                        enabled: !backend.running
                        onClicked: backend.turnMode = "key"
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    visible: backend.turnMode === "click"

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: theme.foreground
                        opacity: 0.75
                        text: backend.clickPointValid
                            ? qsTr("BookCap clicks the button at %1 after every page. Pick it again if the reader window moves.").arg(backend.clickPointText)
                            : qsTr("Point at the reader's Next page button — the arrow or button you would click to turn the page.")
                    }
                    Button {
                        text: backend.clickPointValid ? qsTr("Pick again (N)")
                                                      : qsTr("Pick Next button (N)")
                        highlighted: !backend.clickPointValid
                        enabled: !backend.running
                        onClicked: backend.selectNextButton()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    visible: backend.turnMode === "key"

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: theme.foreground
                        opacity: 0.75
                        text: qsTr("The key that turns the page in your reader. Press Right arrow while the reader is focused to check.")
                    }
                    ComboBox {
                        id: turnKeyBox
                        Layout.preferredWidth: 170
                        enabled: !backend.running
                        model: [
                            { text: qsTr("Right arrow"), value: "Right" },
                            { text: qsTr("Page Down"), value: "Next" },
                            { text: qsTr("Page Up"), value: "Prior" },
                            { text: qsTr("Space"), value: "space" },
                            { text: qsTr("Down arrow"), value: "Down" },
                            { text: "J", value: "j" },
                            { text: "P", value: "p" }
                        ]
                        textRole: "text"
                        valueRole: "value"
                        Component.onCompleted: {
                            const index = indexOfValue(backend.turnKey)
                            currentIndex = index >= 0 ? index : 0
                        }
                        onActivated: backend.turnKey = currentValue
                    }
                }
            }

            // ---------------------------------------------------------------
            // Audio (audiobook) mode
            // ---------------------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: backend.mode === "audio"

                ColumnLayout {
                    spacing: 2
                    Label {
                        text: "bookcap"
                        font.pixelSize: 30
                        font.weight: Font.DemiBold
                        color: theme.foreground
                    }
                    Label {
                        text: qsTr("Audiobook · local speech-to-text")
                        font.pixelSize: 13
                        color: theme.foreground
                        opacity: 0.6
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Change source (Esc)")
                    flat: true
                    enabled: !backend.running
                    onClicked: backend.showChooser()
                }
                Button {
                    text: "?"
                    flat: true
                    font.pixelSize: 18
                    onClicked: window.helpVisible = true
                }
            }

            // ---------------------------------------------------------------
            // Status / actions
            // ---------------------------------------------------------------
            Card {
                visible: backend.mode === "audio"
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
                            visible: backend.mode === "screen" && (backend.running || backend.pages > 0)
                            text: qsTr("%1 pages · %2 elapsed")
                                      .arg(backend.pages)
                                      .arg(window.formatTime(backend.seconds))
                            font.pixelSize: 13
                            color: theme.accent
                        }
                        Label {
                            visible: backend.mode === "audio" && (backend.running || backend.pages > 0)
                            text: backend.activity === "transcribing"
                                ? qsTr("%1 segments transcribed · %2 elapsed")
                                      .arg(backend.pages)
                                      .arg(window.formatTime(backend.seconds))
                                : qsTr("Recording · %1 elapsed")
                                      .arg(window.formatTime(backend.seconds))
                            font.pixelSize: 13
                            color: theme.accent
                        }
                    }

                    // Screen actions
                    Button {
                        text: qsTr("Start scanning (Space)")
                        highlighted: true
                        visible: backend.mode === "screen" && !backend.running
                        enabled: backend.areaValid && backend.problems.length === 0
                                 && (backend.turnMode !== "click" || backend.clickPointValid)
                        onClicked: backend.startScan()
                    }
                    Button {
                        text: qsTr("Stop (S)")
                        visible: backend.mode === "screen" && backend.running
                        onClicked: backend.stopWork()
                    }

                    // Audio actions
                    Button {
                        text: qsTr("Start recording (Space)")
                        highlighted: true
                        visible: backend.mode === "audio" && !backend.running
                        enabled: backend.problems.length === 0
                        onClicked: backend.startRecording()
                    }
                    Button {
                        text: qsTr("Stop & transcribe (Space)")
                        visible: backend.mode === "audio" && backend.activity === "recording"
                        onClicked: backend.stopWork()
                    }
                    Button {
                        text: qsTr("Stop & save (S)")
                        visible: backend.mode === "audio" && backend.activity === "transcribing"
                        onClicked: backend.stopWork()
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
                        text: backend.mode === "audio" ? qsTr("Show files") : qsTr("Show captures")
                        flat: true
                        enabled: backend.hasResult
                        onClicked: backend.openSession()
                    }
                }
            }

            Card {
                visible: backend.mode === "audio"
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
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
                        wrapMode: Text.WordWrap
                        text: qsTr("Play the audiobook on this computer, then start recording. BookCap records the computer's audio — not the microphone — and after you press stop, turns it into text on this computer with voxtype.")
                        color: theme.foreground
                        opacity: 0.85
                    }
                }
            }

            Card {
                visible: backend.mode === "audio"
                SectionLabel { text: qsTr("Recording") }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Label {
                            text: qsTr("Audio source")
                            font.pixelSize: 11
                            color: theme.foreground
                            opacity: 0.55
                        }
                        ComboBox {
                            Layout.fillWidth: true
                            enabled: !backend.running
                            model: backend.audioSources.length > 0 ? backend.audioSources
                                                                    : [qsTr("Default audio output")]
                            currentIndex: Math.max(0, backend.audioSources.indexOf(backend.audioSource))
                            onActivated: {
                                if (backend.audioSources.length > 0)
                                    backend.audioSource = backend.audioSources[currentIndex]
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Label {
                            text: qsTr("Transcript PDF")
                            font.pixelSize: 11
                            color: theme.foreground
                            opacity: 0.55
                        }
                        TextField {
                            id: audioOutputField
                            Layout.fillWidth: true
                            text: backend.audioOutput
                            enabled: !backend.running
                            selectByMouse: true
                            onActiveFocusChanged: if (!activeFocus) cursorPosition = 0
                            Component.onCompleted: cursorPosition = 0
                            onAccepted: { focus = false; backend.audioOutput = text }
                            onEditingFinished: backend.audioOutput = text
                            Keys.onEscapePressed: focus = false
                        }
                    }
                }
            }

            // ---------------------------------------------------------------
            // Output (screen mode)
            // ---------------------------------------------------------------
            Card {
                visible: backend.mode === "screen"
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
                            onAccepted: { focus = false; backend.output = text }
                            onEditingFinished: backend.output = text
                            Keys.onEscapePressed: focus = false
                        }
                    }

                    ColumnLayout {
                        Layout.preferredWidth: 120
                        spacing: 4
                        Label {
                            text: qsTr("OCR language")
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
                            onAccepted: { focus = false; backend.language = text }
                            onEditingFinished: backend.language = text
                            Keys.onEscapePressed: focus = false
                        }
                    }
                }
            }

            ProblemsBox { visible: backend.mode !== "" && backend.problems.length > 0 }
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
            width: Math.min(parent.width - 60, 460)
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

                    Label { text: "1 / 2"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Choose book on screen or audiobook"); color: theme.foreground }
                    Label { text: "A"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Select the page area (screen)"); color: theme.foreground }
                    Label { text: "N"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Pick the on-screen Next button"); color: theme.foreground }
                    Label { text: "Space"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Start scanning · start or stop recording"); color: theme.foreground }
                    Label { text: "S"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Stop the running scan or recording"); color: theme.foreground }
                    Label { text: "Esc"; color: theme.accent; font.weight: Font.DemiBold }
                    Label { text: qsTr("Back to the source choice"); color: theme.foreground }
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
                    text: qsTr("A scan can also be stopped from a terminal with “bookcap stop”. Captured pages and a plain-text copy stay in the session folder. Audiobook recordings are transcribed with voxtype after you stop.")
                }
            }
        }
    }
}
