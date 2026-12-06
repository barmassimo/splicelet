import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: panel
    objectName: "clipProperties"
    required property var preview
    required property var theme
    readonly property var clip: preview.selectedFades
    readonly property string clipId: clip.id || ""
    readonly property bool editing: clipNameField.activeFocus || videoIn.editing || videoOut.editing || audioIn.editing || audioOut.editing
    enabled: !preview.importing
    function finishName() {
        clipNameField.commit()
        clipNameField.focus = false
    }
    onClipIdChanged: if (clipNameField.activeFocus) finishName()

    component FadeField: RowLayout {
        id: control
        required property bool video
        required property bool fadeIn
        required property real value
        required property string fieldName
        readonly property bool editing: field.activeFocus
        readonly property string title: fadeIn ? "Fade in" : "Fade out"
        readonly property string accessibleName: (video ? "Video " : "Audio ") + title.toLowerCase()
        Layout.fillWidth: true
        spacing: 8

        Label {
            text: control.title
            color: panel.theme.text
            font.pixelSize: 12
            Layout.preferredWidth: 47
        }
        Slider {
            id: slider
            objectName: control.fieldName + "Slider"
            Layout.fillWidth: true
            Layout.minimumWidth: 32
            implicitHeight: 20
            padding: 3
            background: Rectangle {
                x: slider.leftPadding + 6
                y: slider.topPadding + (slider.availableHeight - height)/2
                width: Math.max(0,slider.availableWidth - 12)
                height: 4
                radius: 2
                color: panel.theme.track
                Rectangle {
                    width: slider.visualPosition * parent.width
                    height: parent.height
                    radius: 2
                    color: panel.theme.accent
                }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + (slider.availableHeight - height)/2
                width: 12
                height: 12
                radius: 6
                color: panel.theme.surface
                border.color: panel.theme.accent
            }
            from: 0
            to: 4
            stepSize: 0.01
            focusPolicy: Qt.NoFocus
            Accessible.name: control.accessibleName
            property string editId
            property real pendingValue
            onMoved: pendingValue = value
            onPressedChanged: {
                if (pressed) {
                    editId = panel.clipId
                    pendingValue = value
                    field.focus = false
                } else if (editId.length) {
                    panel.preview.setSelectedFade(editId, control.video, control.fadeIn, Number(pendingValue.toFixed(2)))
                }
            }
            Binding {
                target: slider
                property: "value"
                value: Math.min(slider.to, control.value)
                when: !slider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
        TextField {
            id: field
            objectName: control.fieldName
            Layout.preferredWidth: 56
            implicitHeight: 20
            verticalAlignment: Text.AlignVCenter
            leftPadding: 4
            rightPadding: 4
            topPadding: 1
            bottomPadding: 1
            font.pixelSize: 11
            horizontalAlignment: Text.AlignRight
            selectByMouse: true
            Accessible.name: control.accessibleName + " (seconds)"
            validator: RegularExpressionValidator { regularExpression: /[0-9]*([.][0-9]{0,6})?/ }
            property string editId
            property string draft
            property bool modified: false

            function commit() {
                if (!modified)
                    return
                modified = false
                const seconds = Number(draft)
                if (draft.length && Number.isFinite(seconds))
                    panel.preview.setSelectedFade(editId, control.video, control.fadeIn, seconds)
            }

            onActiveFocusChanged: if (activeFocus) editId = panel.clipId
            onTextEdited: {
                draft = text
                modified = true
            }
            onAccepted: {
                commit()
                focus = false
            }
            onEditingFinished: commit()
            Binding {
                target: field
                property: "text"
                value: String(slider.pressed ? Number(slider.value.toFixed(2)) : Number(control.value.toFixed(6)))
                when: !field.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
        Label { text: "s"; color: panel.theme.muted; font.pixelSize: 11 }
        Connections {
            target: panel
            function onClipIdChanged() {
                if (field.activeFocus)
                    field.focus = false
            }
        }
    }

    Label {
        anchors.centerIn: parent
        width: parent.width - 24
        visible: !panel.clipId
        text: "Select one clip on the timeline to edit its properties."
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        color: panel.theme.muted
    }
    ScrollView {
        id: scroll
        anchors.fill: parent
        anchors.margins: 4
        anchors.topMargin: 2
        anchors.bottomMargin: 2
        visible: panel.clipId.length > 0
        clip: true
        contentWidth: availableWidth
        contentHeight: fields.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: fields
            width: scroll.availableWidth
            spacing: 6
            Label { text: "Clip properties"; font.pixelSize: 15; font.weight: Font.DemiBold; color: panel.theme.text }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: clipNameField
                    objectName: "clipNameField"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 40
                    implicitHeight: 28
                    topPadding: 1
                    bottomPadding: 1
                    verticalAlignment: Text.AlignVCenter
                    placeholderText: panel.clip.name || ""
                    Accessible.name: "Clip name"
                    font.pixelSize: 12
                    selectByMouse: true
                    property string editId
                    property string draft
                    property bool modified: false
                    function commit() {
                        if (!modified)
                            return
                        modified = false
                        panel.preview.setClipName(editId, draft)
                    }
                    onActiveFocusChanged: if (activeFocus) editId = panel.clipId
                    onTextEdited: {
                        draft = text
                        modified = true
                    }
                    onAccepted: panel.finishName()
                    onEditingFinished: commit()
                    Binding {
                        target: clipNameField
                        property: "text"
                        value: panel.clip.customName || ""
                        when: !clipNameField.activeFocus
                        restoreMode: Binding.RestoreNone
                    }
                }
                Label {
                    text: panel.preview.formatTime(panel.clip.duration || 0)
                    color: panel.theme.muted
                    font.family: "Consolas"
                    font.pixelSize: 10
                }
            }
            Label { visible: videoIn.visible; text: "Video"; font.weight: Font.DemiBold; Layout.topMargin: 6; color: panel.theme.text }
            FadeField {
                id: videoIn
                visible: Boolean(panel.clip.video)
                video: true
                fadeIn: true
                value: panel.clip.videoIn || 0
                fieldName: "videoFadeIn"
            }
            FadeField {
                id: videoOut
                visible: videoIn.visible
                video: true
                fadeIn: false
                value: panel.clip.videoOut || 0
                fieldName: "videoFadeOut"
            }
            Label { visible: audioIn.visible; text: "Audio"; font.weight: Font.DemiBold; Layout.topMargin: 6; color: panel.theme.text }
            FadeField {
                id: audioIn
                visible: Boolean(panel.clip.audio)
                video: false
                fadeIn: true
                value: panel.clip.audioIn || 0
                fieldName: "audioFadeIn"
            }
            FadeField {
                id: audioOut
                visible: audioIn.visible
                video: false
                fadeIn: false
                value: panel.clip.audioOut || 0
                fieldName: "audioFadeOut"
            }
            Label {
                visible: videoIn.visible || audioIn.visible
                Layout.fillWidth: true
                Layout.topMargin: 4
                text: "0 disables the fade.\nSliders: 0–4 s in 0.01 s steps. You can type other durations."
                wrapMode: Text.WordWrap
                color: panel.theme.muted
                font.pixelSize: 11
            }
        }
    }
}
