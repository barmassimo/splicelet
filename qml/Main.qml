import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: root
    required property var preview
    signal dragControlChanged(bool pressed)
    onDragControlChanged: pressed => editTimeline.updateDragControl(pressed)
    readonly property alias uiTheme: theme
    property bool allowClose: false
    property bool pendingClosing: false
    property var pendingAction: null
    readonly property bool fullScreen: visibility === Window.FullScreen
    property bool restoreMaximized: false
    readonly property bool fileDialogsClosed: !preview.openingProject && !picker.visible
        && !projectPicker.visible && !projectSavePicker.visible && !projectErrorDialog.visible
        && !savePicker.visible && !exportOptions.visible && !overwriteDialog.visible && !discardDialog.visible && !about.visible
        && !spaceDialog.visible && !shortcutsDialog.visible && !editTimeline.markerPopupOpen
    readonly property bool transportKeysEnabled: fileDialogsClosed && !properties.editing && !timeField.activeFocus
    readonly property bool canOpenProject: !preview.importing && !preview.exporting && transportKeysEnabled
    Theme { id: theme }
    visible: true
    width: 1120; height: 790
    minimumWidth: 760; minimumHeight: 560
    title: "Splicelet — " + preview.projectName + (preview.dirty ? " *" : "")
    font.family: "Segoe UI"
    color: theme.window
    MouseArea {
        anchors.fill: parent
        z: 100
        visible: editTimeline.clipDragging
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        cursorShape: editTimeline.copyingClip ? Qt.DragCopyCursor : Qt.ClosedHandCursor
    }
    palette.window: theme.surface
    palette.windowText: theme.text
    palette.text: theme.text
    palette.buttonText: theme.text
    palette.button: theme.surface
    palette.base: theme.surface
    palette.highlight: theme.accent
    readonly property color ink: theme.text
    readonly property color mutedInk: theme.muted
    readonly property color accent: theme.accent
    component ActionButton: Button {
        id: control
        implicitWidth: Math.max(44, implicitContentWidth + 24)
        background: Rectangle {
            radius: 6
            color: control.highlighted && control.enabled ? theme.accent
                : control.down ? theme.pressed : control.hovered ? theme.hover : theme.surface
            border.color: control.activeFocus ? theme.accent : theme.buttonBorder
        }
    }
    component TransportButton: ActionButton {
        id: transport
        required property string symbol
        focusPolicy: Qt.NoFocus
        implicitWidth: 42
        implicitHeight: 32
        contentItem: Canvas {
            id: icon
            implicitWidth: 18
            implicitHeight: 18
            Connections {
                target: transport
                function onSymbolChanged() { icon.requestPaint() }
                function onEnabledChanged() { icon.requestPaint() }
                function onHighlightedChanged() { icon.requestPaint() }
            }
            onPaint: {
                const context = getContext("2d")
                context.reset()
                context.translate(width / 2 - 9, height / 2 - 9)
                context.fillStyle = !transport.enabled ? theme.disabledText
                    : transport.highlighted ? "white" : theme.text
                context.strokeStyle = context.fillStyle
                context.lineWidth = 1.5
                if (transport.symbol === "speaker" || transport.symbol === "muted") {
                    context.beginPath()
                    context.moveTo(1,7); context.lineTo(5,7); context.lineTo(9,3)
                    context.lineTo(9,15); context.lineTo(5,11); context.lineTo(1,11)
                    context.closePath(); context.fill(); context.beginPath()
                    if (transport.symbol === "muted") {
                        context.moveTo(12,6); context.lineTo(17,12)
                        context.moveTo(17,6); context.lineTo(12,12)
                    } else {
                        context.arc(8,9,5,-.8,.8)
                        context.moveTo(14.3,2.5); context.arc(8,9,9,-.8,.8)
                    }
                    context.stroke()
                } else if (transport.symbol === "zoomIn" || transport.symbol === "zoomOut") {
                    context.beginPath(); context.arc(7,7,4.5,0,Math.PI*2); context.stroke()
                    context.beginPath(); context.moveTo(10.5,10.5); context.lineTo(16,16)
                    context.moveTo(4.5,7); context.lineTo(9.5,7)
                    if (transport.symbol === "zoomIn") {
                        context.moveTo(7,4.5); context.lineTo(7,9.5)
                    }
                    context.stroke()
                } else if (transport.symbol === "split") {
                    context.beginPath(); context.arc(4,13.5,2.5,0,Math.PI*2)
                    context.moveTo(16.5,13.5); context.arc(14,13.5,2.5,0,Math.PI*2); context.stroke()
                    context.beginPath(); context.moveTo(5.5,11.5); context.lineTo(14,1.5)
                    context.moveTo(12.5,11.5); context.lineTo(4,1.5); context.stroke()
                } else if (transport.symbol === "loop") {
                    context.beginPath()
                    context.moveTo(2,8); context.lineTo(2,5); context.lineTo(15,5)
                    context.moveTo(12,2); context.lineTo(15,5); context.lineTo(12,8)
                    context.moveTo(16,10); context.lineTo(16,13); context.lineTo(3,13)
                    context.moveTo(6,10); context.lineTo(3,13); context.lineTo(6,16)
                    context.stroke()
                } else if (transport.symbol === "pause") {
                    context.fillRect(4,3,3,12); context.fillRect(11,3,3,12)
                } else {
                    const previous = transport.symbol === "previous"
                    context.beginPath()
                    context.moveTo(previous ? 13 : 5,3); context.lineTo(previous ? 4 : 14,9)
                    context.lineTo(previous ? 13 : 5,15); context.closePath(); context.fill()
                    if (previous) context.fillRect(1,3,2,12)
                    if (transport.symbol === "next") context.fillRect(16,3,2,12)
                }
            }
        }
    }
    component SideTab: TabButton {
        id: tab
        property bool showsSliders: false
        implicitHeight: 30
        contentItem: Item {
            Row {
                anchors.centerIn: parent
                spacing: 6
                Canvas {
                    id: panelIcon
                    width: 18; height: 18
                    anchors.verticalCenter: parent.verticalCenter
                    readonly property color ink: tab.checked ? theme.accent : theme.muted
                    onInkChanged: requestPaint()
                    onPaint: {
                        const context = getContext("2d")
                        context.reset()
                        context.strokeStyle = ink
                        context.lineWidth = 1.4
                        context.lineCap = "round"
                        context.lineJoin = "round"
                        if (tab.showsSliders) {
                            for (let i = 0; i < 3; ++i) {
                                const x = 3 + i * 6
                                const y = i === 1 ? 12 : 6
                                context.beginPath()
                                context.moveTo(x, 1); context.lineTo(x, y - 2.5)
                                context.moveTo(x, y + 2.5); context.lineTo(x, 17)
                                context.stroke()
                                context.beginPath()
                                context.arc(x, y, 2, 0, Math.PI * 2)
                                context.stroke()
                            }
                        } else {
                            context.strokeRect(1, 2, 16, 14)
                            context.beginPath()
                            context.moveTo(1, 12); context.lineTo(5, 8)
                            context.lineTo(10, 13); context.lineTo(13, 10); context.lineTo(17, 14)
                            context.stroke()
                            context.beginPath()
                            context.arc(12, 6, 1.5, 0, Math.PI * 2)
                            context.stroke()
                        }
                    }
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: tab.text
                    color: panelIcon.ink
                    font.bold: tab.checked
                }
            }
        }
        background: Rectangle {
            radius: 5
            color: tab.checked ? theme.surface : tab.hovered ? theme.hover : "transparent"
            border.color: tab.checked ? theme.border : "transparent"
        }
    }
    component StatusLabel: Label {
        id: statusLabel
        property bool isError: false
        textFormat: Text.PlainText
        color: isError ? theme.error : theme.muted
        font.bold: isError
        font.pixelSize: 11
        elide: Text.ElideMiddle
        Accessible.name: text
        ToolTip.text: text
        ToolTip.visible: statusHover.hovered && truncated
        HoverHandler { id: statusHover }
    }
    function choose() {
        properties.finishName()
        timeField.focus = false
        picker.open()
    }
    function toggleFullscreen() {
        properties.finishName()
        timeField.focus = false
        if (fullScreen) {
            if (restoreMaximized)
                showMaximized()
            else
                showNormal()
        } else {
            restoreMaximized = visibility === Window.Maximized
            showFullScreen()
        }
    }
    function importSources(urls) {
        if (preview.exporting || preview.openingProject)
            return
        preview.importUrls(urls)
        sideTabs.setCurrentIndex(0)
    }
    function requestProjectAction(action, closing) {
        if (preview.dirty || (closing && preview.exporting)) {
            pendingAction = action
            pendingClosing = closing
            discardDialog.open()
        } else {
            action()
        }
    }
    function clearPending() {
        pendingAction = null
        pendingClosing = false
    }
    function finishPending() {
        const action = pendingAction
        clearPending()
        if (action) action()
    }
    function saveCurrent(asNew) {
        if (asNew || preview.projectUrl.toString() === "")
            projectSavePicker.open()
        else if (preview.saveProject(preview.projectUrl))
            finishPending()
        else
            clearPending()
    }
    function openSpaceDialog(atStart) {
        properties.finishName()
        spaceDialog.atStart = atStart
        spaceDialog.error = ""
        spaceSeconds.text = "10"
        spaceDialog.open()
    }
    onClosing: function(close) {
        if (!allowClose && (preview.dirty || preview.exporting)) {
            close.accepted = false
            requestProjectAction(function() { allowClose = true; root.close() }, true)
        }
    }
    Action {
        id: newProjectAction
        text: "New project"; shortcut: "Ctrl+N"; enabled: root.canOpenProject
        onTriggered: root.requestProjectAction(function() {
            preview.newProject()
            sideTabs.setCurrentIndex(0)
        }, false)
    }
    Action {
        id: openProjectAction
        text: "Open project…"; shortcut: "Ctrl+O"; enabled: root.canOpenProject
        onTriggered: root.requestProjectAction(function() { projectPicker.open() }, false)
    }
    Action {
        id: saveProjectAction
        text: "Save project"; shortcut: "Ctrl+S"
        enabled: preview.canSaveProject && root.transportKeysEnabled
        onTriggered: root.saveCurrent(false)
    }
    Action {
        id: saveProjectAsAction
        text: "Save project as…"; shortcut: "Ctrl+Shift+S"
        enabled: preview.canSaveProject && root.transportKeysEnabled
        onTriggered: root.saveCurrent(true)
    }
    Action {
        id: splitAction
        text: "Split"
        enabled: preview.hasClips && !preview.busy && !editTimeline.gestureActive && root.fileDialogsClosed
        onTriggered: {
            properties.finishName()
            timeField.focus = false
            preview.split()
        }
    }
    Action { id:unlinkAudioAction;objectName:"unlinkAudioAction";text:"Unlink audio";enabled:preview.lanesLinked&&preview.hasAudio&&preview.hasClips&&!preview.busy&&root.transportKeysEnabled;onTriggered:preview.unlinkAudio() }
    Action { id:joinAction;text:"Join";shortcut:"J";enabled:preview.canJoin&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.joinSelected() }
    Action {
        id: duplicateAction
        text: "Duplicate"
        enabled: preview.hasClips && !preview.busy && root.fileDialogsClosed && !editTimeline.gestureActive
        onTriggered: { properties.finishName(); preview.duplicateSelected() }
    }
    Action {
        id: addStartSpaceAction
        objectName: "addStartSpaceAction"
        text: "Add space at start…"
        enabled: duplicateAction.enabled
        onTriggered: root.openSpaceDialog(true)
    }
    Action {
        id: addEndSpaceAction
        objectName: "addEndSpaceAction"
        text: "Add space at end…"
        enabled: duplicateAction.enabled
        onTriggered: root.openSpaceDialog(false)
    }
    Action { id:deleteAction;text:"Delete";shortcut:"Delete";enabled:preview.selectionCount>0&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.deleteSelected() }
    Action { id:undoAction;text:"Undo";shortcut:"Ctrl+Z";enabled:preview.canUndo&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.undo() }
    Action { id:redoAction;text:"Redo";shortcut:"Ctrl+Shift+Z";enabled:preview.canRedo&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.redo() }
    Action { id:exportAction;text:"Export video…";shortcut:"Ctrl+E";enabled:preview.hasClips&&!preview.exporting&&!preview.importing&&root.transportKeysEnabled;onTriggered:exportOptions.open() }
    Action {
        id: importAction
        text: "Import sources…"
        shortcut: "Ctrl+I"
        enabled: root.transportKeysEnabled && !preview.exporting
        onTriggered: root.choose()
    }
    menuBar: MenuBar {
        visible: !root.fullScreen
        Menu {
            title: "File"
            MenuItem { action: newProjectAction }
            MenuItem { action: openProjectAction }
            Menu {
                id: recentMenu
                title: "Open recent project"
                width: Math.min(420, root.width - 260)
                enabled: root.canOpenProject && preview.recentProjects.length > 0
                Instantiator {
                    model: preview.recentProjects
                    delegate: MenuItem {
                        required property string modelData
                        text: modelData.replace(/\\/g, "/").split("/").pop()
                        ToolTip.text: modelData
                        ToolTip.visible: hovered
                        onTriggered: {
                            const path = modelData
                            root.requestProjectAction(function() { preview.openRecentProject(path) }, false)
                        }
                    }
                    onObjectAdded: (index, item) => recentMenu.insertItem(index, item)
                    onObjectRemoved: (index, item) => recentMenu.removeItem(item)
                }
            }
            MenuItem { action: saveProjectAction }
            MenuItem { action: saveProjectAsAction }
            MenuSeparator {}
            MenuItem { action: importAction }
            MenuItem { action: exportAction }
        }
        Menu {
            objectName: "editMenu"
            title: "Edit"
            MenuItem { action: undoAction }
            MenuItem { action: redoAction }
            MenuSeparator {}
            MenuItem {
                objectName: "splitMenuItem"
                action: splitAction
                contentItem: Label {
                    text: splitAction.text
                    verticalAlignment: Text.AlignVCenter
                    Label { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: "S"; color: theme.muted }
                }
            }
            MenuItem { action: joinAction }
            MenuItem {
                text: "Add Marker"
                enabled: addMarkerShortcut.enabled
                onTriggered: preview.addMarker(preview.position, -1)
            }
            MenuItem { action: deleteAction }
            MenuItem {
                action: duplicateAction
                // Show the shortcut while its separate focus guard keeps D available to text fields.
                contentItem: Label {
                    text: duplicateAction.text
                    verticalAlignment: Text.AlignVCenter
                    Label { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: "D"; color: theme.muted }
                }
            }
            MenuSeparator {}
            MenuItem { action: unlinkAudioAction }
            MenuItem { action: addStartSpaceAction }
            MenuItem { action: addEndSpaceAction }
        }
        Menu {
            id: viewMenu
            title: "View"
            Action {
                text: "Full screen"
                shortcut: root.fullScreen ? "" : "F11"
                enabled: root.fileDialogsClosed
                onTriggered: root.toggleFullscreen()
            }
            Action {
                text: "Follow"
                shortcut: root.fullScreen ? "" : "F"
                checkable: true
                checked: editTimeline.followEnabled
                enabled: root.transportKeysEnabled && preview.hasClips
                onTriggered: editTimeline.followEnabled = checked
            }
            Action { text: "Zoom in"; shortcut: root.fullScreen ? "" : "Ctrl++"; enabled: root.transportKeysEnabled && preview.hasClips; onTriggered: editTimeline.zoom(2, editTimeline.width / 2) }
            Action { text: "Zoom out"; shortcut: root.fullScreen ? "" : "Ctrl+-"; enabled: root.transportKeysEnabled && preview.hasClips; onTriggered: editTimeline.zoom(.5, editTimeline.width / 2) }
            Action { text: "Zoom selection"; shortcut: root.fullScreen ? "" : "Z"; enabled: root.transportKeysEnabled && preview.hasClips; onTriggered: editTimeline.fitSelection() }
        }
        Menu {
            objectName: "helpMenu"
            title: "Help"
            MenuItem {
                objectName: "shortcutsMenuItem"
                text: "Shortcuts…"
                enabled: root.fileDialogsClosed
                onTriggered: {
                    properties.finishName()
                    timeField.focus = false
                    shortcutsDialog.open()
                }
            }
            MenuItem {
                objectName: "aboutMenuItem"
                text: "About…"
                enabled: root.fileDialogsClosed
                onTriggered: {
                    properties.finishName()
                    timeField.focus = false
                    about.open()
                }
            }
        }
    }
    Shortcut { sequence: "Space"; enabled: root.transportKeysEnabled; onActivated: preview.toggle() }
    Shortcut { sequence: "L"; autoRepeat: false; enabled: root.transportKeysEnabled && loopButton.enabled; onActivated: preview.toggleLoop() }
    Shortcut { sequence: "S"; autoRepeat: false; enabled: root.transportKeysEnabled && splitAction.enabled; onActivated: splitAction.trigger() }
    Shortcut {
        id: addMarkerShortcut
        sequence: "M"
        autoRepeat: false
        enabled: root.transportKeysEnabled && preview.hasVideo && !preview.importing && !editTimeline.gestureActive
        onActivated: preview.addMarker(preview.position, -1)
    }
    Shortcut { sequence: "D"; autoRepeat: false; enabled: root.transportKeysEnabled && duplicateAction.enabled; onActivated: duplicateAction.trigger() }
    Shortcut { sequence: "Left"; enabled: root.transportKeysEnabled; onActivated: preview.jump(-5) }
    Shortcut { sequence: "Right"; enabled: root.transportKeysEnabled; onActivated: preview.jump(5) }
    Shortcut { sequence: "Ctrl+Y"; enabled: root.transportKeysEnabled&&preview.canRedo; onActivated: preview.redo() }
    Shortcut { sequence: "Home"; enabled: root.transportKeysEnabled; onActivated: { preview.seek(0); editTimeline.centerPlayhead() } }
    Shortcut { sequence: "End"; enabled: root.transportKeysEnabled; onActivated: { preview.seek(preview.duration); editTimeline.centerPlayhead() } }
    Shortcut { sequence: "Ctrl+Left"; enabled: root.transportKeysEnabled; onActivated: preview.jumpBoundary(-1) }
    Shortcut { sequence: "Ctrl+Right"; enabled: root.transportKeysEnabled; onActivated: preview.jumpBoundary(1) }
    Shortcut { sequence: "Ctrl+="; enabled: root.transportKeysEnabled; onActivated: editTimeline.zoom(2, editTimeline.width / 2) }
    Shortcut {
        sequence: "F11"
        autoRepeat: false
        enabled: root.fullScreen && root.fileDialogsClosed
        onActivated: root.toggleFullscreen()
    }
    Shortcut {
        sequence: "Escape"
        autoRepeat: false
        enabled: root.fullScreen && root.fileDialogsClosed
        onActivated: root.toggleFullscreen()
    }
    FileDialog {
        id: picker
        title: "Import sources"
        fileMode: FileDialog.OpenFiles
        nameFilters: ["Video and audio (*.mkv *.mp4 *.mov *.avi *.webm *.m4v *.mts *.m2ts *.wav *.mp3 *.flac *.m4a *.aac *.ogg *.opus *.aif *.aiff)", "All files (*)"]
        onAccepted: root.importSources(selectedFiles)
    }
    FileDialog {
        id: projectPicker
        title: "Open project"
        nameFilters: ["Splicelet project (*.splicelet)"]
        onAccepted: preview.openProject(selectedFile)
    }
    FileDialog {
        id: projectSavePicker
        title: "Save project as"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "splicelet"
        nameFilters: ["Splicelet project (*.splicelet)"]
        onVisibleChanged: if (visible && preview.projectUrl.toString() !== "") currentFile = preview.projectUrl
        onAccepted: {
            if (preview.saveProject(selectedFile)) root.finishPending()
            else root.clearPending()
        }
        onRejected: root.clearPending()
    }
    Dialog {
        id: spaceDialog
        objectName: "addSpaceDialog"
        property bool atStart
        property string error
        title: atStart ? "Add space at project start" : "Add space at project end"
        anchors.centerIn: parent
        width: Math.min(root.width - 48, 360)
        modal: true
        function commit() {
            if (preview.addSpace(atStart, spaceSeconds.text))
                accept()
            else {
                error = preview.status
                spaceSeconds.forceActiveFocus()
            }
        }
        onOpened: { spaceSeconds.forceActiveFocus(); spaceSeconds.selectAll() }
        footer: DialogButtonBox {
            Button { text: "Cancel"; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button { text: "Add space"; onClicked: spaceDialog.commit() }
        }
        ColumnLayout {
            width: parent.width
            RowLayout {
                TextField {
                    id: spaceSeconds
                    objectName: "spaceSeconds"
                    Layout.preferredWidth: 120
                    selectByMouse: true
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    Accessible.name: "Space duration in seconds"
                    onAccepted: spaceDialog.commit()
                    onTextEdited: spaceDialog.error = ""
                }
                Label { text: "seconds" }
            }
            Label { text: "Black video and silence."; color: theme.muted }
            Label {
                text: spaceDialog.error
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
        }
    }
    Dialog {
        id: discardDialog
        objectName: "discardChangesDialog"
        anchors.centerIn: parent
        modal: true
        title: preview.dirty ? "Unsaved project" : "Stop export?"
        width:Math.min(440,root.width-40)
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: (preview.dirty ? "Save changes to the current project?" : "")
                + (root.pendingClosing && preview.exporting ? " Closing will cancel the active export." : "")
        }
        standardButtons: Dialog.Discard | Dialog.Cancel | (preview.dirty ? Dialog.Save : 0)
        onOpened: {
            if (preview.dirty) standardButton(Dialog.Save).enabled = Qt.binding(function() { return preview.canSaveProject })
        }
        onAccepted: root.saveCurrent(false)
        onDiscarded: { close(); root.finishPending() }
        onRejected: root.clearPending()
    }
    Dialog {
        id: projectErrorDialog
        objectName: "projectErrorDialog"
        property string message
        title: "Project error"
        anchors.centerIn: parent
        modal: true
        width: Math.min(480,root.width-40)
        standardButtons: Dialog.Ok
        Label { width: parent.width; text: projectErrorDialog.message; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere }
    }
    Connections {
        target: preview
        function onProjectError(message) {
            projectErrorDialog.message = message
            projectErrorDialog.open()
        }
    }
    Dialog {
        id: exportOptions
        objectName: "exportOptionsDialog"
        anchors.centerIn: parent
        modal: true
        width: Math.min(root.width - 48, 480)
        title: "Export video"
        property bool selected: false
        property bool normalize: false
        property real level: -1
        property bool independent: false
        property string error: ""
        onOpened: {
            allScope.checked = true
            normalizeAudio.checked = false
            independentChannels.checked = false
            normalizeLevel.text = "-1"
            error = ""
        }
        function continueExport() {
            const text = normalizeLevel.text.trim()
            const value = Number(text)
            const enabled = normalizeAudio.enabled && normalizeAudio.checked
            if (enabled && (!/^-?(?:\d+(?:\.\d*)?|\.\d+)$/.test(text) || !Number.isFinite(value) || value > 0)) {
                error = "Enter a level at or below 0 dBFS using a decimal point."
                normalizeLevel.forceActiveFocus()
                return
            }
            selected = selectedScope.checked
            normalize = enabled
            level = enabled ? value : -1
            independent = enabled && independentChannels.checked
            accept()
            savePicker.open()
        }
        contentItem: ColumnLayout {
            spacing: 10
            RowLayout {
                RadioButton { id: allScope; objectName: "exportScopeAll"; text: "All" }
                RadioButton { id: selectedScope; objectName: "exportScopeSelected"; text: "Selected"; enabled: preview.selectionCount > 0 }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: theme.muted
                text: selectedScope.checked ? "From the first selected clip to the last, including gaps."
                    : "The entire timeline, including leading, internal and trailing gaps."
            }
            CheckBox {
                id: normalizeAudio
                objectName: "normalizeAudioCheck"
                text: "Normalize audio"
                enabled: preview.hasAudio
                onToggled: if (!checked) exportOptions.error = ""
            }
            ColumnLayout {
                Layout.leftMargin: 24
                Layout.fillWidth: true
                enabled: normalizeAudio.checked && normalizeAudio.enabled
                opacity: enabled ? 1 : .4
                RowLayout {
                    Label { text: "Level" }
                    TextField {
                        id: normalizeLevel
                        objectName: "normalizationLevel"
                        Layout.preferredWidth: 90
                        selectByMouse: true
                        Accessible.name: "Normalization level in dBFS"
                        onAccepted: exportOptions.continueExport()
                        onTextEdited: exportOptions.error = ""
                    }
                    Label { text: "dBFS"; color: root.mutedInk }
                }
                CheckBox {
                    id: independentChannels
                    objectName: "normalizeChannelsCheck"
                    text: "Normalize stereo channels independently"
                }
            }
            Label {
                Layout.fillWidth: true
                visible: exportOptions.error.length > 0
                text: exportOptions.error
                color: theme.error
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: "Cancel"; onClicked: exportOptions.reject() }
                Button {
                    objectName: "continueExportButton"
                    text: "Continue"
                    highlighted: true
                    onClicked: exportOptions.continueExport()
                }
            }
        }
    }
    FileDialog {
        id:savePicker; objectName:"exportVideoDialog"; title:"Export video";fileMode:FileDialog.SaveFile;defaultSuffix:"mp4"
        onVisibleChanged: if (visible) currentFile = preview.exportFileUrl(exportOptions.selected)
        options:FileDialog.DontConfirmOverwrite;nameFilters:["MP4 video (*.mp4)"]
        onAccepted:preview.exportTo(selectedFile,exportOptions.selected,exportOptions.normalize,
                                    exportOptions.level,exportOptions.independent)
    }
    Dialog {
        id: overwriteDialog
        objectName: "exportOverwriteDialog"
        property string path
        title: "Confirm overwrite"
        anchors.centerIn: parent
        modal: true
        width: Math.min(480, root.width - 40)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            standardButton(Dialog.Ok).text = "Overwrite"
            standardButton(Dialog.Ok).objectName = "confirmExportOverwrite"
            standardButton(Dialog.Cancel).forceActiveFocus()
        }
        onAccepted: preview.confirmExportOverwrite(true)
        onRejected: preview.confirmExportOverwrite(false)
        Label {
            width: parent.width
            text: "This file already exists. Do you want to overwrite it?\n\n" + overwriteDialog.path
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
        }
    }
    Connections {
        target: preview
        function onExportOverwriteRequested(path) {
            overwriteDialog.path = path
            overwriteDialog.open()
        }
    }
    DropArea {
        objectName: "fileImportDropArea"
        anchors.fill: parent
        enabled: !preview.exporting && !preview.openingProject && !overwriteDialog.visible
        onEntered: drag => { if (!drag.hasUrls) drag.accepted = false }
        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length) {
                root.importSources(drop.urls)
                drop.acceptProposedAction()
            }
        }
    }
    ColumnLayout {
        id: editorWorkspace
        objectName: "editorWorkspace"
        anchors.fill: parent
        anchors.margins: 18
        spacing: 14
        visible: !root.fullScreen
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 14
            Rectangle {
                Layout.preferredWidth: 276; Layout.minimumWidth: 276; Layout.maximumWidth: 276
                Layout.fillHeight: true
                radius: 12; color: theme.well
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 8
                    TabBar {
                        id: sideTabs
                        objectName: "sidePanelTabs"
                        currentIndex: 0
                        Layout.fillWidth: true
                        SideTab { objectName: "sourcesTab"; text: "Sources" }
                        SideTab { objectName: "propertiesTab"; text: "Properties"; showsSliders: true }
                    }
                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: sideTabs.currentIndex
                        Sources {
                            preview: root.preview
                            theme: root.uiTheme
                            dragLayer: root.contentItem
                            onImportRequested: root.choose()
                        }
                        ClipProperties { id: properties; preview: root.preview; theme: root.uiTheme }
                    }
                }
            }
            Item {
                id: previewPane
                Layout.fillWidth: true; Layout.fillHeight: true
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: editTimeline.implicitHeight
            color: theme.timeline
            radius: 12
            EditTimeline {
                id: editTimeline
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                preview: root.preview
                theme: root.uiTheme
                onEditingRequested: { properties.finishName(); timeField.focus = false }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            readonly property real availableWidth: root.width - 2 * editorWorkspace.anchors.margins
            readonly property real combinedWidth: transportControls.implicitWidth + editingControls.implicitWidth + columnSpacing
                - (selectedLengthLabel.visible ? Math.max(0, selectedLengthLabel.implicitWidth - 116) : 0)
            columns: availableWidth >= combinedWidth ? 2 : 1
            columnSpacing: 12
            rowSpacing: 2
            RowLayout {
                id: transportControls
                Layout.fillWidth: true
                spacing: 6
                TextField {
                    id: timeField
                    objectName: "timeField"
                    Layout.preferredWidth: 112
                    enabled: preview.hasClips && !preview.importing
                    font.family: "Consolas"
                    horizontalAlignment: Text.AlignHCenter
                    selectByMouse: true
                    Accessible.name: "Playhead time"
                    onAccepted: { preview.seekText(text); focus = false }
                    Keys.onEscapePressed: focus = false
                    Binding {
                        target: timeField; property: "text"; value: preview.formatTime(preview.position)
                        when: !timeField.activeFocus
                        restoreMode: Binding.RestoreNone
                    }
                }
                Label { text: "/ " + preview.formatTime(preview.duration); font.family: "Consolas"; color: root.ink }
                TransportButton {
                    symbol: "previous"
                    enabled: preview.hasClips && !preview.importing
                    onClicked: preview.step(-1)
                    Accessible.name: "Previous frame"
                    ToolTip.text: "Previous frame · <"
                    ToolTip.visible: hovered
                }
                TransportButton {
                    objectName: "playButton"
                    symbol: preview.playing ? "pause" : "play"
                    highlighted: true
                    Layout.preferredWidth: 48
                    enabled: preview.hasClips && !preview.importing
                    onClicked: preview.toggle()
                    Accessible.name: preview.playing ? "Pause" : "Play"
                    ToolTip.text: Accessible.name + " · Space"
                    ToolTip.visible: hovered
                }
                TransportButton {
                    id: loopButton
                    objectName: "loopButton"
                    symbol: "loop"
                    implicitWidth: 32
                    padding: 6
                    checkable: true
                    checked: preview.loopEnabled
                    highlighted: checked
                    enabled: preview.selectionCount > 0 && !preview.importing
                    onClicked: preview.toggleLoop()
                    Accessible.name: "Loop selection"
                    ToolTip.text: "Loop selection · L"
                    ToolTip.visible: hovered
                }
                TransportButton {
                    symbol: "next"
                    enabled: preview.hasClips && !preview.importing
                    onClicked: preview.step(1)
                    Accessible.name: "Next frame"
                    ToolTip.text: "Next frame · >"
                    ToolTip.visible: hovered
                }
                Label {
                    objectName: "frameLabel"
                    text: preview.frameLabel
                    color: theme.muted
                    font.pixelSize: 12
                }
                Label {
                    id: selectedLengthLabel
                    objectName: "selectedLengthLabel"
                    visible: preview.selectionCount > 0
                    Layout.leftMargin: 8
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: visible ? "Selected length: " + preview.formatTime(preview.selectedLength) : ""
                    elide: Text.ElideRight
                    color: root.mutedInk
                    font.pixelSize: 11
                    ToolTip.text: text
                    ToolTip.visible: selectedLengthHover.hovered
                    HoverHandler { id: selectedLengthHover }
                }
                Item { Layout.fillWidth: true }
            }
            RowLayout {
                id: editingControls
                Layout.alignment: Qt.AlignRight
                spacing: 6
                TransportButton {
                    symbol: "split"
                    implicitWidth: 32
                    padding: 6
                    enabled: splitAction.enabled
                    Accessible.name: "Split clip"
                    ToolTip.text: "Split at playhead · S"
                    ToolTip.visible: hovered
                    onClicked: splitAction.trigger()
                }
                TransportButton {
                    symbol: "zoomOut"
                    implicitWidth: 32
                    padding: 6
                    enabled: preview.hasClips
                    onClicked: editTimeline.zoom(.5, editTimeline.width / 2)
                    Accessible.name: "Zoom out"
                    ToolTip.text: "Zoom out · Ctrl+-"
                    ToolTip.visible: hovered
                }
                TransportButton {
                    symbol: "zoomIn"
                    implicitWidth: 32
                    padding: 6
                    enabled: preview.hasClips
                    onClicked: editTimeline.zoom(2, editTimeline.width / 2)
                    Accessible.name: "Zoom in"
                    ToolTip.text: "Zoom in · Ctrl++"
                    ToolTip.visible: hovered
                }
                TransportButton {
                    objectName: "volumeButton"
                    symbol: preview.muted || preview.volume === 0 ? "muted" : "speaker"
                    enabled: preview.audioEnabled
                    Accessible.name: !preview.audioEnabled ? "Audio unavailable" : preview.muted ? "Unmute" : "Mute"
                    ToolTip.visible: hovered
                    ToolTip.text: !preview.audioEnabled ? "Audio unavailable"
                        : (preview.muted ? "Muted · " : "Listening volume · ") + Math.round(preview.volume * 100) + "%"
                    onClicked: preview.toggleMute()
                }
                Slider {
                    id: volumeSlider
                    objectName: "volumeSlider"
                    from: 0
                    to: 2
                    stepSize: .01
                    value: preview.volume
                    enabled: preview.audioEnabled
                    Layout.preferredWidth: 100
                    focusPolicy: Qt.TabFocus
                    Accessible.name: "Listening volume"
                    ToolTip.visible: hovered || pressed
                    ToolTip.text: Math.round(value * 100) + "%" + (value > 1 ? " · May distort" : "")
                    onMoved: preview.volume = value
                    handle: Rectangle {
                        x: volumeSlider.leftPadding + volumeSlider.visualPosition * (volumeSlider.availableWidth - width)
                        y: volumeSlider.topPadding + (volumeSlider.availableHeight - height) / 2
                        implicitWidth: 14
                        implicitHeight: 14
                        radius: 7
                        color: volumeSlider.pressed ? theme.pressed : theme.surface
                        border.color: volumeSlider.activeFocus ? theme.accent : theme.disabled
                    }
                    background: Rectangle {
                        x: volumeSlider.leftPadding + volumeSlider.handle.width / 2
                        y: volumeSlider.topPadding + (volumeSlider.availableHeight - height) / 2
                        width: volumeSlider.availableWidth - volumeSlider.handle.width
                        height: 4
                        radius: 2
                        color: theme.line
                        Rectangle { width: volumeSlider.visualPosition * parent.width; height: parent.height; radius: 2; color: theme.accent }
                        Rectangle { anchors.centerIn: parent; width: 2; height: 16; color: theme.meterRed }
                    }
                }
                AudioMeter { preview: root.preview; theme: root.uiTheme }
            }
        }
        RowLayout {
            id: statusRow
            objectName: "statusRow"
            Layout.fillWidth: true
            Layout.preferredHeight: 24
            spacing: 8
            BusyIndicator {
                visible: preview.busy
                running: visible
                Layout.preferredWidth: 20
                Layout.preferredHeight: 20
            }
            StatusLabel {
                objectName: "statusText"
                text: preview.status
                isError: preview.statusError
                Layout.fillWidth: true
            }
            ProgressBar {
                visible: preview.importing
                indeterminate: preview.openingProject
                value: preview.progress
                Layout.preferredWidth: 140
            }
            ActionButton { text: preview.openingProject ? "Cancel opening" : "Cancel import"; visible: preview.importing; onClicked: preview.cancelImport() }
            RowLayout {
                visible: preview.exporting || preview.exportStatus.length > 0
                spacing: statusRow.spacing
                StatusLabel {
                    objectName: "exportStatusText"
                    text: preview.exportStatus
                    isError: preview.exportStatusError
                    horizontalAlignment: Text.AlignRight
                    Layout.maximumWidth: statusRow.width * (preview.exporting ? 0.3 : 0.5)
                }
                ProgressBar {
                    objectName: "exportProgressBar"
                    visible: preview.exporting
                    value: preview.exportProgress
                    Layout.preferredWidth: 140
                }
                Label { visible: preview.exporting; text: Math.round(preview.exportProgress * 100) + " %"; color: theme.muted; font.pixelSize: 11 }
                ActionButton { text: "Cancel"; visible: preview.exporting; implicitHeight: 24; padding: 3; onClicked: preview.cancelExport() }
            }
        }
    }
    Item {
        id: fullscreenPane
        anchors.fill: parent
        visible: root.fullScreen
    }
    Rectangle {
        objectName: "videoPreview"
        parent: root.fullScreen ? fullscreenPane : previewPane
        anchors.fill: parent
        color: theme.well
        radius: root.fullScreen ? 0 : 10
        Item {
            anchors.fill: parent
            anchors.margins: root.fullScreen ? 0 : 10
            Image {
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height * preview.displayAspect)
                height: width / preview.displayAspect
                source: "image://frames/" + preview.frameRevision
                cache: false
                smooth: true
                visible: preview.loaded
            }
            Label { anchors.centerIn: parent; visible: !preview.loaded; text: "Import a source to preview"; color: theme.muted; font.pixelSize: 19 }
        }
        TapHandler {
            enabled: root.fileDialogsClosed
            onTapped: {
                properties.finishName()
                timeField.focus = false
            }
            onDoubleTapped: root.toggleFullscreen()
        }
    }
    Dialog {
        id: about
        objectName: "aboutDialog"
        title: "About Splicelet"
        width: Math.min(440, root.width-40)
        anchors.centerIn: parent
        modal: true
        standardButtons: Dialog.Ok
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                text: "Splicelet " + Qt.application.version
                font.pixelSize: 26
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label { text: "Small cuts. Precise stories."; color: theme.muted }
            Label {
                text: "A local video editor for Windows. Trim, arrange and export with frame-accurate control."
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label {
                text: "Built with Qt Quick and FFmpeg.\nYour original sources stay untouched."
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                font.pixelSize: 12
                color: theme.muted
            }
        }
    }
    Dialog {
        id: shortcutsDialog
        objectName: "shortcutsDialog"
        title: "Shortcuts"
        anchors.centerIn: parent
        width: Math.min(root.width - 48, 620)
        height: Math.min(root.height - 80, 650)
        modal: true
        standardButtons: Dialog.Close
        onOpened: shortcutList.contentItem.contentY = 0
        contentItem: ScrollView {
            id: shortcutList
            objectName: "shortcutsScroll"
            clip: true
            rightPadding: 14
            contentWidth: availableWidth
            contentHeight: shortcutContent.implicitHeight
            ScrollBar.vertical.policy: ScrollBar.AlwaysOn
            ColumnLayout {
                id: shortcutContent
                width: shortcutList.availableWidth
                spacing: 14
                Repeater {
                    model: [
                        { title: "Files and projects", entries: [
                            ["Ctrl+N", "New project"], ["Ctrl+O", "Open project"], ["Ctrl+S", "Save project"],
                            ["Ctrl+Shift+S", "Save project as"], ["Ctrl+I", "Import sources"], ["Ctrl+E", "Export video"]
                        ] },
                        { title: "Playback and navigation", entries: [
                            ["Space", "Play or pause"], ["L", "Toggle looping the selected clips"],
                            ["Left / Right", "Seek backward or forward five seconds"],
                            ["Ctrl+Left / Ctrl+Right", "Previous or next boundary on the active lane"],
                            ["< / >", "Previous or next frame"], ["Home / End", "Go to project start or end"],
                            ["Enter in time field", "Seek to the entered time"],
                            ["F11 / Double-click preview", "Toggle video full screen"], ["Esc", "Exit full screen or close a dialog"]
                        ] },
                        { title: "Timeline editing", entries: [
                            ["S", "Split at the playhead"], ["D", "Duplicate clip"],
                            ["M", "Add marker at the playhead"],
                            ["J", "Join consecutive selected clips"], ["Delete", "Delete selected clips"],
                            ["Ctrl+Z", "Undo"], ["Ctrl+Shift+Z / Ctrl+Y", "Redo"],
                            ["Double-click clip", "Seek to the clicked point"], ["Ctrl+click", "Toggle clip selection"],
                            ["Shift+click", "Select a range of clips"], ["Ctrl+Shift+click", "Add a range to the selection"],
                            ["Drag down from ruler", "Select clips in a rectangle. Ctrl toggles clips."],
                            ["Ctrl+drag clip", "Duplicate at the drop position"], ["Alt while dragging", "Temporarily bypass snapping"]
                        ] },
                        { title: "Timeline view", entries: [
                            ["Ctrl++ / Ctrl+- / Ctrl+=", "Zoom in or out around the viewport center"],
                            ["Ctrl+wheel", "Zoom around the pointer"], ["Wheel / Shift+wheel / two-finger scroll", "Pan the timeline"],
                            ["Alt+wheel over audio", "Adjust vertical waveform zoom"],
                            ["Z", "Fit the selection or project"], ["F", "Toggle centered playhead follow"]
                        ] }
                    ]
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 5
                        Label { text: modelData.title; font.bold: true; color: theme.accent }
                        Repeater {
                            model: modelData.entries
                            delegate: RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 14
                                Label { text: modelData[0]; Layout.preferredWidth: 180; wrapMode: Text.WordWrap }
                                Label { text: modelData[1]; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: theme.muted }
                            }
                        }
                    }
                }
            }
        }
    }
}
