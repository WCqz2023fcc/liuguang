import QtQuick
import QtQuick.Layouts

Card {
  id: root

  required property string iconName
  required property string label
  required property string value
  property color valueColor: theme.text
  property color iconColor: theme.primary

  implicitHeight: 76

  RowLayout {
    anchors.fill: parent
    anchors.leftMargin: 14
    anchors.rightMargin: 12
    spacing: 11

    Rectangle {
      Layout.preferredWidth: 36
      Layout.preferredHeight: 36
      radius: 10
      color: root.theme.primarySoft
      Layout.alignment: Qt.AlignVCenter

      AppIcon {
        anchors.centerIn: parent
        width: 18
        height: 18
        name: root.iconName
        color: root.iconColor
      }
    }
    ColumnLayout {
      Layout.fillWidth: true
      Layout.alignment: Qt.AlignVCenter
      spacing: 3
      Text {
        text: root.label
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontSmall
        elide: Text.ElideRight
        Layout.fillWidth: true
      }
      Text {
        text: root.value
        color: root.valueColor
        font.pixelSize: 14
        font.weight: Font.DemiBold
        elide: Text.ElideRight
        maximumLineCount: 1
        Layout.fillWidth: true
      }
    }
  }
}
