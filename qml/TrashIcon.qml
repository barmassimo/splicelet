import QtQuick

Item {
    property color color: "#9d3932"
    implicitWidth: 14
    implicitHeight: 17
    Rectangle { x: 2; y: 5; width: 10; height: 12; radius: 1; color: "transparent"; border.color: parent.color }
    Rectangle { y: 3; width: 14; height: 2; color: parent.color }
    Rectangle { x: 5; width: 4; height: 3; radius: 1; color: "transparent"; border.color: parent.color }
    Rectangle { x: 5; y: 8; width: 1; height: 6; color: parent.color }
    Rectangle { x: 8; y: 8; width: 1; height: 6; color: parent.color }
}
