import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
  id: root

  required property var theme
  required property var backend

  parent: Overlay.overlay
  width: Math.min(780, parent ? parent.width - 80 : 780)
  x: Math.round((parent.width - width) / 2)
  y: Math.round((parent.height - height) / 2)
  padding: 22
  modal: true
  focus: true
  closePolicy: Popup.CloseOnEscape
  implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding

  Overlay.modal: Rectangle { color: root.theme.overlay }

  background: Rectangle {
    radius: 12
    color: root.theme.dialog
    border.width: 1
    border.color: root.theme.border
  }

  onOpened: {
    logArea.cursorPosition = logArea.length
    root.scrollToEnd()
  }

  function scrollToEnd() {
    Qt.callLater(function() {
      if (logScroll.contentItem && logScroll.contentItem.contentHeight !== undefined) {
        logScroll.contentItem.contentY =
            Math.max(0, logScroll.contentItem.contentHeight - logScroll.contentItem.height)
      }
    })
  }

  contentItem: ColumnLayout {
    spacing: 12

    RowLayout {
      Layout.fillWidth: true
      spacing: 10

      Rectangle {
        Layout.preferredWidth: 36
        Layout.preferredHeight: 36
        radius: 10
        color: root.theme.primarySoft
        Layout.alignment: Qt.AlignTop

        AppIcon {
          anchors.centerIn: parent
          width: 18
          height: 18
          name: "list"
          color: root.theme.primary
        }
      }
      ColumnLayout {
        spacing: 1
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        Text {
          text: "运行日志"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
        }
        Text {
          text: "服务调用的结果、错误与诊断上下文"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
        }
      }
      Item { Layout.fillWidth: true }
      WindowButton {
        theme: root.theme
        iconName: "close"
        Layout.alignment: Qt.AlignTop
        onClicked: root.close()
      }
    }

    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: Math.min(430, Math.max(280, (root.parent ? root.parent.height : 700) - 300))
      radius: 8
      color: "#F8FAFD"
      border.width: 1
      border.color: root.theme.border
      clip: true

      ScrollView {
        id: logScroll
        anchors.fill: parent
        anchors.margins: 1
        clip: true

        TextArea {
          id: logArea
          width: logScroll.availableWidth
          text: root.backend.logText
          readOnly: true
          selectByMouse: true
          color: root.theme.textSecondary
          font.family: "monospace"
          font.pixelSize: 11
          wrapMode: TextEdit.WrapAnywhere
          leftPadding: 12
          rightPadding: 12
          topPadding: 10
          bottomPadding: 10
          background: null
        }
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Text {
        text: "最多保留最近 1000 行"
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
        Layout.fillWidth: true
      }
      FtButton {
        theme: root.theme
        text: "关闭"
        onClicked: root.close()
      }
    }
  }

  Connections {
    target: root.backend
    function onLogChanged() {
      logArea.cursorPosition = logArea.length
      if (root.opened)
        root.scrollToEnd()
    }
  }
}
