import QtQuick
import QtQuick.Layouts

Rectangle {
  id: root

  required property var theme
  required property var backend

  implicitHeight: theme.statusBarHeight
  color: theme.statusbar

  Rectangle {
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    height: 1
    color: root.theme.border
    opacity: 0.8
  }

  RowLayout {
    anchors.fill: parent
    anchors.leftMargin: 14
    anchors.rightMargin: 14
    spacing: 8

    BrandMark {
      theme: root.theme
      markSize: 16
      Layout.alignment: Qt.AlignVCenter
    }
    Text {
      text: "ft v" + root.backend.version
      color: root.theme.textSecondary
      font.pixelSize: root.theme.fontTiny
      Layout.alignment: Qt.AlignVCenter
    }
    Rectangle {
      Layout.preferredWidth: 1
      Layout.preferredHeight: 13
      color: root.theme.border
      Layout.alignment: Qt.AlignVCenter
    }
    Rectangle {
      Layout.preferredWidth: 6
      Layout.preferredHeight: 6
      radius: 3
      color: root.backend.busy ? root.theme.primary
                               : root.theme.toneColor(root.backend.connectionTone)
      Layout.alignment: Qt.AlignVCenter
    }
    Text {
      text: root.backend.busy ? "执行中：" + root.backend.busyText
                              : root.backend.connectionText
      color: root.theme.textSecondary
      font.pixelSize: root.theme.fontTiny
      elide: Text.ElideRight
      Layout.alignment: Qt.AlignVCenter
      Layout.fillWidth: true
    }

    Rectangle {
      visible: root.backend.demo
      implicitWidth: demoLabel.implicitWidth + 14
      implicitHeight: 18
      radius: 9
      color: root.theme.primarySoft
      Layout.alignment: Qt.AlignVCenter
      Text {
        id: demoLabel
        anchors.centerIn: parent
        text: "演示数据"
        color: root.theme.primary
        font.pixelSize: 10
        font.weight: Font.Medium
      }
    }
    Text {
      text: "设备 " + root.backend.deviceCount + " 台"
      color: root.theme.textMuted
      font.pixelSize: root.theme.fontTiny
      Layout.alignment: Qt.AlignVCenter
    }
  }
}
