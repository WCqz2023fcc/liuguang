import QtQuick
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  property string label: ""
  property string iconName: "overview"
  property string actionKey: ""
  property bool active: false
  signal clicked(string key)

  implicitHeight: 34

  Rectangle {
    anchors.fill: parent
    radius: 7
    color: root.active ? root.theme.primarySoft
                       : mouse.containsMouse ? root.theme.hover : "transparent"
    border.width: root.active ? 1 : 0
    border.color: root.theme.primaryLine
    Behavior on color { ColorAnimation { duration: 100 } }
  }
  Rectangle {
    visible: root.active
    width: 3
    height: 16
    radius: 1.5
    color: root.theme.primary
    anchors.left: parent.left
    anchors.leftMargin: 3
    anchors.verticalCenter: parent.verticalCenter
  }
  RowLayout {
    anchors.fill: parent
    anchors.leftMargin: 12
    anchors.rightMargin: 8
    spacing: 9
    AppIcon {
      name: root.iconName
      color: root.active ? root.theme.primary : root.theme.textSecondary
      Layout.preferredWidth: 17
      Layout.preferredHeight: 17
      Layout.alignment: Qt.AlignVCenter
    }
    Text {
      text: root.label
      color: root.active ? root.theme.primary : root.theme.text
      font.pixelSize: root.theme.fontBody
      font.weight: root.active ? Font.DemiBold : Font.Normal
      elide: Text.ElideRight
      verticalAlignment: Text.AlignVCenter
      Layout.fillWidth: true
    }
  }
  MouseArea {
    id: mouse
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onClicked: root.clicked(root.actionKey)
  }
}
