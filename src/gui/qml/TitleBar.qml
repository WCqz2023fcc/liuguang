import QtQuick
import QtQuick.Layouts

Rectangle {
  id: root

  required property var theme
  required property var backend
  required property var chrome
  required property bool maximized
  signal minimizeRequested()
  signal maximizeRequested()
  signal closeRequested()

  implicitHeight: theme.titleBarHeight
  color: theme.titlebar

  MouseArea {
    anchors.fill: parent
    acceptedButtons: Qt.LeftButton
    onPressed: function(mouse) {
      if (!root.maximized)
        root.chrome.startSystemMove()
    }
    onDoubleClicked: root.maximizeRequested()
  }

  Rectangle {
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    height: 1
    color: root.theme.border
    opacity: 0.75
  }

  RowLayout {
    anchors.fill: parent
    anchors.leftMargin: 14
    anchors.rightMargin: 10
    spacing: 8

    BrandMark {
      theme: root.theme
      markSize: 26
      Layout.alignment: Qt.AlignVCenter
    }
    Text {
      text: "ft 工具箱"
      color: root.theme.text
      font.pixelSize: 14
      font.weight: Font.DemiBold
      verticalAlignment: Text.AlignVCenter
      Layout.alignment: Qt.AlignVCenter
    }
    Rectangle {
      implicitWidth: versionText.implicitWidth + 12
      implicitHeight: 19
      radius: 9.5
      color: root.theme.primarySoft
      Layout.alignment: Qt.AlignVCenter
      Text {
        id: versionText
        anchors.centerIn: parent
        text: "v" + root.backend.version
        color: root.theme.primary
        font.pixelSize: root.theme.fontTiny
        font.weight: Font.Medium
      }
    }
    Text {
      visible: root.width > 900
      text: "Android Flashing Tool"
      color: root.theme.textMuted
      font.pixelSize: root.theme.fontTiny
      verticalAlignment: Text.AlignVCenter
      Layout.leftMargin: 2
      Layout.alignment: Qt.AlignVCenter
    }

    Item { Layout.fillWidth: true }

    // Connection pill, mirroring the status bar information in a compact form.
    Rectangle {
      implicitWidth: connectionRow.implicitWidth + 20
      implicitHeight: 25
      radius: 12.5
      color: "#EFFFFFFF"
      border.width: 1
      border.color: root.theme.border
      Layout.alignment: Qt.AlignVCenter

      RowLayout {
        id: connectionRow
        anchors.centerIn: parent
        spacing: 6
        Rectangle {
          Layout.preferredWidth: 7
          Layout.preferredHeight: 7
          radius: 3.5
          color: root.theme.toneColor(root.backend.connectionTone)
        }
        Text {
          text: root.backend.connectionText
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontTiny
          elide: Text.ElideRight
          maximumLineCount: 1
        }
      }
    }

    WindowButton {
      theme: root.theme
      iconName: "minimize"
      Layout.alignment: Qt.AlignVCenter
      onClicked: root.minimizeRequested()
    }
    WindowButton {
      theme: root.theme
      iconName: root.maximized ? "restore-window" : "maximize"
      Layout.alignment: Qt.AlignVCenter
      onClicked: root.maximizeRequested()
    }
    WindowButton {
      theme: root.theme
      iconName: "close"
      closeButton: true
      Layout.alignment: Qt.AlignVCenter
      onClicked: root.closeRequested()
    }
  }
}
