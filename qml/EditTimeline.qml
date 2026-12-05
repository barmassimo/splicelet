import QtQuick
import QtQuick.Controls
Item {
    id: root
    objectName: "editTimeline"
    required property var preview
    required property var theme
    property int trimIndex: -1
    property int moveIndex: -1
    property int gestureLane: 0
    property var moveItems: []
    property real moveAnchor: 0
    property real moveDelta: 0
    readonly property bool gestureActive: moveIndex >= 0 || trimIndex >= 0
    signal editingRequested()

    function clipsFor(lane) {
        return lane === 0 ? preview.clips : preview.audioClips
    }

    function gapIndexName(lane, index) {
        return (preview.lanesLinked ? "" : lane + "_") + index
    }
    property real trimStart: 0
    property real trimEnd: 0

    function clearTrim() {
        trimIndex = -1
    }

    function snappedTrimPosition(position, secondsPerPixel, includePlayhead = true) {
        const anchors = [0, preview.duration]
        if (includePlayhead)
            anchors.push(preview.position)
        for (const clip of preview.clips)
            anchors.push(clip.start, clip.end)
        if (!preview.lanesLinked)
            for (const clip of preview.audioClips)
                anchors.push(clip.start, clip.end)
        let nearest = position
        let distance = 8 * secondsPerPixel
        for (const anchor of anchors) {
            const delta = Math.abs(position - anchor)
            if (delta <= distance) {
                nearest = anchor
                distance = delta
            }
        }
        return nearest
    }

    function movingItems(clip, lane) {
        if (!clip.selected)
            return [{id: clip.id, start: clip.start, end: clip.end, lane: lane}]
        const items = []
        for (let side = 0; side < 2; ++side) {
            if (preview.lanesLinked && side !== lane)
                continue
            for (const item of clipsFor(side))
                if (item.selected)
                    items.push({id: item.id, start: item.start, end: item.end, lane: side})
        }
        return items
    }

    function snappedMovePosition(position, secondsPerPixel, copying) {
        const anchors = [0, preview.duration, preview.position]
        for (let side = 0; side < (preview.lanesLinked ? 1 : 2); ++side)
            for (const clip of clipsFor(side))
                if (copying || !moveItems.some(item => item.id === clip.id))
                    anchors.push(clip.start, clip.end)
        let nearest = position
        let distance = 8 * secondsPerPixel
        for (const item of moveItems) {
            for (const edge of [item.start,item.end]) {
                for (const anchor of anchors) {
                    const target = anchor - (edge - moveAnchor)
                    const delta = Math.abs(position - target)
                    if (delta <= distance) {
                        nearest = target
                        distance = delta
                    }
                }
            }
        }
        return nearest
    }

    Connections {
        target: root.preview
        function onEditChanged() { root.clearTrim(); root.moveIndex = -1 }
    }

    DropArea {
        id: sourceDrop
        anchors.fill: parent
        z: 10
        enabled: !root.preview.importing && !root.preview.exporting
        keys: ["splicelet-source"]
        function positionAt(x, bypassSnap) {
            const secondsPerPixel = root.preview.duration / Math.max(1, width)
            const position = Math.max(0, x * secondsPerPixel)
            return bypassSnap ? position : root.snappedTrimPosition(position, secondsPerPixel, false)
        }
        onDropped: function(drop) {
            if (!drop.source)
                return
            root.preview.insertSource(drop.source.sourceIndex,
                                      positionAt(drop.x, drop.source.bypassSnap),
                                      drop.y >= 52 ? 1 : 0)
            drop.accept()
        }
        Rectangle {
            visible: sourceDrop.containsDrag && sourceDrop.drag.source !== null
            x: visible ? Math.min(parent.width - width, sourceDrop.positionAt(sourceDrop.drag.x,
                sourceDrop.drag.source.bypassSnap) * root.width / Math.max(.001, root.preview.duration)) : 0
            y: 21
            width: 2
            height: Math.max(0, parent.height - y)
            color: root.theme.accent
        }
    }

    Repeater {
        model: 9
        Label {required property int index;x: index*(root.width-60)/8;text:root.preview.duration<60?(root.preview.duration*index/8).toFixed(2)+"s":root.preview.formatTime(root.preview.duration*index/8).slice(root.preview.duration>=3600?0:3,8);color:root.theme.muted;font.pixelSize:10;font.family:"Consolas"}
    }
    MouseArea {
        x: 0; y: 0; width: parent.width; height: 20
        enabled: root.preview.hasClips && !root.preview.importing
        cursorShape: Qt.PointingHandCursor
        function seekAt(mouse) {
            const secondsPerPixel = root.preview.duration / width
            let target = mouse.x * secondsPerPixel
            if (!root.preview.lanesLinked && !(mouse.modifiers & Qt.AltModifier))
                target = root.snappedTrimPosition(target,secondsPerPixel,false)
            root.preview.seek(target)
        }
        onPressed: function(mouse) {
            root.editingRequested()
            seekAt(mouse)
        }
        onPositionChanged: mouse => { if (pressed) seekAt(mouse) }
    }
    component GapItem: Rectangle {
        id: gap
        required property var modelData
        required property int index
        required property int laneIndex
        objectName: "gap_" + root.gapIndexName(laneIndex,index)
        x: root.width*modelData.start/Math.max(.001,root.preview.duration)
        width: Math.max(2,root.width*(modelData.end-modelData.start)/Math.max(.001,root.preview.duration))
        height: root.preview.lanesLinked ? 53 : 24
        color: root.theme.gap
        border.color: root.theme.gapBorder
        MouseArea {
            anchors.fill: parent
            onClicked: function(mouse) {
                const controller = root.preview
                const target = gap.modelData.start+mouse.x/width*(gap.modelData.end-gap.modelData.start)
                root.editingRequested()
                controller.seek(target)
            }
        }
        HoverHandler { id: gapHover }
        Button {
            objectName: "gapRemove_" + root.gapIndexName(gap.laneIndex,gap.index)
            anchors.centerIn: parent
            width: 24; height: 24; text: "×"
            visible: gapHover.hovered || hovered
            enabled: !root.preview.importing
            onClicked: {
                const controller = root.preview
                const index = gap.index
                const side = gap.laneIndex
                root.editingRequested()
                controller.removeGap(index,side)
            }
            Accessible.name: "Remove gap"
            ToolTip.text: "Remove gap"
            ToolTip.visible: hovered
        }
    }
    Repeater {
        model: root.preview.lanesLinked ? root.preview.gaps : []
        GapItem { laneIndex: root.preview.activeLane; y: 23 }
    }
    Repeater {
        model:2
        Item {
            id:lane
            required property int index
            readonly property var clips: root.clipsFor(index)
            y: 23 + index*29
            width: root.width
            height: 24
            visible: index === 0 ? root.preview.hasVideo || !root.preview.lanesLinked : root.preview.hasAudio
            Repeater {
                model: root.preview.lanesLinked ? [] : lane.index === 0 ? root.preview.gaps : root.preview.audioGaps
                GapItem { laneIndex: lane.index }
            }
            Repeater {
                model:lane.clips
                Rectangle {
                    id: timelineClip
                    objectName: "clip_"+lane.index+"_"+index
                    required property var modelData
                    required property int index
                    x:root.width*modelData.start/Math.max(.001,root.preview.duration)
                    width:Math.max(2,root.width*(modelData.end-modelData.start)/Math.max(.001,root.preview.duration));height:24;radius:3
                    z: modelData.selected ? 1 : 0
                    color:modelData.selected?root.theme.selected:root.theme.clip
                    border.color:modelData.selected?root.theme.accent:root.theme.wave
                    Label {anchors.fill:parent;anchors.margins:4;text:timelineClip.modelData.name;textFormat:Text.PlainText;color:root.theme.text;elide:Text.ElideRight;font.pixelSize:11;horizontalAlignment:Text.AlignHCenter}
                    MouseArea {
                        anchors.fill: parent
                        enabled: !root.preview.importing
                        preventStealing: true
                        cursorShape: pressed && moved ? (copying ? Qt.DragCopyCursor : Qt.ClosedHandCursor) : Qt.OpenHandCursor
                        property real pressX
                        property real secondsPerPixel
                        property real originalStart
                        property bool moved: false
                        property bool canMove: false
                        property bool copying: false

                        function updateMove(mouse) {
                            const delta = mapToItem(root, mouse.x, mouse.y).x - pressX
                            if (!canMove || (!moved && Math.abs(delta) < 4))
                                return
                            moved = true
                            copying = !!(mouse.modifiers & Qt.ControlModifier)
                            if (root.moveIndex !== timelineClip.index)
                                return
                            let target = originalStart + delta * secondsPerPixel
                            if (!(mouse.modifiers & Qt.AltModifier))
                                target = root.snappedMovePosition(target, secondsPerPixel, copying)
                            const earliest = Math.min(...root.moveItems.map(item => item.start))
                            root.moveDelta = Math.max(-earliest, target - originalStart)
                        }

                        onPressed: function(mouse) {
                            pressX = mapToItem(root, mouse.x, mouse.y).x
                            secondsPerPixel = Math.max(.001, root.preview.duration) / root.width
                            originalStart = timelineClip.modelData.start
                            root.moveItems = root.movingItems(timelineClip.modelData,lane.index)
                            root.moveAnchor = originalStart
                            root.moveDelta = 0
                            root.gestureLane = lane.index
                            moved = false
                            copying = !!(mouse.modifiers & Qt.ControlModifier)
                            canMove = copying || !(mouse.modifiers & Qt.ShiftModifier)
                            root.moveIndex = timelineClip.index
                        }
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                updateMove(mouse)
                        }
                        onReleased: function(mouse) {
                            updateMove(mouse)
                            if (root.moveIndex !== timelineClip.index)
                                return
                            const index = timelineClip.index
                            const side = lane.index
                            const target = originalStart + root.moveDelta
                            const dragged = moved
                            const copy = copying
                            const controller = root.preview
                            const toggle = !!(mouse.modifiers & Qt.ControlModifier)
                            const extend = !!(mouse.modifiers & Qt.ShiftModifier)
                            root.moveIndex = -1
                            root.editingRequested()
                            if (dragged) {
                                if (copy)
                                    controller.duplicateClipAt(index, target, side)
                                else
                                    controller.moveClip(index, target, side)
                            } else {
                                controller.selectClip(index, toggle, extend, side)
                            }
                        }
                        onCanceled: { root.moveIndex = -1; root.clearTrim() }

                    }
                    Repeater {
                        model: ["left", "right"]
                        Rectangle {
                            id: handle
                            required property string modelData
                            readonly property bool leftEdge: modelData === "left"
                            objectName: "trim_" + modelData + "_" + lane.index + "_" + timelineClip.index
                            x: leftEdge ? 0 : timelineClip.width - width
                            width: Math.min(8, timelineClip.width / 3)
                            height: timelineClip.height
                            radius: 2
                            color: edgeMouse.containsMouse || edgeMouse.pressed || timelineClip.modelData.selected
                                   ? root.theme.accent : "transparent"

                            MouseArea {
                                id: edgeMouse
                                anchors.fill: parent
                                enabled: !root.preview.importing
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SizeHorCursor
                                property real pressX
                                property real secondsPerPixel
                                property real originalEdge
                                property bool moved: false

                                function updateTrim(mouse) {
                                    const delta = mapToItem(root, mouse.x, mouse.y).x - pressX
                                    if (!moved && Math.abs(delta) < 4)
                                        return
                                    moved = true
                                    if (root.trimIndex !== timelineClip.index)
                                        return
                                    let target = originalEdge + delta * secondsPerPixel
                                    if (!(mouse.modifiers & Qt.AltModifier))
                                        target = root.snappedTrimPosition(target, secondsPerPixel)
                                    const candidate = root.preview.trimTarget(timelineClip.index, handle.leftEdge, target, lane.index)
                                    if (candidate.start !== undefined) {
                                        root.trimStart = candidate.start
                                        root.trimEnd = candidate.end
                                    }
                                }

                                onPressed: function(mouse) {
                                    pressX = mapToItem(root, mouse.x, mouse.y).x
                                    secondsPerPixel = Math.max(.001, root.preview.duration) / root.width
                                    originalEdge = handle.leftEdge ? timelineClip.modelData.start : timelineClip.modelData.end
                                    moved = false
                                    root.trimStart = timelineClip.modelData.start
                                    root.trimEnd = timelineClip.modelData.end
                                    root.gestureLane = lane.index
                                    root.trimIndex = timelineClip.index
                                }
                                onPositionChanged: function(mouse) {
                                    if (pressed)
                                        updateTrim(mouse)
                                }
                                onReleased: function(mouse) {
                                    updateTrim(mouse)
                                    if (root.trimIndex !== timelineClip.index)
                                        return
                                    const index = timelineClip.index
                                    const left = handle.leftEdge
                                    const side = lane.index
                                    const target = left ? root.trimStart : root.trimEnd
                                    const dragged = moved
                                    const controller = root.preview
                                    const toggle = !!(mouse.modifiers & Qt.ControlModifier)
                                    const extend = !!(mouse.modifiers & Qt.ShiftModifier)
                                    root.clearTrim()
                                    root.editingRequested()
                                    if (dragged)
                                        controller.trimClip(index, left, target, side)
                                    else
                                        controller.selectClip(index, toggle, extend, side)
                                }
                                onCanceled: root.clearTrim()
                            }
                        }
                    }
                }
            }
            Repeater {
                model: lane.clips.length
                Rectangle {
                    required property int index
                    readonly property var incoming: lane.clips[index]
                    readonly property var outgoing: index > 0 ? lane.clips[index-1] : null
                    z: 2
                    visible: !!incoming && !!outgoing && incoming.start < outgoing.end
                    x: (incoming ? incoming.start : 0) * lane.width / Math.max(.001, root.preview.duration)
                    width: visible ? (outgoing.end-incoming.start) * lane.width / Math.max(.001, root.preview.duration) : 0
                    height: lane.height
                    color: root.theme.accent
                    opacity: .28
                    border.color: root.theme.text
                }
            }
            Repeater {
                model: root.moveIndex < 0 || Math.abs(root.moveDelta) < 1e-9 ? []
                    : root.moveItems.filter(item => root.preview.lanesLinked || item.lane === lane.index)
                Rectangle {
                    required property var modelData
                    z: 3
                    x: root.width * (modelData.start + root.moveDelta) / Math.max(.001,root.preview.duration)
                    width: Math.max(2,root.width * (modelData.end-modelData.start) / Math.max(.001,root.preview.duration))
                    height: lane.height
                    radius: 3
                    color: "transparent"
                    border.color: root.theme.accent
                    border.width: 2
                }
            }
            Rectangle {
                z: 3
                visible: root.trimIndex >= 0 && (root.preview.lanesLinked || lane.index === root.gestureLane)
                x: root.width * root.trimStart / Math.max(.001, root.preview.duration)
                width: Math.max(2, root.width * (root.trimEnd - root.trimStart) / Math.max(.001, root.preview.duration))
                height: lane.height
                radius: 3
                color: "transparent"
                border.color: root.theme.accent
                border.width: 2
            }
        }
    }
    Rectangle {x:root.preview.duration>0?(root.width-2)*root.preview.position/root.preview.duration:0;y:17;width:2;height:63;color:root.theme.playhead;visible:root.preview.hasClips}
}
