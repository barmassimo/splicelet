import QtQuick
import QtQuick.Controls

Item {
    id: root
    objectName: "audioMeter"
    required property var preview
    required property var theme
    implicitWidth: 166
    implicitHeight: 30
    readonly property bool quiet: preview.muted || preview.volume === 0 || !preview.audioEnabled
    Accessible.role: Accessible.Indicator
    Accessible.name: "Stereo sample peaks before listening volume"

    Column {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: 1
        Repeater {
            model: 2
            Item {
                required property int index
                width: root.width
                height: 9
                Label {
                    text: index === 0 ? "L" : "R"
                    color: root.theme.muted
                    font.pixelSize: 10
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    id: track
                    x: 15
                    width: parent.width - x
                    height: 6
                    anchors.verticalCenter: parent.verticalCenter
                    radius: 1
                    color: root.theme.line
                    readonly property real level: (root.preview.audioLevels[index] + 60) / 60
                    readonly property real peak: (root.preview.audioPeaks[index] + 60) / 60
                    Item {
                        width: track.width * track.level
                        height: track.height
                        clip: true
                        Rectangle {
                            width: track.width
                            height: track.height
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0; color: root.quiet ? root.theme.disabled : root.theme.meterGreen }
                                GradientStop { position: .8; color: root.quiet ? root.theme.disabled : root.theme.meterGreen }
                                GradientStop { position: .8001; color: root.quiet ? root.theme.disabled : root.theme.meterYellow }
                                GradientStop { position: .95; color: root.quiet ? root.theme.disabled : root.theme.meterYellow }
                                GradientStop { position: .9501; color: root.quiet ? root.theme.disabled : root.theme.meterRed }
                                GradientStop { position: 1; color: root.quiet ? root.theme.disabled : root.theme.meterRed }
                            }
                        }
                    }
                    Rectangle {
                        visible: track.peak > 0
                        x: Math.min(track.width - width, track.width * track.peak)
                        width: 2
                        height: track.height
                        color: root.quiet ? root.theme.muted : root.theme.text
                    }
                }
            }
        }
        Item {
            x: 15
            width: root.width - x
            height: 10
            Repeater {
                model: [0, .6, .8, 1]
                Label {
                    required property real modelData
                    text: modelData === 1 ? "0" : "−" + Math.round(60 - modelData * 60)
                    font.pixelSize: 9
                    color: root.theme.muted
                    x: Math.max(0, Math.min(parent.width - width, parent.width * modelData - width / 2))
                }
            }
        }
    }
    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered
    ToolTip.text: "Stereo sample peaks · dBFS\nBefore listening volume; export normalization is not included."
}
