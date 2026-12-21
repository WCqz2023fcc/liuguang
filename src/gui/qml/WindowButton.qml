import QtQuick

Item {
  id: root

  required property var theme
  property string iconName: "close"
  property bool closeButton: false
  property int iconSize: 14
  signal clicked()

  implicitWidth: 36
  implicitHeight: 28

  Rectangle {
    anchors.fill: parent
    radius: 6
    color: root.closeButton
           ? (mouse.pressed ? "#55F87171" : mouse.containsMouse ? "#33F87171" : "transparent")
           : (mouse.pressed ? root.theme.primarySoft : mouse.containsMouse ? root.theme.hover
                                                                           : "transparent")
    Behavior on color { ColorAnimation { duration: 90 } }
  }
  AppIcon {
    anchors.centerIn: parent
    width: root.iconSize
    height: root.iconSize
    name: root.iconName
    color: root.closeButton && mouse.containsMouse ? root.theme.error : root.theme.textSecondary
  }
  MouseArea {
    id: mouse
    anchors.fill: parent
    hoverEnabled: true
    acceptedButtons: Qt.LeftButton
    cursorShape: Qt.PointingHandCursor
    onClicked: root.clicked()
  }
}
