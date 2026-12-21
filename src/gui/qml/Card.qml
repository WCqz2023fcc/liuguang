import QtQuick

// Glass-like light card: high-opacity white surface, hairline border, rounded
// corners and a subtle layered drop shadow (no shader effects required).
Item {
  id: root

  required property var theme
  property color fillColor: theme.card
  property color borderColor: theme.border
  property real radius: theme.radius
  property bool shadow: true
  default property alias content: body.data

  Rectangle {
    visible: root.shadow
    anchors.fill: parent
    anchors.topMargin: 3
    anchors.bottomMargin: -3
    radius: root.radius + 0.5
    color: root.theme.shadow
    opacity: 0.55
  }
  Rectangle {
    visible: root.shadow
    anchors.fill: parent
    anchors.topMargin: 1
    anchors.bottomMargin: -1
    radius: root.radius
    color: root.theme.shadow
    opacity: 0.8
  }
  Rectangle {
    id: surface
    anchors.fill: parent
    radius: root.radius
    color: root.fillColor
    border.width: 1
    border.color: root.borderColor
  }
  Item {
    id: body
    anchors.fill: parent
  }
}
