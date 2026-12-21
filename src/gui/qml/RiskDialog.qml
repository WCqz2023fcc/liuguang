import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
  id: root

  required property var theme
  required property var backend

  property var request: ({})
  property bool riskAccepted: false
  property bool confirmed: false

  parent: Overlay.overlay
  width: Math.min(620, parent ? parent.width - 80 : 620)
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
    root.riskAccepted = false
    root.confirmed = false
  }

  onClosed: {
    if (!root.confirmed && root.request && root.request.operation) {
      root.backend.cancelPrepared()
    }
    root.request = ({})
    root.confirmed = false
    root.riskAccepted = false
  }

  function confirm() {
    if (!root.riskAccepted || root.backend.busy)
      return
    root.confirmed = true
    root.backend.confirmPrepared()
    root.close()
  }

  function _isReboot() {
    return root.request &&
        (root.request.operation === "reboot" || root.request.operation === "fastboot")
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
        color: root.theme.warningSoft
        Layout.alignment: Qt.AlignTop

        AppIcon {
          anchors.centerIn: parent
          width: 19
          height: 19
          name: "warning"
          color: root.theme.warning
        }
      }
      ColumnLayout {
        spacing: 1
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        Text {
          text: root.request.title ? root.request.title : "确认危险操作"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          wrapMode: Text.Wrap
          Layout.fillWidth: true
        }
        Text {
          text: root._isReboot() ? "此操作会重启设备，必须显式确认"
                                 : "此操作会写入设备，必须显式确认"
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
      implicitHeight: summaryColumn.implicitHeight + 24
      radius: 8
      color: root.theme.field
      border.width: 1
      border.color: root.theme.border

      ColumnLayout {
        id: summaryColumn
        anchors.fill: parent
        anchors.margins: 12
        spacing: 5
        Text {
          text: "操作摘要"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
          font.weight: Font.Medium
        }
        Text {
          text: root.request.summary ? root.request.summary : ""
          color: root.theme.text
          font.pixelSize: 12
          lineHeight: 1.22
          wrapMode: Text.WrapAnywhere
          Layout.fillWidth: true
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: riskColumn.implicitHeight + 24
      radius: 8
      color: root.theme.field
      border.width: 1
      border.color: root.theme.border

      ColumnLayout {
        id: riskColumn
        anchors.fill: parent
        anchors.margins: 12
        spacing: 5

        RowLayout {
          spacing: 6
          AppIcon {
            name: "warning"
            color: root.theme.warning
            Layout.preferredWidth: 14
            Layout.preferredHeight: 14
          }
          Text {
            text: "风险说明"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontTiny
            font.weight: Font.Medium
          }
        }
        Text {
          text: root.request.risk ? root.request.risk : ""
          color: root.theme.text
          font.pixelSize: 12
          lineHeight: 1.22
          wrapMode: Text.Wrap
          Layout.fillWidth: true
        }
      }
    }

    Item {
      Layout.fillWidth: true
      implicitHeight: 26
      activeFocusOnTab: true

      Rectangle {
        id: checkBox
        width: 18
        height: 18
        radius: 4
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        color: root.riskAccepted ? root.theme.primary : root.theme.field
        border.width: 1
        border.color: root.riskAccepted ? root.theme.primary : root.theme.fieldBorder

        AppIcon {
          anchors.centerIn: parent
          width: 13
          height: 13
          name: "check"
          color: "#FFFFFF"
          visible: root.riskAccepted
        }
      }
      Text {
        anchors.left: checkBox.right
        anchors.leftMargin: 9
        anchors.verticalCenter: parent.verticalCenter
        text: "我已阅读风险说明，并确认继续"
        color: root.theme.text
        font.pixelSize: root.theme.fontBody
      }
      MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.riskAccepted = !root.riskAccepted
      }
      Keys.onSpacePressed: root.riskAccepted = !root.riskAccepted
      Keys.onReturnPressed: root.riskAccepted = !root.riskAccepted
    }

    Text {
      text: root.request.note ? root.request.note
            : "确认令牌绑定当前目标序列号、分区与镜像指纹，写入前会重新预检，设备或文件发生变化会导致校验失败"
      color: root.theme.textMuted
      font.pixelSize: root.theme.fontTiny
      wrapMode: Text.WordWrap
      Layout.fillWidth: true
    }

    RowLayout {
      Layout.fillWidth: true
      spacing: 8
      Item { Layout.fillWidth: true }
      FtButton {
        theme: root.theme
        variant: "ghost"
        text: "取消"
        onClicked: root.close()
      }
      FtButton {
        theme: root.theme
        iconName: "check"
        text: root.request.confirmLabel ? root.request.confirmLabel : "确认执行"
        enabled: root.riskAccepted && !root.backend.busy
        onClicked: root.confirm()
      }
    }
  }
}
