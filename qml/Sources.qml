import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: panel
    required property var preview
    required property var theme
    required property Item dragLayer
    signal importRequested()
    Layout.margins: 4
    spacing: 8

    RowLayout {
        Layout.fillWidth: true
        Label {
            text: "Imported sources"
            color: panel.theme.text
            font.bold: true
            Layout.fillWidth: true
        }
        Button {
            objectName: "sourcesImportButton"
            text: "Import"
            enabled: !panel.preview.exporting && !panel.preview.busy
            onClicked: panel.importRequested()
        }
    }
    Label {
        text: panel.preview.importing ? "Preparing sources…" : "Drag to reorder or place on the timeline."
        color: panel.theme.muted
        font.pixelSize: 12
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        readonly property int readyCount: panel.preview.importedSources.length
        model: Array.from(panel.preview.importedSources).concat(Array.from(panel.preview.pendingSources))
        onModelChanged: Qt.callLater(function() {
            if (list.readyCount < list.count)
                list.positionViewAtIndex(list.readyCount, ListView.Contain)
        })
        clip: true
        spacing: 6
        ScrollBar.vertical: ScrollBar {
            id: scrollbar
            policy: list.contentHeight > list.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }

        delegate: Rectangle {
            id: row
            required property var modelData
            required property int index
            readonly property bool pending: modelData.index === undefined
            readonly property int sourceIndex: pending ? -1 : modelData.index
            property bool bypassSnap: false
            objectName: pending ? "pendingSource" + index : "sourceEntry" + sourceIndex
            width: list.width - (scrollbar.visible ? scrollbar.width : 0)
            height: 66
            radius: 8
            border.color: panel.theme.border
            color: sourceMouse.containsMouse ? panel.theme.hover : panel.theme.clip

            DropArea {
                id: reorder
                anchors.fill: parent
                anchors.topMargin: -list.spacing / 2
                anchors.bottomMargin: -list.spacing / 2
                keys: ["splicelet-source"]
                function slotAt(y) {
                    return row.index + (y < height / 2 ? 0 : 1)
                }
                Rectangle {
                    readonly property int slot: reorder.slotAt(reorder.drag.y)
                    visible: reorder.containsDrag
                    width: parent.width
                    height: 3
                    radius: 1.5
                    color: panel.theme.accent
                    y: slot === 0 ? list.spacing / 2
                       : slot === list.count ? parent.height - list.spacing / 2 - height
                       : (slot === row.index ? 0 : parent.height) - height / 2
                }
                onDropped: function(drop) {
                    if (!drop.source)
                        return
                    const slot = slotAt(drop.y)
                    // Removing the dragged row shifts all later slots up by one.
                    const target = slot > drop.source.index ? slot - 1 : slot
                    if (target !== drop.source.index)
                        Qt.callLater(panel.preview.moveSource, drop.source.sourceIndex, list.model[target].index)
                    drop.accept()
                }
            }
            Column {
                anchors.left: parent.left
                anchors.right: row.pending ? parent.right : buttons.left
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 8
                anchors.rightMargin: 4
                Label { width: parent.width; text: row.modelData.name; elide: Text.ElideMiddle; color: panel.theme.text; font.weight: Font.DemiBold; font.pixelSize: 12 }
                Label {
                    text: row.pending ? (row.modelData.active ? "Indexing…" : "Queued") : row.modelData.detail
                    color: panel.theme.muted
                    font.pixelSize: 11
                }
                Label {
                    visible: !row.pending
                    text: row.pending ? "" : row.modelData.kind + " · " + row.modelData.durationText
                    color: panel.theme.muted
                    font.pixelSize: 11
                }
                Rectangle {
                    visible: row.pending
                    width: parent.width - 6
                    height: 6
                    radius: 3
                    color: panel.theme.border
                    Rectangle {
                        width: parent.width * (row.modelData.active ? panel.preview.progress : 0)
                        height: parent.height
                        radius: parent.radius
                        color: panel.theme.accent
                    }
                }
            }
            MouseArea {
                id: sourceMouse
                anchors.fill: parent
                enabled: !row.pending && !panel.preview.importing && !panel.preview.exporting
                hoverEnabled: true
                preventStealing: true
                property bool dragging: false
                property point pressPoint
                onPressed: mouse => pressPoint = Qt.point(mouse.x, mouse.y)
                onPositionChanged: function(mouse) {
                    if (!pressed || (!dragging && Math.hypot(mouse.x - pressPoint.x, mouse.y - pressPoint.y) < 10))
                        return
                    row.bypassSnap = Boolean(mouse.modifiers & Qt.AltModifier)
                    const point = mapToItem(panel.dragLayer, mouse.x, mouse.y)
                    ghost.x = point.x - 12
                    ghost.y = point.y - 12
                    dragging = true
                }
                onReleased: function(mouse) {
                    if (dragging) {
                        row.bypassSnap = Boolean(mouse.modifiers & Qt.AltModifier)
                        ghost.Drag.drop()
                    }
                    dragging = false
                }
                onCanceled: dragging = false
                onDoubleClicked: panel.preview.appendSource(row.sourceIndex)
                ToolTip.text: row.pending ? "" : row.modelData.path
                ToolTip.visible: containsMouse && !pressed
                ToolTip.delay: 500
            }
            Column {
                id: buttons
                visible: !row.pending
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.rightMargin: 4
                spacing: 4
                Button {
                    objectName: "removeSource" + row.sourceIndex
                    width: 28; height: 24; padding: 3
                    enabled: !panel.preview.busy && !panel.preview.exporting
                    Accessible.name: "Remove source"
                    ToolTip.text: "Remove source"
                    ToolTip.visible: hovered
                    onClicked: panel.preview.removeSource(row.sourceIndex)
                    contentItem: Canvas {
                        readonly property color ink: enabled ? panel.theme.text : panel.theme.disabledText
                        onInkChanged: requestPaint()
                        onPaint: {
                            const context = getContext("2d")
                            context.reset()
                            context.translate(width / 2 - 8, height / 2 - 8)
                            context.strokeStyle = ink
                            context.lineWidth = 1.3
                            context.beginPath()
                            context.moveTo(2, 4); context.lineTo(14, 4)
                            context.moveTo(6, 4); context.lineTo(6, 2); context.lineTo(10, 2); context.lineTo(10, 4)
                            context.moveTo(4, 4); context.lineTo(5, 14); context.lineTo(11, 14); context.lineTo(12, 4)
                            context.moveTo(7, 7); context.lineTo(7, 11)
                            context.moveTo(9, 7); context.lineTo(9, 11)
                            context.stroke()
                        }
                    }
                }
                Button {
                    objectName: "appendSource" + row.sourceIndex
                    text: "+"
                    width: 28; height: 24; padding: 3
                    enabled: sourceMouse.enabled
                    Accessible.name: "Add source to end"
                    ToolTip.text: "Add to end"
                    ToolTip.visible: hovered
                    onClicked: panel.preview.appendSource(row.sourceIndex)
                }
            }
            Rectangle {
                id: ghost
                parent: panel.dragLayer
                width: 180; height: 30; z: 100
                radius: 4
                color: panel.theme.selected
                border.color: panel.theme.accent
                visible: sourceMouse.dragging
                Drag.active: sourceMouse.dragging
                Drag.keys: ["splicelet-source"]
                Drag.source: row
                Drag.hotSpot.x: 12
                Drag.hotSpot.y: 12
                Label {
                    anchors.fill: parent
                    anchors.margins: 5
                    text: row.modelData.name
                    color: panel.theme.text
                    elide: Text.ElideMiddle
                }
            }
        }
    }
}
