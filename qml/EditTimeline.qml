import QtQuick
import QtQuick.Controls
Item {
    id: root
    objectName: "editTimeline"
    required property var preview
    required property var theme
    property int trimIndex: -1
    property int moveIndex: -1
    property real trimStart: 0
    property real trimEnd: 0

    function clearTrim() {
        trimIndex = -1
    }

    function snappedTrimPosition(position, secondsPerPixel) {
        const anchors = [0, preview.duration, preview.position]
        for (const clip of preview.clips)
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

    Connections {
        target: root.preview
        function onEditChanged() { root.clearTrim(); root.moveIndex = -1 }
    }

    Repeater {
        model: 9
        Label {required property int index;x: index*(root.width-60)/8;text:root.preview.duration<60?(root.preview.duration*index/8).toFixed(2)+"s":root.preview.formatTime(root.preview.duration*index/8).slice(root.preview.duration>=3600?0:3,8);color:root.theme.muted;font.pixelSize:10;font.family:"Consolas"}
    }
    MouseArea {x:0;y:0;width:parent.width;height:20;enabled:root.preview.hasClips&&!root.preview.importing;cursorShape:Qt.PointingHandCursor
        onPressed:function(mouse){root.preview.seek(mouse.x/width*root.preview.duration)}
        onPositionChanged:function(mouse){if(pressed)root.preview.seek(mouse.x/width*root.preview.duration)}
    }
    Repeater {
        model:root.preview.gaps
        Rectangle {
            id: gap
            objectName: "gap_"+index
            required property var modelData
            required property int index
            x:root.width*modelData.start/Math.max(.001,root.preview.duration)
            width:Math.max(2,root.width*(modelData.end-modelData.start)/Math.max(.001,root.preview.duration));y:23;height:53
            color:root.theme.gap;border.color:root.theme.gapBorder
            MouseArea {anchors.fill:parent;onClicked:function(mouse){root.preview.seek(gap.modelData.start+mouse.x/width*(gap.modelData.end-gap.modelData.start))}}
            HoverHandler {id:gapHover}
            Button {objectName:"gapRemove_"+gap.index;anchors.centerIn:parent;width:24;height:24;text:"×";visible:gapHover.hovered||hovered;enabled:!root.preview.importing
                onClicked:root.preview.removeGap(gap.index);Accessible.name:"Remove gap";ToolTip.text:"Remove gap";ToolTip.visible:hovered}
        }
    }
    Repeater {
        model:2
        Item {
            id:lane
            required property int index
            y:23+index*29;width:root.width;height:24;visible:index===0?root.preview.hasVideo:root.preview.hasAudio
            Repeater {
                model:root.preview.clips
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
                    Label {anchors.fill:parent;anchors.margins:4;text:timelineClip.modelData.name;color:root.theme.text;elide:Text.ElideRight;font.pixelSize:11;horizontalAlignment:Text.AlignHCenter}
                    MouseArea {
                        anchors.fill: parent
                        enabled: !root.preview.importing
                        preventStealing: true
                        cursorShape: pressed && moved ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        property real pressX
                        property real secondsPerPixel
                        property real originalStart
                        property real clipLength
                        property bool moved: false
                        property bool canMove: false

                        function updateMove(mouse) {
                            const delta = mapToItem(root, mouse.x, mouse.y).x - pressX
                            if (!canMove || (!moved && Math.abs(delta) < 4))
                                return
                            moved = true
                            if (root.moveIndex !== timelineClip.index)
                                return
                            let target = originalStart + delta * secondsPerPixel
                            if (!(mouse.modifiers & Qt.AltModifier))
                                target = root.snappedTrimPosition(target, secondsPerPixel)
                            root.trimStart = Math.max(0, target)
                            root.trimEnd = root.trimStart + clipLength
                        }

                        onPressed: function(mouse) {
                            pressX = mapToItem(root, mouse.x, mouse.y).x
                            secondsPerPixel = Math.max(.001, root.preview.duration) / root.width
                            originalStart = timelineClip.modelData.start
                            clipLength = timelineClip.modelData.end - originalStart
                            moved = false
                            canMove = !(mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))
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
                            root.moveIndex = -1
                            if (moved) {
                                root.clearTrim()
                                root.preview.moveClip(timelineClip.index, root.trimStart)
                            } else {
                                root.preview.selectClip(timelineClip.index, !!(mouse.modifiers & Qt.ControlModifier),
                                                        !!(mouse.modifiers & Qt.ShiftModifier))
                            }
                        }
                        onCanceled: { root.moveIndex = -1; root.clearTrim() }
                        onMovedChanged: {
                            if (moved && root.moveIndex === timelineClip.index)
                                root.trimIndex = timelineClip.index
                        }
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
                                    const candidate = root.preview.trimTarget(timelineClip.index, handle.leftEdge, target)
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
                                    const target = handle.leftEdge ? root.trimStart : root.trimEnd
                                    root.clearTrim()
                                    if (moved)
                                        root.preview.trimClip(timelineClip.index, handle.leftEdge, target)
                                    else
                                        root.preview.selectClip(timelineClip.index, !!(mouse.modifiers & Qt.ControlModifier),
                                                                !!(mouse.modifiers & Qt.ShiftModifier))
                                }
                                onCanceled: root.clearTrim()
                            }
                        }
                    }
                }
            }
            Repeater {
                model: root.preview.clips.length
                Rectangle {
                    required property int index
                    readonly property var incoming: root.preview.clips[index]
                    readonly property var outgoing: index > 0 ? root.preview.clips[index-1] : null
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
            Rectangle {
                z: 3
                visible: root.trimIndex >= 0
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
