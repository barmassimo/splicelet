import QtQuick
import QtQuick.Controls
Item {
    id: root
    objectName: "editTimeline"
    required property var preview
    required property var theme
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
                    objectName: "clip_"+lane.index+"_"+index
                    required property var modelData
                    required property int index
                    x:root.width*modelData.start/Math.max(.001,root.preview.duration)
                    width:Math.max(2,root.width*(modelData.end-modelData.start)/Math.max(.001,root.preview.duration));height:24;radius:3
                    color:modelData.selected?root.theme.selected:root.theme.clip
                    border.color:modelData.selected?root.theme.accent:root.theme.wave
                    Label {anchors.fill:parent;anchors.margins:4;text:root.preview.sourceName;color:root.theme.text;elide:Text.ElideRight;font.pixelSize:11;horizontalAlignment:Text.AlignHCenter}
                    MouseArea {anchors.fill:parent;enabled:!root.preview.importing;onClicked:function(mouse){root.preview.selectClip(index,!!(mouse.modifiers&Qt.ControlModifier),!!(mouse.modifiers&Qt.ShiftModifier))}}
                }
            }
        }
    }
    Rectangle {x:root.preview.duration>0?(root.width-2)*root.preview.position/root.preview.duration:0;y:17;width:2;height:63;color:root.theme.playhead;visible:root.preview.hasClips}
}
