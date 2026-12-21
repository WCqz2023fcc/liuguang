import QtQuick
import QtQuick.Layouts

Column {
  id: root

  required property var theme
  property string title: ""
  property var items: []
  property string activeKey: ""
  property bool expanded: true
  signal actionTriggered(string key)

  width: parent ? parent.width : 0
  spacing: 2

  Item {
    width: root.width
    height: 28

    Rectangle {
      anchors.fill: parent
      radius: 6
      color: headerMouse.containsMouse ? root.theme.hover : "transparent"
    }
    RowLayout {
      anchors.fill: parent
      anchors.leftMargin: 12
      anchors.rightMargin: 8
      spacing: 6
      Text {
        text: root.title
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontSmall
        font.weight: Font.Medium
        Layout.fillWidth: true
        elide: Text.ElideRight
      }
      AppIcon {
        name: "chevron-down"
        color: root.theme.textMuted
        Layout.preferredWidth: 13
        Layout.preferredHeight: 13
        rotation: root.expanded ? 0 : -90
        Behavior on rotation { NumberAnimation { duration: 130; easing.type: Easing.OutCubic } }
      }
    }
    MouseArea {
      id: headerMouse
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: root.expanded = !root.expanded
    }
  }

  Column {
    id: itemsColumn
    width: root.width
    spacing: 2
    visible: root.expanded

    Repeater {
      model: root.items
      Item {
        id: navDelegate
        required property var modelData
        width: itemsColumn.width
        height: 34

        NavItem {
          anchors.fill: parent
          theme: root.theme
          label: navDelegate.modelData.label
          iconName: navDelegate.modelData.icon
          actionKey: navDelegate.modelData.key
          active: root.activeKey === navDelegate.modelData.key
          onClicked: function(key) { root.actionTriggered(key) }
        }
      }
    }
  }
}
