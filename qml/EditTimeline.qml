import QtQuick
import QtQuick.Controls
Item {
    id: root
    objectName: "editTimeline"
    required property var preview
    required property var theme
    implicitHeight: lanesBottom + 28
    clip: true
    property real viewStart: 0
    property real zoomDuration: 0
    property bool followEnabled: false
    readonly property real totalDuration: Math.max(.001, preview.duration)
    readonly property real visibleDuration: zoomDuration > 0 ? Math.min(totalDuration, zoomDuration) : totalDuration
    readonly property real secondsPerPixel: visibleDuration / Math.max(1, width)
    readonly property bool zoomed: visibleDuration < totalDuration - .000001
    readonly property real playheadPosition: preview.position
    readonly property bool showVideoLane: preview.hasVideo || !preview.lanesLinked
    readonly property real videoLaneY: 38
    readonly property real videoLaneHeight: 53
    readonly property real audioLaneY: showVideoLane ? 96 : videoLaneY
    readonly property real audioLaneHeight: 44
    readonly property real lanesBottom: preview.hasAudio ? audioLaneY + audioLaneHeight : videoLaneY + videoLaneHeight
    readonly property real tickStep: {
        const minimum = secondsPerPixel * 95
        const steps = [.001, .002, .005, .01, .02, .05, .1, .2, .5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600]
        return steps.find(step => step >= minimum) || 3600 * Math.ceil(minimum / 3600)
    }
    readonly property int firstTick: Math.max(0, Math.ceil(viewStart / tickStep - 1e-8))
    readonly property int tickCount: preview.hasClips
        ? Math.max(0, Math.floor(Math.min(totalDuration, viewStart + visibleDuration) / tickStep + 1e-8) - firstTick + 1) : 0
    readonly property real minorStep: tickStep / 5
    readonly property int firstMinorTick: Math.max(0, Math.ceil(viewStart / minorStep - 1e-8))
    readonly property int minorTickCount: preview.hasClips
        ? Math.max(0, Math.floor(Math.min(totalDuration, viewStart + visibleDuration) / minorStep + 1e-8) - firstMinorTick + 1) : 0
    property var edgeDrag: null
    property Item timelinePress: null
    property real edgeDragX: 0
    property int edgeDragModifiers: 0
    property int trimIndex: -1
    property int moveIndex: -1
    property int gestureLane: 0
    property var moveItems: []
    property real moveAnchor: 0
    property real moveDelta: 0
    property int draggingMarker: -1
    property real markerDelta: 0
    readonly property bool markerPopupOpen: markerDialog.visible || markerMenu.visible || addMenu.visible
    readonly property bool gestureActive: moveIndex >= 0 || trimIndex >= 0 || draggingMarker >= 0
    readonly property bool clipDragging: moveIndex >= 0 && edgeDrag !== null
    readonly property bool copyingClip: clipDragging && Boolean(edgeDragModifiers & Qt.ControlModifier)
    signal editingRequested()

    function xAt(time) { return (time - viewStart) / secondsPerPixel }
    function timeAt(x) { return viewStart + x * secondsPerPixel }
    function rulerTime(time) {
        const decimals = Math.max(0, Math.min(3, Math.ceil(-Math.log10(tickStep))))
        const scale = Math.pow(10, decimals)
        const units = Math.round(time * scale)
        const seconds = Math.floor(units / scale)
        const hours = Math.floor(seconds / 3600)
        const minutes = String(Math.floor(seconds / 60) % 60).padStart(2, "0")
        return (hours ? hours + ":" : "") + minutes + ":" + String(seconds % 60).padStart(2, "0")
            + (decimals ? "." + String(units % scale).padStart(decimals, "0") : "")
    }
    function clampView(start) { return Math.max(0, Math.min(totalDuration - visibleDuration, start)) }
    function centerPlayhead() { viewStart = zoomed ? playheadPosition - visibleDuration / 2 : 0 }
    function zoom(factor, x) {
        if (!preview.hasClips || gestureActive || timelinePress)
            return
        const anchor = timeAt(x)
        zoomDuration = Math.min(totalDuration, Math.max(.1, visibleDuration / factor))
        if (!zoomed)
            zoomDuration = 0
        if (followEnabled)
            centerPlayhead()
        else
            viewStart = clampView(anchor - x * secondsPerPixel)
    }
    function fitSelection() {
        if (gestureActive || timelinePress)
            return
        const range = preview.selectionRange
        zoomDuration = preview.selectionCount ? Math.max(.1, (range.end - range.start) * 1.12) : 0
        if (!zoomed)
            zoomDuration = 0
        if (followEnabled)
            centerPlayhead()
        else
            viewStart = clampView((range.start + range.end - visibleDuration) / 2)
    }
    function pan(seconds) {
        followEnabled = false
        viewStart = clampView(viewStart + seconds)
    }
    function handleWheel(wheel, x, y, horizontal) {
        const pixels = wheel.pixelDelta.x || wheel.pixelDelta.y
        const angles = wheel.angleDelta.x || wheel.angleDelta.y
        if (horizontal !== Boolean(wheel.pixelDelta.x || wheel.angleDelta.x) || !preview.hasClips
                || gestureActive || timelinePress || (!pixels && !angles)) {
            wheel.accepted = false
            return
        }
        const panOnly = wheel.modifiers & Qt.ShiftModifier
        const factor = Math.pow(1.35, angles / 120 || pixels / 40)
        if (!panOnly && (wheel.modifiers & Qt.ControlModifier))
            zoom(factor, x)
        else if (!panOnly && (wheel.modifiers & Qt.AltModifier) && preview.hasAudio
                 && y >= audioLaneY && y < audioLaneY + audioLaneHeight)
            preview.waveformGain *= factor
        else
            pan(-(pixels ? pixels * secondsPerPixel : angles / 120 * visibleDuration * .15))
        wheel.accepted = true
    }
    function trackDrag(area, x, modifiers) {
        edgeDragX = x
        edgeDragModifiers = modifiers
        edgeDrag = area
    }
    function stopDrag() { edgeDrag = null }
    function updateDragControl(pressed) {
        if (clipDragging)
            edgeDrag.updateDrag(edgeDragX, pressed ? edgeDragModifiers | Qt.ControlModifier
                                                   : edgeDragModifiers & ~Qt.ControlModifier)
    }
    onPlayheadPositionChanged: if (followEnabled) centerPlayhead()
    onFollowEnabledChanged: if (followEnabled) centerPlayhead()
    onVisibleDurationChanged: if (followEnabled) centerPlayhead()
    onTotalDurationChanged: if (!followEnabled) viewStart = clampView(viewStart)

    WheelHandler {
        id: verticalWheel
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: wheel => root.handleWheel(wheel, verticalWheel.point.position.x, verticalWheel.point.position.y, false)
    }
    WheelHandler {
        id: horizontalWheel
        target: null
        orientation: Qt.Horizontal
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: wheel => root.handleWheel(wheel, horizontalWheel.point.position.x, horizontalWheel.point.position.y, true)
    }
    Timer {
        interval: 40
        repeat: true
        running: root.edgeDrag !== null && root.zoomed
        onTriggered: {
            const x = root.edgeDragX
            const direction = x < 20 ? -1 : x > root.width - 20 ? 1 : 0
            if (!direction)
                return
            const previous = root.viewStart
            root.pan(direction * root.visibleDuration * .02)
            if (root.viewStart !== previous)
                root.edgeDrag.updateDrag(x, root.edgeDragModifiers)
        }
    }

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
        function onEditChanged() {
            if (root.gestureActive) {
                root.clearTrim()
                root.moveIndex = -1
                root.stopDrag()
            }
            if (!root.zoomed) {
                root.zoomDuration = 0
                root.viewStart = 0
            }
            if (root.followEnabled)
                root.centerPlayhead()
        }
        function onTimelineViewReset() {
            root.followEnabled = false
            root.zoomDuration = 0
            root.viewStart = 0
        }
    }

    DropArea {
        id: sourceDrop
        anchors.fill: parent
        z: 10
        enabled: !root.preview.importing && !root.preview.exporting
        keys: ["splicelet-source"]
        function positionAt(x, bypassSnap) {
            const position = Math.max(0, root.timeAt(x))
            return bypassSnap ? position : root.snappedTrimPosition(position, root.secondsPerPixel, false)
        }
        onDropped: function(drop) {
            if (!drop.source)
                return
            root.preview.insertSource(drop.source.sourceIndex,
                                      positionAt(drop.x, drop.source.bypassSnap),
                                      root.preview.hasAudio && drop.y >= root.audioLaneY ? 1 : 0)
            drop.accept()
        }
        Rectangle {
            visible: sourceDrop.containsDrag && sourceDrop.drag.source !== null
            x: visible ? Math.min(parent.width - width, root.xAt(sourceDrop.positionAt(sourceDrop.drag.x,
                sourceDrop.drag.source.bypassSnap))) : 0
            y: 26
            width: 2
            height: root.lanesBottom - y
            color: root.theme.accent
        }
    }

    Repeater {
        model: root.minorTickCount
        Rectangle {
            required property int index
            readonly property int tick: root.firstMinorTick + index
            visible: tick % 5 !== 0
            x: Math.round(root.xAt(tick * root.minorStep))
            y: 24
            width: 1
            height: 4
            color: root.theme.tick
            opacity: .65
        }
    }
    Repeater {
        model: root.tickCount
        Item {
            required property int index
            readonly property real time: (root.firstTick + index) * root.tickStep
            x: root.xAt(time)
            Rectangle { y: 23; width: 1; height: 7; color: root.theme.tick }
            Label {
                x: Math.max(-parent.x, Math.min(-implicitWidth / 2, root.width - parent.x - implicitWidth))
                y: 5
                text: root.rulerTime(parent.time)
                color: root.theme.muted
                font.pixelSize: 11
            }
        }
    }
    function seekAt(x, modifiers) {
        let target = Math.max(0, Math.min(preview.duration, timeAt(x)))
        if (!(modifiers & Qt.AltModifier))
            target = snappedTrimPosition(target, secondsPerPixel, false)
        preview.seek(target)
    }
    Repeater {
        id: chapterMarkers
        model: root.preview.chapterMarkers
        function timeAt(point) {
            let nearest = -1
            let distance = Infinity
            for (let i = 0; i < count; ++i) {
                const marker = itemAt(i)
                if (!marker || !marker.visible || point.y < marker.y || point.y >= marker.y + marker.height)
                    continue
                const dx = Math.abs(point.x - marker.x - marker.width / 2)
                if (dx <= marker.width / 2 && dx < distance) {
                    nearest = marker.modelData.time
                    distance = dx
                }
            }
            return nearest
        }
        delegate: MarkerItem {}
    }
    component MarkerItem: Item {
            required property var modelData
            required property int index
            property bool manual: false
            objectName: (manual ? "manualMarker_" : "chapterMarker_") + index
            readonly property real time: modelData.time + (manual && root.draggingMarker === modelData.marker ? root.markerDelta : 0)
            x: root.xAt(time) - width / 2
            y: 20
            width: 14
            height: 16
            z: manual ? 7 : 1
            visible: x + width / 2 >= 0 && x + width / 2 <= root.width
            Text {
                anchors.centerIn: parent
                text: "▼"
                font.pixelSize: 14
                color: manual ? "#42dc89" : "#ffbd4a"
                style: Text.Outline
                styleColor: manual ? "#094b32" : "#533500"
            }
            HoverHandler { id: markerHover }
            ToolTip {
                id: chapterTip
                delay: 300
                visible: markerHover.hovered && !root.timelinePress && !root.gestureActive && !root.markerPopupOpen
                text: {
                    const time = root.preview.formatTime(modelData.time)
                    const source = root.preview.formatTime(modelData.sourceTime)
                    const title = modelData.title || "Chapter"
                    return title + "\n" + (time === source ? time : "Timeline: " + time + "\nSource: " + source)
                }
                contentItem: Label {
                    text: chapterTip.text
                    textFormat: Text.PlainText
                    color: chapterTip.palette.toolTipText
                }
            }
    }
    Menu {
        id: addMenu
        property int clipIndex
        property real time
        MenuItem {
            objectName: "addMarkerItem"
            text: "Add Marker"
            onTriggered: root.preview.addMarker(addMenu.time, addMenu.clipIndex)
        }
    }
    Menu {
        id: markerMenu
        property var marker
        MenuItem {
            objectName: "renameMarkerItem"
            text: "Rename Marker…"
            onTriggered: markerDialog.rename(markerMenu.marker)
        }
        MenuItem {
            objectName: "deleteMarkerItem"
            text: "Delete Marker"
            onTriggered: root.preview.deleteMarker(markerMenu.marker.marker)
        }
    }
    Dialog {
        id: markerDialog
        title: "Rename Marker"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(360, parent.width - 32)
        property int markerIndex
        function rename(data) {
            markerIndex = data.marker
            markerName.text = data.title
            open()
        }
        onOpened: { markerName.forceActiveFocus(); markerName.selectAll() }
        onAccepted: root.preview.renameMarker(markerIndex, markerName.text)
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: TextField {
            id: markerName
            objectName: "markerName"
            maximumLength: 120
            placeholderText: "Marker name"
            onAccepted: if (text.trim()) markerDialog.accept()
            onTextChanged: markerDialog.standardButton(Dialog.Ok).enabled = text.trim().length > 0
        }
    }
    Repeater {
        model: root.preview.manualMarkers
        delegate: MarkerItem {
            id: manualItem
            manual: true
            MouseArea {
                id: markerMouse
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                enabled: !root.preview.importing
                preventStealing: true
                cursorShape: Qt.PointingHandCursor
                property real pressX
                property real offset
                function updateDrag(x, modifiers) {
                    if (root.draggingMarker < 0 && Math.abs(x - pressX) < 4) return
                    const data = manualItem.modelData
                    root.draggingMarker = data.marker
                    root.trackDrag(markerMouse, x, modifiers)
                    const target = Math.max(data.start, Math.min(data.end - 1e-9, root.timeAt(x - offset)))
                    root.markerDelta = target - data.time
                }
                function finish() {
                    root.stopDrag()
                    root.draggingMarker = -1
                    root.markerDelta = 0
                }
                onPressed: function(mouse) {
                    root.editingRequested()
                    root.followEnabled = false
                    pressX = mapToItem(root, mouse.x, mouse.y).x
                    offset = pressX - root.xAt(manualItem.modelData.time)
                }
                onPositionChanged: function(mouse) {
                    if (pressedButtons & Qt.LeftButton)
                        updateDrag(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                }
                onCanceled: finish()
                onReleased: function(mouse) {
                    const data = manualItem.modelData
                    if (mouse.button === Qt.RightButton) {
                        markerMenu.marker = data
                        markerMenu.popup()
                    } else if (root.draggingMarker >= 0) {
                        const delta = root.markerDelta
                        finish()
                        root.preview.moveMarker(data.marker, delta)
                    } else {
                        root.preview.seekChapter(data.time)
                    }
                }
                onDoubleClicked: function(mouse) {
                    if (mouse.button === Qt.LeftButton) markerDialog.rename(manualItem.modelData)
                }
            }
        }
    }
    component TimelinePointerArea: MouseArea {
        id: pointer
        preventStealing: true
        property real rulerHeight: 0
        property bool startedOnRuler: false
        property point origin
        property real startTime
        property real endTime
        property real endY
        property string gesture: ""
        property bool selecting: false
        property bool toggle: false
        property int initialLane: 0
        property var selectionBaseline: []

        function updateDrag(x, modifiers) {
            if (!selecting) {
                root.seekAt(x, modifiers)
                return
            }
            endTime = root.timeAt(Math.max(0, Math.min(root.width, x)))
            const left = Math.min(startTime, endTime)
            const right = Math.max(startTime, endTime)
            const top = Math.min(origin.y, endY)
            const bottom = Math.max(origin.y, endY)
            const hits = new Set()
            for (let lane = 0; lane < 2; ++lane) {
                const laneY = lane === 0 ? root.videoLaneY : root.audioLaneY
                const laneHeight = lane === 0 ? root.videoLaneHeight : root.audioLaneHeight
                if ((lane === 0 ? !root.showVideoLane : !root.preview.hasAudio)
                        || top >= bottom || bottom <= laneY || top >= laneY + laneHeight)
                    continue
                for (const clip of root.clipsFor(lane)) {
                    if (left < right && clip.start < right && clip.end > left)
                        hits.add(clip.id)
                }
            }
            if (toggle) {
                for (const id of selectionBaseline) {
                    if (!hits.delete(id))
                        hits.add(id)
                }
            }
            root.preview.selectClips(Array.from(hits), initialLane)
        }
        onPressed: function(mouse) {
            root.timelinePress = pointer
            origin = mapToItem(root, mouse.x, mouse.y)
            startedOnRuler = origin.y < rulerHeight
            if (startedOnRuler) {
                root.followEnabled = false
                // Return from the time field or Properties to the timeline shortcuts.
                root.editingRequested()
            }
            startTime = root.timeAt(origin.x)
            endTime = startTime
            endY = origin.y
            gesture = ""
            selecting = false
            toggle = Boolean(mouse.modifiers & Qt.ControlModifier)
            initialLane = root.preview.activeLane
            const clips = root.preview.lanesLinked ? root.preview.clips : root.preview.clips.concat(root.preview.audioClips)
            selectionBaseline = clips.filter(clip => clip.selected).map(clip => clip.id)
        }
        onPositionChanged: function(mouse) {
            if (!pressed || root.preview.importing)
                return
            const point = mapToItem(root, mouse.x, mouse.y)
            const dx = point.x - origin.x, dy = point.y - origin.y
            if (!gesture && Math.hypot(dx, dy) >= 4)
                gesture = !startedOnRuler || point.y >= rulerHeight || Math.abs(dy) >= Math.abs(dx)
                    ? "box" : "scrub"
            if (gesture === "box" && (!startedOnRuler || point.y >= rulerHeight || selecting)) {
                if (!selecting) {
                    root.followEnabled = false
                    if (!startedOnRuler)
                        root.editingRequested()
                }
                selecting = true
                endY = Math.max(0, Math.min(root.height, point.y))
            }
            if (selecting || gesture === "scrub") {
                root.trackDrag(pointer, point.x, mouse.modifiers)
                updateDrag(point.x, mouse.modifiers)
            }
        }
        onReleased: function(mouse) {
            const point = mapToItem(root, mouse.x, mouse.y)
            if (selecting)
                endY = Math.max(0, Math.min(root.height, point.y))
            const chapter = startedOnRuler && !gesture ? chapterMarkers.timeAt(origin) : -1
            if (chapter >= 0)
                root.preview.seekChapter(chapter)
            else if (selecting || startedOnRuler)
                updateDrag(point.x, mouse.modifiers)
            selecting = false
            root.stopDrag()
            root.timelinePress = null
        }
        onCanceled: {
            if (selecting)
                root.preview.selectClips(selectionBaseline, initialLane)
            selecting = false
            root.stopDrag()
            root.timelinePress = null
        }
    }
    TimelinePointerArea {
        objectName: "timelineRuler"
        width: parent.width; height: scroll.y
        rulerHeight: 36
        enabled: root.preview.hasClips && !root.preview.importing
        hoverEnabled: true
        cursorShape: mouseY < rulerHeight ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    Rectangle {
        objectName: "selectionRectangle"
        z: 5
        readonly property var pointer: root.timelinePress
        visible: pointer !== null && pointer.selecting
        x: visible ? root.xAt(Math.min(pointer.startTime, pointer.endTime)) : 0
        y: visible ? Math.min(pointer.origin.y, pointer.endY) : 0
        width: visible ? Math.abs(pointer.endTime - pointer.startTime) / root.secondsPerPixel : 0
        height: visible ? Math.abs(pointer.endY - pointer.origin.y) : 0
        color: root.theme.selected; opacity: .55
        border.color: root.theme.accent
    }
    component GapItem: Rectangle {
        id: gap
        required property var modelData
        required property int index
        required property int laneIndex
        objectName: "gap_" + root.gapIndexName(laneIndex,index)
        x: root.xAt(modelData.start)
        width: Math.max(2, (modelData.end - modelData.start) / root.secondsPerPixel)
        height: root.preview.lanesLinked ? root.lanesBottom - y
            : laneIndex === 0 ? root.videoLaneHeight : root.audioLaneHeight
        color: root.theme.gap
        border.color: root.theme.gapBorder
        Canvas {
            x: Math.max(1, -gap.x)
            y: 1
            width: Math.max(0, Math.min(gap.width - 1, root.width - gap.x) - x)
            height: Math.max(0, gap.height - 2)
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const context = getContext("2d")
                context.reset()
                context.clearRect(0, 0, width, height)
                context.strokeStyle = root.theme.hatch
                context.beginPath()
                for (let offset = -height; offset < width; offset += 8) {
                    context.moveTo(offset, height)
                    context.lineTo(offset + height, 0)
                }
                context.stroke()
            }
        }
        TimelinePointerArea {
            anchors.fill: parent
            onClicked: function(mouse) {
                if (gesture)
                    return
                const controller = root.preview
                const target = root.timeAt(mapToItem(root, mouse.x, mouse.y).x)
                root.followEnabled = false
                root.editingRequested()
                controller.seek(target)
            }
        }
        HoverHandler { id: gapHover }
        Button {
            id: gapButton
            objectName: "gapRemove_" + root.gapIndexName(gap.laneIndex,gap.index)
            anchors.verticalCenter: parent.verticalCenter
            x: Math.max(0, Math.min(gap.width - width, (Math.max(0, gap.x) + Math.min(root.width, gap.x + gap.width) - width) / 2 - gap.x))
            width: Math.min(30, Math.max(0, Math.min(root.width, gap.x + gap.width) - Math.max(0, gap.x)))
            height: 30
            padding: 3
            visible: width >= 12 && (gapHover.hovered || hovered) && !root.gestureActive
            focusPolicy: Qt.NoFocus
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
            contentItem: Item {
                TrashIcon { anchors.centerIn: parent }
            }
            background: Rectangle {
                radius: 4
                color: gapButton.hovered ? "#fbdcda" : root.theme.surface
                border.color: "#b56660"
            }
        }
    }
    Repeater {
        id: linkedGaps
        readonly property var gaps: root.preview.lanesLinked ? root.preview.gaps : []
        // Keep a gap's mouse grab when live selection refreshes the gap list.
        model: gaps.length
        GapItem { modelData: linkedGaps.gaps[index]; laneIndex: root.preview.activeLane; y: root.videoLaneY }
    }
    Repeater {
        model:2
        Item {
            id:lane
            required property int index
            readonly property var clips: root.clipsFor(index)
            y: index === 0 ? root.videoLaneY : root.audioLaneY
            width: root.width
            height: index === 0 ? root.videoLaneHeight : root.audioLaneHeight
            visible: index === 0 ? root.showVideoLane : root.preview.hasAudio
            Repeater {
                id: laneGaps
                readonly property var gaps: root.preview.lanesLinked ? []
                    : lane.index === 0 ? root.preview.gaps : root.preview.audioGaps
                model: gaps.length
                GapItem { modelData: laneGaps.gaps[index]; laneIndex: lane.index }
            }
            Repeater {
                model:lane.clips
                Rectangle {
                    id: timelineClip
                    objectName: "clip_"+lane.index+"_"+index
                    required property var modelData
                    required property int index
                    x: root.xAt(modelData.start)
                    width: Math.max(2, (modelData.end - modelData.start) / root.secondsPerPixel)
                    height: lane.height; radius: 3
                    z: modelData.selected ? 1 : 0
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.name + ", " + modelData.rangeText
                    color:modelData.selected?root.theme.selected:root.theme.clip
                    border.color:modelData.selected?root.theme.accent:root.theme.wave
                    readonly property real visibleStart: Math.max(modelData.start, root.viewStart)
                    readonly property real visibleEnd: Math.min(modelData.end, root.viewStart + root.visibleDuration)
                    readonly property real visualWidth: Math.max(0, (visibleEnd - visibleStart) / root.secondsPerPixel)
                    readonly property real visualX: root.xAt(visibleStart) - x
                    // Keep the grid anchored to the clip and allow for partial tiles at both viewport edges.
                    readonly property real tileCount: Math.max(1, Math.ceil(
                        (modelData.end - modelData.start) / root.secondsPerPixel / Math.max(48, root.width / 126)))
                    readonly property real tileDuration: (modelData.end - modelData.start) / tileCount
                    readonly property real firstTile: Math.floor((visibleStart - modelData.start) / tileDuration)
                    readonly property int visibleTileCount: visibleEnd > visibleStart
                        ? Math.min(tileCount, Math.ceil((visibleEnd - modelData.start) / tileDuration)) - firstTile : 0
                    readonly property var thumbnails: {
                        const revision = root.preview.visualsRevision
                        return lane.index === 0 && visibleTileCount > 0
                                ? root.preview.thumbnailColumns(index, tileDuration, firstTile, visibleTileCount)
                                : []
                    }
                    Repeater {
                        model: timelineClip.thumbnails
                        Image {
                            required property int index
                            required property url modelData
                            readonly property real tileIndex: timelineClip.firstTile + index
                            objectName: "thumbnail_" + timelineClip.index + "_" + tileIndex
                            readonly property real tileWidth: timelineClip.tileDuration / root.secondsPerPixel
                            x: tileIndex * tileWidth + 1
                            y: 1
                            width: Math.max(0, tileWidth - 2)
                            height: parent.height - 2
                            source: modelData
                            fillMode: Image.PreserveAspectCrop
                            clip: true
                            opacity: .8
                        }
                    }
                    Canvas {
                        id: waveform
                        objectName: lane.index === 1 ? "waveform_" + timelineClip.index : ""
                        visible: lane.index === 1 && width > 0
                        x: timelineClip.visualX
                        y: 1
                        width: timelineClip.visualWidth
                        height: parent.height - 2
                        readonly property var peaks: {
                            const revision = root.preview.visualsRevision
                            return visible ? root.preview.waveformColumns(timelineClip.index, timelineClip.visibleStart,
                                                                          timelineClip.visibleEnd, Math.ceil(width)) : []
                        }
                        onPeaksChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onAvailableChanged: if (available) requestPaint()
                        Connections {
                            target: root.preview
                            function onWaveformGainChanged() { waveform.requestPaint() }
                        }
                        onPaint: {
                            const context = getContext("2d")
                            context.clearRect(0, 0, width, height)
                            const count = peaks.length / 2
                            const middle = height / 2
                            const gain = root.preview.waveformGain
                            context.strokeStyle = root.theme.wave
                            context.beginPath()
                            for (let i = 0; i < count; ++i) {
                                const x = (i + .5) * width / count
                                const top = middle - Math.min(1, peaks[2 * i + 1] * gain) * (middle - 1)
                                const bottom = middle - Math.max(-1, peaks[2 * i] * gain) * (middle - 1)
                                context.moveTo(x, top)
                                context.lineTo(x, Math.max(top + 1, bottom))
                            }
                            context.stroke()
                        }
                    }
                    Rectangle {
                        x: Math.max(10, 8 - timelineClip.x)
                        width: Math.max(0, Math.min(236, Math.max(clipName.implicitWidth, clipRange.implicitWidth) + 6,
                            timelineClip.width - x - 8, root.width - timelineClip.x - x))
                        height: caption.implicitHeight + 4
                        anchors.verticalCenter: parent.verticalCenter
                        visible: lane.index === 0 || !root.preview.hasVideo
                        color: root.theme.caption
                        radius: 2
                        Column {
                            id: caption
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 3
                            spacing: 3
                            Label {
                                id: clipName
                                width: parent.width
                                text: timelineClip.modelData.name
                                textFormat: Text.PlainText
                                color: root.theme.text
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                            Label {
                                id: clipRange
                                width: parent.width
                                text: timelineClip.modelData.rangeText
                                color: root.theme.muted
                                elide: Text.ElideRight
                                font.pixelSize: 10
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        enabled: !root.preview.importing && (lane.index === 0 || root.preview.lanesLinked)
                        onClicked: function(mouse) {
                            root.editingRequested()
                            addMenu.clipIndex = timelineClip.index
                            addMenu.time = root.timeAt(mapToItem(root, mouse.x, mouse.y).x)
                            addMenu.popup()
                        }
                    }
                    MouseArea {
                        id: clipMouse
                        anchors.fill: parent
                        enabled: !root.preview.importing
                        preventStealing: true
                        cursorShape: Qt.OpenHandCursor
                        property real pressX
                        property real pressTime
                        property real originalStart
                        property bool moved: false
                        property bool canMove: false

                        function updateDrag(x, modifiers) {
                            if (!canMove || (!moved && Math.abs(x - pressX) < 4))
                                return
                            moved = true
                            if (root.moveIndex !== timelineClip.index)
                                return
                            root.trackDrag(clipMouse, x, modifiers)
                            let target = originalStart + root.timeAt(x) - pressTime
                            if (!(modifiers & Qt.AltModifier))
                                target = root.snappedMovePosition(target, root.secondsPerPixel, root.copyingClip)
                            const earliest = Math.min(...root.moveItems.map(item => item.start))
                            root.moveDelta = Math.max(-earliest, target - originalStart)
                        }

                        onPressed: function(mouse) {
                            root.followEnabled = false
                            pressX = mapToItem(root, mouse.x, mouse.y).x
                            pressTime = root.timeAt(pressX)
                            originalStart = timelineClip.modelData.start
                            root.moveItems = root.movingItems(timelineClip.modelData,lane.index)
                            root.moveAnchor = originalStart
                            root.moveDelta = 0
                            root.gestureLane = lane.index
                            moved = false
                            canMove = (mouse.modifiers & Qt.ControlModifier) || !(mouse.modifiers & Qt.ShiftModifier)
                            root.moveIndex = timelineClip.index
                        }
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                updateDrag(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                        }
                        onReleased: function(mouse) {
                            updateDrag(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                            root.stopDrag()
                            if (root.moveIndex !== timelineClip.index)
                                return
                            const index = timelineClip.index
                            const side = lane.index
                            const target = originalStart + root.moveDelta
                            const dragged = moved
                            const controller = root.preview
                            const toggle = !!(mouse.modifiers & Qt.ControlModifier)
                            const extend = !!(mouse.modifiers & Qt.ShiftModifier)
                            root.moveIndex = -1
                            root.editingRequested()
                            if (dragged) {
                                if (toggle)
                                    controller.duplicateClipAt(index, target, side)
                                else
                                    controller.moveClip(index, target, side)
                            } else {
                                controller.selectClip(index, toggle, extend, side)
                            }
                        }
                        onCanceled: { root.moveIndex = -1; root.stopDrag() }
                        onDoubleClicked: function(mouse) {
                            if (!moved) {
                                root.editingRequested()
                                root.seekAt(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                            }
                        }

                    }
                }
            }
            Repeater {
                model: lane.clips
                Item {
                    id: clipEdges
                    required property var modelData
                    required property int index
                    x: root.xAt(modelData.start)
                    width: Math.max(2, (modelData.end - modelData.start) / root.secondsPerPixel)
                    height: lane.height
                    z: modelData.selected ? 4 : 3
                    Repeater {
                        model: ["left", "right"]
                        Rectangle {
                            id: handle
                            required property string modelData
                            readonly property bool leftEdge: modelData === "left"
                            objectName: "trim_" + modelData + "_" + lane.index + "_" + clipEdges.index
                            x: leftEdge ? 0 : clipEdges.width - width
                            width: Math.min(8, clipEdges.width / 3)
                            height: clipEdges.height
                            radius: 2
                            color: edgeMouse.containsMouse || edgeMouse.pressed || clipEdges.modelData.selected
                                   ? root.theme.accent : "transparent"

                            MouseArea {
                                id: edgeMouse
                                anchors.fill: parent
                                enabled: !root.preview.importing
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SizeHorCursor
                                property real pressX
                                property real pressTime
                                property real originalEdge
                                property bool moved: false

                                function updateDrag(x, modifiers) {
                                    if (!moved && Math.abs(x - pressX) < 4)
                                        return
                                    moved = true
                                    if (root.trimIndex !== clipEdges.index)
                                        return
                                    root.trackDrag(edgeMouse, x, modifiers)
                                    let target = originalEdge + root.timeAt(x) - pressTime
                                    if (!(modifiers & Qt.AltModifier))
                                        target = root.snappedTrimPosition(target, root.secondsPerPixel)
                                    const candidate = root.preview.trimTarget(clipEdges.index, handle.leftEdge, target, lane.index)
                                    if (candidate.start !== undefined) {
                                        root.trimStart = candidate.start
                                        root.trimEnd = candidate.end
                                    }
                                }

                                onPressed: function(mouse) {
                                    root.followEnabled = false
                                    pressX = mapToItem(root, mouse.x, mouse.y).x
                                    pressTime = root.timeAt(pressX)
                                    originalEdge = handle.leftEdge ? clipEdges.modelData.start : clipEdges.modelData.end
                                    moved = false
                                    root.trimStart = clipEdges.modelData.start
                                    root.trimEnd = clipEdges.modelData.end
                                    root.gestureLane = lane.index
                                    root.trimIndex = clipEdges.index
                                }
                                onPositionChanged: function(mouse) {
                                    if (pressed)
                                        updateDrag(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                                }
                                onReleased: function(mouse) {
                                    updateDrag(mapToItem(root, mouse.x, mouse.y).x, mouse.modifiers)
                                    root.stopDrag()
                                    if (root.trimIndex !== clipEdges.index)
                                        return
                                    const index = clipEdges.index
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
                                onCanceled: { root.clearTrim(); root.stopDrag() }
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
                    x: root.xAt(incoming ? incoming.start : 0)
                    width: visible ? (outgoing.end - incoming.start) / root.secondsPerPixel : 0
                    height: lane.height
                    color: "#b3cbb9eb"
                    border.color: "#7c61a4"
                }
            }
            Repeater {
                model: root.moveIndex < 0 || Math.abs(root.moveDelta) < 1e-9 ? []
                    : root.moveItems.filter(item => root.preview.lanesLinked || item.lane === lane.index)
                Rectangle {
                    required property var modelData
                    z: 3
                    x: root.xAt(modelData.start + root.moveDelta)
                    width: Math.max(2, (modelData.end - modelData.start) / root.secondsPerPixel)
                    height: lane.height
                    radius: 3
                    color: "#44216baf"
                    border.color: root.theme.accent
                    border.width: 2
                }
            }
            Rectangle {
                z: 3
                visible: root.trimIndex >= 0 && (root.preview.lanesLinked || lane.index === root.gestureLane)
                x: root.xAt(root.trimStart)
                width: Math.max(2, (root.trimEnd - root.trimStart) / root.secondsPerPixel)
                height: lane.height
                radius: 3
                color: "#44216baf"
                border.color: root.theme.accent
                border.width: 2
            }
        }
    }
    Label {
        visible: root.preview.hasAudio
        x: root.width - width - 8
        y: root.audioLaneY + 3
        text: "Waveform ×" + root.preview.waveformGain.toFixed(root.preview.waveformGain < 10 ? 1 : 0)
        font.pixelSize: 10
        color: root.theme.muted
        background: Rectangle { color: root.theme.caption; radius: 2 }
    }
    Rectangle {
        objectName: "timelinePlayhead"
        readonly property real playheadX: root.xAt(root.playheadPosition)
        x: Math.min(root.width - width, playheadX)
        z: 6
        y: 26; width: 2; height: root.lanesBottom - y
        visible: root.preview.hasClips && playheadX >= 0 && playheadX <= root.width
        antialiasing: true
        color: root.followEnabled ? root.theme.followPlayhead : root.theme.playhead
        Rectangle { x: -5; y: -5; width: 12; height: 13; radius: 2; color: parent.color }
    }
    ScrollBar {
        id: scroll
        objectName: "timelineScrollBar"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 12
        orientation: Qt.Horizontal
        focusPolicy: Qt.NoFocus
        policy: ScrollBar.AlwaysOn
        enabled: root.zoomed
        minimumSize: Math.min(1, 20 / Math.max(1, width))
        size: root.visibleDuration / root.totalDuration
        onPressedChanged: if (pressed) root.followEnabled = false
        onPositionChanged: if (pressed) root.viewStart = root.clampView(position * root.totalDuration)
        Binding {
            target: scroll; property: "position"
            value: root.clampView(root.viewStart) / root.totalDuration
            when: !scroll.pressed
            restoreMode: Binding.RestoreNone
        }
    }
}
