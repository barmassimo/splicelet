import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: root
    required property var preview
    required property string buildLabel
    signal dragControlChanged(bool pressed)
    onDragControlChanged: pressed => editTimeline.updateDragControl(pressed)
    readonly property alias uiTheme: theme
    property bool allowClose: false
    property bool pendingClosing: false
    property var pendingAction: null
    readonly property bool fileDialogsClosed: !preview.openingProject && !picker.visible
        && !projectPicker.visible && !projectSavePicker.visible && !projectErrorDialog.visible
        && !savePicker.visible && !exportOptions.visible && !discardDialog.visible && !about.visible && !spaceDialog.visible
    readonly property bool transportKeysEnabled: fileDialogsClosed && !properties.editing && !timeField.activeFocus
    readonly property bool canOpenProject: !preview.importing && !preview.exporting && transportKeysEnabled
    Theme { id: theme }
    visible: true
    width: 1120; height: 790
    minimumWidth: 760; minimumHeight: 560
    title: "Splicelet C++ — " + preview.projectName + (preview.dirty ? " *" : "")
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
            radius: 5
            color: control.down ? theme.pressed : control.hovered ? theme.hover : theme.surface
            border.color: control.activeFocus ? theme.accent : theme.buttonBorder
        }
    }
    component SideTab: TabButton {
        id: tab
        implicitHeight: 30
        contentItem: Label {
            text: tab.text
            color: tab.checked ? theme.text : theme.muted
            font.bold: tab.checked
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 5
            color: tab.checked ? theme.selected : tab.hovered ? theme.hover : theme.well
            border.color: theme.border
        }
    }
    function choose() { picker.open() }
    function importSources(urls) {
        if (preview.exporting || preview.openingProject)
            return
        preview.importUrls(urls)
        sideTabs.currentIndex = 1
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
    Action { id:splitAction;text:"Split";shortcut:"C";enabled:preview.hasClips&&!preview.busy&&root.transportKeysEnabled;onTriggered:preview.cut() }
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
    menuBar: MenuBar {
        Menu {
            title: "File"
            MenuItem { action: openProjectAction }
            Menu {
                id: recentMenu
                title: "Open recent project"
                enabled: root.canOpenProject && preview.recentProjects.length > 0
                Instantiator {
                    model: preview.recentProjects
                    delegate: MenuItem {
                        required property string modelData
                        text: modelData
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
            MenuItem { text: "Import sources…"; enabled: !preview.exporting && !preview.openingProject; onTriggered: root.choose() }
            MenuItem { action: exportAction }
        }
        Menu {
            title: "Edit"
            MenuItem { action: undoAction }
            MenuItem { action: redoAction }
            MenuSeparator {}
            MenuItem { action: splitAction }
            MenuItem {
                action: duplicateAction
                // Show the shortcut while its separate focus guard keeps D available to text fields.
                contentItem: Label {
                    text: duplicateAction.text
                    verticalAlignment: Text.AlignVCenter
                    Label { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; text: "D"; color: theme.muted }
                }
            }
            MenuItem { action: joinAction }
            MenuItem { action: deleteAction }
            MenuItem { action: addStartSpaceAction }
            MenuItem { action: addEndSpaceAction }
            MenuSeparator {}
            MenuItem { action: unlinkAudioAction }
        }
        Menu {
            id: viewMenu
            title: "View"
            Action {
                text: "Follow"
                checkable: true
                checked: editTimeline.followEnabled
                enabled: preview.hasClips
                onTriggered: editTimeline.followEnabled = checked
            }
            MenuSeparator {}
            Action { text: "Zoom in"; enabled: preview.hasClips; onTriggered: editTimeline.zoom(2, editTimeline.width / 2) }
            Action { text: "Zoom out"; enabled: preview.hasClips; onTriggered: editTimeline.zoom(.5, editTimeline.width / 2) }
            Action { text: "Fit selection or project"; enabled: preview.hasClips; onTriggered: editTimeline.fitSelection() }
        }
    }
    Shortcut { sequence: "Ctrl+I"; enabled:root.transportKeysEnabled&&!preview.exporting;onActivated: root.choose() }
    Shortcut { sequence: "Space"; enabled: root.transportKeysEnabled; onActivated: preview.toggle() }
    Shortcut { sequence: "D"; autoRepeat: false; enabled: root.transportKeysEnabled && duplicateAction.enabled; onActivated: duplicateAction.trigger() }
    Shortcut { sequence: "Left"; enabled: root.transportKeysEnabled; onActivated: preview.seek(preview.position-5) }
    Shortcut { sequence: "Right"; enabled: root.transportKeysEnabled; onActivated: preview.seek(preview.position+5) }
    Shortcut { sequence: "Ctrl+Y"; enabled: root.transportKeysEnabled&&preview.canRedo; onActivated: preview.redo() }
    Shortcut { sequence: "Home"; enabled: root.transportKeysEnabled; onActivated: { preview.seek(0); editTimeline.centerPlayhead() } }
    Shortcut { sequence: "End"; enabled: root.transportKeysEnabled; onActivated: { preview.seek(preview.duration); editTimeline.centerPlayhead() } }
    Shortcut { sequence: "Ctrl+Left"; enabled: root.transportKeysEnabled; onActivated: preview.jumpBoundary(-1) }
    Shortcut { sequence: "Ctrl+Right"; enabled: root.transportKeysEnabled; onActivated: preview.jumpBoundary(1) }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; enabled: root.transportKeysEnabled; onActivated: editTimeline.zoom(2, editTimeline.width / 2) }
    Shortcut { sequence: "Ctrl+-"; enabled: root.transportKeysEnabled; onActivated: editTimeline.zoom(.5, editTimeline.width / 2) }
    Shortcut { sequence: "Z"; enabled: root.transportKeysEnabled && preview.hasClips; onActivated: editTimeline.fitSelection() }
    Shortcut { sequence: "F"; enabled: root.transportKeysEnabled && preview.hasClips; onActivated: editTimeline.followEnabled = !editTimeline.followEnabled }
    FileDialog {
        id: picker
        title: "Import sources"
        fileMode: FileDialog.OpenFiles
        nameFilters: ["Media files (*.mp4 *.mkv *.mov *.avi *.webm *.wav *.mp3 *.flac *.m4a *.ogg)", "All files (*)"]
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
            Label { text: "MP4 · H.264 / AAC"; color: root.mutedInk }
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
        onVisibleChanged:if(visible)currentFile=preview.suggestedExportUrl
        options:FileDialog.DontConfirmOverwrite;nameFilters:["MP4 video (*.mp4)"]
        onAccepted:preview.exportTo(selectedFile,exportOptions.selected,exportOptions.normalize,
                                    exportOptions.level,exportOptions.independent)
    }
    DropArea {
        objectName: "fileImportDropArea"
        anchors.fill: parent
        enabled: !preview.exporting && !preview.openingProject
        onEntered: drag => { if (!drag.hasUrls) drag.accepted = false }
        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length) {
                root.importSources(drop.urls)
                drop.acceptProposedAction()
            }
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            Image { source: "qrc:/assets/splicelet.svg"; sourceSize.width: 32; sourceSize.height: 32; Layout.preferredWidth: 32; Layout.preferredHeight: 32 }
            Label { text: "Splicelet"; font.pixelSize: 23; font.bold: true; color: root.ink }
            Label { text: "C++ PROTOTYPE"; font.pixelSize: 11; color: root.mutedInk }
            Item { Layout.fillWidth: true }
            ActionButton { text: "Import sources"; enabled: !preview.exporting; onClicked: root.choose() }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 14
            Rectangle {
                Layout.preferredWidth: 225; Layout.fillHeight: true
                radius: 10; color: theme.surface; border.color: theme.border
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 4
                    TabBar {
                        id: sideTabs
                        objectName: "sidePanelTabs"
                        Layout.fillWidth: true
                        SideTab { text: "Properties" }
                        SideTab { objectName: "sourcesTab"; text: "Sources" }
                    }
                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: sideTabs.currentIndex
                        ClipProperties { id: properties; preview: root.preview; theme: root.uiTheme }
                        Sources {
                            preview: root.preview
                            theme: root.uiTheme
                            dragLayer: root.contentItem
                            onImportRequested: root.choose()
                        }
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true
                color: "#101318"; radius: 10
                Item {
                    anchors.fill: parent; anchors.margins: 10
                    Image {
                        id: picture
                        anchors.centerIn: parent
                        width: Math.min(parent.width, parent.height * preview.displayAspect)
                        height: width / preview.displayAspect
                        source: "image://frames/" + preview.frameRevision
                        cache: false; smooth: true
                    }
                    Label { anchors.centerIn: parent; visible: !preview.loaded; text: "Import a source to preview"; color: "#9ca5b4"; font.pixelSize: 19 }
                    BusyIndicator { anchors.centerIn: parent; running: preview.busy; visible: running }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            ActionButton {
                text: "|<"
                enabled: preview.loaded && !preview.busy
                onClicked: { preview.seek(0); editTimeline.centerPlayhead() }
                Accessible.name: "Go to beginning"
            }
            ActionButton { text: "<"; enabled: preview.loaded && !preview.busy; onClicked: preview.step(-1); Accessible.name: "Previous frame" }
            ActionButton { text: preview.playing ? "Pause" : "Play"; enabled: preview.hasClips && !preview.importing; onClicked: preview.toggle() }
            ActionButton { text: ">"; enabled: preview.loaded && !preview.busy; onClicked: preview.step(1); Accessible.name: "Next frame" }
            TextField {
                id: timeField
                objectName: "timeField"
                Layout.preferredWidth: 112
                enabled: preview.hasClips && !preview.importing
                font.family: "Consolas"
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
            Item { Layout.fillWidth: true }
            Label { text: "Volume"; color: root.mutedInk }
            Slider { from: 0; to: 1; value: preview.volume; Layout.preferredWidth: 110; onMoved: preview.volume = value }
        }
        Rectangle {
            Layout.fillWidth: true; Layout.preferredHeight: 164
            color: theme.surface; radius: 10; border.color: theme.border
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 14; spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "Timeline"; color: root.ink; font.bold: true }
                    ActionButton {
                        text: "−"
                        enabled: preview.hasClips
                        focusPolicy: Qt.NoFocus
                        onClicked: editTimeline.zoom(.5, editTimeline.width / 2)
                        Accessible.name: "Zoom out"
                        ToolTip.text: "Zoom out · Ctrl+-"
                        ToolTip.visible: hovered
                    }
                    ActionButton {
                        text: "+"
                        enabled: preview.hasClips
                        focusPolicy: Qt.NoFocus
                        onClicked: editTimeline.zoom(2, editTimeline.width / 2)
                        Accessible.name: "Zoom in"
                        ToolTip.text: "Zoom in · Ctrl++"
                        ToolTip.visible: hovered
                    }
                    Label {
                        objectName: "selectedLengthLabel"
                        visible: preview.selectionCount > 0
                        text: visible ? "Selected length " + preview.formatTime(preview.selectedLength) : ""
                        color: root.mutedInk; font.pixelSize: 11
                    }
                    Item { Layout.fillWidth: true }
                    Label { text: preview.lanesLinked ? "Linked audio/video" : "Independent audio/video"; color: root.mutedInk; font.pixelSize: 11 }
                }
                EditTimeline {
                    id: editTimeline
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    preview: root.preview
                    theme: root.uiTheme
                    onEditingRequested: { properties.finishName(); timeField.focus = false }
                }
            }
        }
        RowLayout {
            visible:preview.exporting||preview.exportStatus.length>0;Layout.fillWidth:true
            Label {text:preview.exportStatus;Layout.fillWidth:true;elide:Text.ElideRight;color:root.mutedInk}
            ProgressBar {visible:preview.exporting;value:preview.exportProgress;Layout.preferredWidth:150}
            ActionButton {visible:preview.exporting;text:"Cancel export";onClicked:preview.cancelExport()}
        }
        RowLayout {
            Layout.fillWidth: true
            Label { text: preview.status; color: root.mutedInk; elide: Text.ElideRight; Layout.fillWidth: true; font.pixelSize: 12 }
            ProgressBar { visible: preview.importing; indeterminate: preview.openingProject; value: preview.progress; Layout.preferredWidth: 120 }
            ActionButton { text: preview.openingProject ? "Cancel opening" : "Cancel import"; visible: preview.importing; onClicked: preview.cancelImport() }
            ActionButton { text: "About"; onClicked: about.open(); flat: true }
        }
    }
    Dialog { id: about; title: "About Splicelet C++"; width:Math.min(440,root.width-40);anchors.centerIn: parent; standardButtons: Dialog.Ok; Label { text: root.buildLabel; wrapMode: Text.Wrap } }
}
