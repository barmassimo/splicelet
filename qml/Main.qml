import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: root
    required property var preview
    required property string buildLabel
    property bool dark: false
    readonly property alias uiTheme: theme
    property bool allowClose: false
    property bool pendingClosing: false
    property var pendingAction: null
    property bool exportSelected: false
    readonly property bool transportKeysEnabled: !picker.visible&&!savePicker.visible&&!exportOptions.visible&&!discardDialog.visible&&!about.visible&&!properties.editing
    Theme { id: theme; dark: root.dark }
    visible: true
    width: 1120; height: 790
    minimumWidth: 760; minimumHeight: 560
    title: "Splicelet C++ — " + preview.sourceName + (preview.dirty ? " *" : "")
    font.family: "Segoe UI"
    color: theme.window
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
    function openSource(url) { preview.open(url) }
    onClosing: function(close) {
        if (!allowClose && (preview.dirty||preview.exporting)) {
            close.accepted=false;pendingClosing=true
            pendingAction=function(){allowClose=true;root.close()};discardDialog.open()
        }
    }
    Action { id:splitAction;text:"Split";shortcut:"C";enabled:preview.hasClips&&!preview.busy&&root.transportKeysEnabled;onTriggered:preview.cut() }
    Action { id:unlinkAudioAction;objectName:"unlinkAudioAction";text:"Unlink audio";enabled:preview.lanesLinked&&preview.hasAudio&&preview.hasClips&&!preview.busy&&root.transportKeysEnabled;onTriggered:preview.unlinkAudio() }
    Action { id:joinAction;text:"Join";shortcut:"J";enabled:preview.canJoin&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.joinSelected() }
    Action { id:deleteAction;text:"Delete";shortcut:"Delete";enabled:preview.selectionCount>0&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.deleteSelected() }
    Action { id:undoAction;text:"Undo";shortcut:"Ctrl+Z";enabled:preview.canUndo&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.undo() }
    Action { id:redoAction;text:"Redo";shortcut:"Ctrl+Shift+Z";enabled:preview.canRedo&&!preview.importing&&root.transportKeysEnabled;onTriggered:preview.redo() }
    Action { id:exportAction;text:"Export video…";shortcut:"Ctrl+E";enabled:preview.hasClips&&!preview.exporting&&!preview.importing&&root.transportKeysEnabled;onTriggered:exportOptions.open() }
    menuBar: MenuBar {
        Menu {title:"File";MenuItem{text:"Import media…";onTriggered:root.choose()} MenuItem{action:exportAction}}
        Menu {title:"Edit";MenuItem{action:undoAction} MenuItem{action:redoAction} MenuSeparator{} MenuItem{action:splitAction} MenuItem{action:joinAction} MenuItem{action:deleteAction} MenuSeparator{} MenuItem{action:unlinkAudioAction}}
    }
    Shortcut { sequence: "Ctrl+I"; enabled:root.transportKeysEnabled;onActivated: root.choose() }
    Shortcut { sequence: "Space"; enabled: root.transportKeysEnabled; onActivated: preview.toggle() }
    Shortcut { sequence: "Left"; enabled: root.transportKeysEnabled; onActivated: preview.seek(preview.position-5) }
    Shortcut { sequence: "Right"; enabled: root.transportKeysEnabled; onActivated: preview.seek(preview.position+5) }
    Shortcut { sequence: "Ctrl+Y"; enabled: root.transportKeysEnabled&&preview.canRedo; onActivated: preview.redo() }
    Shortcut { sequence: "Home"; enabled: root.transportKeysEnabled; onActivated: preview.seek(0) }
    Shortcut { sequence: "End"; enabled: root.transportKeysEnabled; onActivated: preview.seek(preview.duration) }
    FileDialog {
        id: picker
        title: "Import media"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Media files (*.mp4 *.mkv *.mov *.avi *.webm *.wav *.mp3 *.flac *.m4a *.ogg)", "All files (*)"]
        onAccepted: root.openSource(selectedFile)
    }
    Dialog {
        id:discardDialog;objectName:"discardChangesDialog";anchors.centerIn:parent;modal:true;title:preview.dirty?"Discard timeline changes?":"Stop export?"
        width:Math.min(440,root.width-40)
        Label {wrapMode:Text.Wrap;text:(preview.dirty?"Timeline changes cannot be saved as a project yet. Discard these changes?":"")+(root.pendingClosing&&preview.exporting?" Closing will cancel the active export.":"")}
        footer:DialogButtonBox {standardButtons:DialogButtonBox.Discard|DialogButtonBox.Cancel
            onDiscarded:{discardDialog.close();let action=root.pendingAction;root.pendingAction=null;if(action)action()}
            onRejected:{discardDialog.close();root.pendingAction=null}
        }
    }
    Dialog {
        id:exportOptions;objectName:"exportOptionsDialog";anchors.centerIn:parent;modal:true;width:320;title:"Export video";standardButtons:Dialog.Ok|Dialog.Cancel
        onOpened:allScope.checked=true
        Column {
            spacing:12
            RadioButton {id:allScope;objectName:"exportScopeAll";text:"All";checked:true}
            RadioButton {id:selectedScope;objectName:"exportScopeSelected";text:"Selected";enabled:preview.selectionCount>0}
            Label {text:"MP4 · H.264 / AAC";color:root.mutedInk}
        }
        onAccepted:{root.exportSelected=selectedScope.checked;savePicker.open()}
    }
    FileDialog {
        id:savePicker;title:"Export video";fileMode:FileDialog.SaveFile;defaultSuffix:"mp4"
        onVisibleChanged:if(visible)currentFile=preview.suggestedExportUrl
        options:FileDialog.DontConfirmOverwrite;nameFilters:["MP4 video (*.mp4)"]
        onAccepted:preview.exportTo(selectedFile,root.exportSelected)
    }
    DropArea {
        anchors.fill: parent
        onDropped: function(drop) { if (drop.hasUrls && drop.urls.length) { root.openSource(drop.urls[0]); drop.acceptProposedAction() } }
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
            ActionButton { text: "Import media"; onClicked: root.choose() }
            ActionButton { text: root.dark ? "Light" : "Dark"; onClicked: root.dark = !root.dark }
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
                        SideTab { text: "Sources" }
                    }
                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: sideTabs.currentIndex
                        ClipProperties { id: properties; preview: root.preview; theme: root.uiTheme }
                        ScrollView {
                            id: sourceScroll
                            Layout.margins: 10
                            clip: true; contentWidth: availableWidth; contentHeight: sourceColumn.height
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            ColumnLayout {
                                id: sourceColumn
                                width: sourceScroll.availableWidth
                                height: implicitHeight
                                spacing: 14
                                Label { text: preview.sourceNames.length ? preview.sourceNames.join("\n") : "No source"; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.ink }
                                Label { text: preview.loaded ? (preview.hasVideo ? "Video" : "Audio only") + (preview.hasAudio && preview.hasVideo ? " + audio" : "") : "Drop a local file here"; color: root.mutedInk }
                                Label { text: preview.formatTime(preview.duration); font.family: "Consolas"; color: root.mutedInk }
                                Rectangle { Layout.fillWidth: true; height: 1; color: theme.border }
                                Label { text: "Media details"; font.bold: true; color: root.ink }
                                Label { text: preview.mediaDetails; lineHeight: 1.4; color: root.mutedInk; Layout.fillWidth: true; wrapMode: Text.Wrap }
                                Label { text: preview.audioStatus; wrapMode: Text.Wrap; Layout.fillWidth: true; color: root.mutedInk }
                                Label { text: "Original files stay unchanged."; color: root.mutedInk; Layout.fillWidth: true; wrapMode: Text.Wrap }
                                Item { Layout.preferredHeight: 20 }
                                Label { text: "Drag a clip onto another to crossfade.\nC: split · Delete: remove selection\nProjects cannot be saved yet."; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.mutedInk; font.pixelSize: 12 }
                            }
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
            ActionButton { text: "|<"; enabled: preview.loaded && !preview.busy; onClicked: preview.seek(0); Accessible.name: "Go to beginning" }
            ActionButton { text: "<"; enabled: preview.loaded && !preview.busy; onClicked: preview.step(-1); Accessible.name: "Previous frame" }
            ActionButton { text: preview.playing ? "Pause" : "Play"; enabled: preview.hasClips && !preview.importing; onClicked: preview.toggle() }
            ActionButton { text: ">"; enabled: preview.loaded && !preview.busy; onClicked: preview.step(1); Accessible.name: "Next frame" }
            Label { text: preview.formatTime(preview.position).slice(3) + " / " + preview.formatTime(preview.duration).slice(3); font.family: "Consolas"; color: root.ink }
            Item { Layout.fillWidth: true }
            Label { text: "Volume"; color: root.mutedInk }
            Slider { from: 0; to: 1; value: preview.volume; Layout.preferredWidth: 110; onMoved: preview.volume = value }
        }
        Rectangle {
            Layout.fillWidth: true; Layout.preferredHeight: 145
            color: theme.surface; radius: 10; border.color: theme.border
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 14; spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "Timeline"; color: root.ink; font.bold: true }
                    Item { Layout.fillWidth: true }
                    Label { text: preview.lanesLinked ? "Linked audio/video" : "Independent audio/video"; color: root.mutedInk; font.pixelSize: 11 }
                }
                EditTimeline {Layout.fillWidth:true;Layout.fillHeight:true;preview:root.preview;theme:root.uiTheme}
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
            ProgressBar { visible: preview.importing; value: preview.progress; Layout.preferredWidth: 120 }
            ActionButton { text: "Cancel import"; visible: preview.importing; onClicked: preview.cancelImport() }
            ActionButton { text: "About"; onClicked: about.open(); flat: true }
        }
    }
    Dialog { id: about; title: "About Splicelet C++"; width:Math.min(440,root.width-40);anchors.centerIn: parent; standardButtons: Dialog.Ok; Label { text: root.buildLabel; wrapMode: Text.Wrap } }
}
