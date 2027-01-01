import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Popup {
  id: root

  required property var theme

  property string tone: "info"
  property string heading: "提示"
  property string bodyText: ""
  property string hintText: ""
  property string detailsText: ""
  property string actionLabel: "关闭"
  property string secondaryLabel: ""

  signal secondaryClicked()

  parent: Overlay.overlay
  width: Math.min(560, parent ? parent.width - 80 : 560)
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

  function _toneColor() {
    if (root.tone === "error")
      return root.theme.error
    if (root.tone === "warning")
      return root.theme.warning
    if (root.tone === "success")
      return root.theme.success
    return root.theme.accent
  }

  function _toneBackground() {
    if (root.tone === "error")
      return root.theme.errorSoft
    if (root.tone === "warning")
      return root.theme.warningSoft
    if (root.tone === "success")
      return root.theme.successSoft
    return root.theme.primarySoft
  }

  function _iconName() {
    if (root.tone === "error")
      return "error"
    if (root.tone === "warning")
      return "warning"
    if (root.tone === "success")
      return "success"
    return "info"
  }

  function showError(error) {
    root.tone = "error"
    root.heading = error.title && error.title.length > 0 ? error.title : "操作失败"
    root.bodyText = error.message ? error.message : "发生了未知错误"
    root.hintText = error.hint ? error.hint : ""
    var lines = []
    if (error.code)
      lines.push("code: " + error.code + " · exit " + error.exitCode)
    if (error.details && error.details.length > 0)
      lines.push(error.details)
    if (error.exitStatus && error.exitStatus.length > 0)
      lines.push("tool exit status: " + error.exitStatus)
    root.detailsText = lines.join("\n")
    root.actionLabel = "关闭"
    root.secondaryLabel = ""
    root.open()
  }

  function showMessage(title, message, messageTone) {
    root.tone = messageTone
    root.heading = title
    root.bodyText = message
    root.hintText = ""
    root.detailsText = ""
    root.actionLabel = "关闭"
    root.secondaryLabel = ""
    root.open()
  }

  function showDiagnostics(title, message) {
    root.tone = "success"
    root.heading = title
    root.bodyText = message
    root.hintText = "复制路径按钮在下方；默认不会上传，分享前请再检查内容"
    root.detailsText = ""
    root.actionLabel = "关闭"
    root.secondaryLabel = "复制路径"
    root.open()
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
        color: root._toneBackground()
        Layout.alignment: Qt.AlignTop

        AppIcon {
          anchors.centerIn: parent
          width: 19
          height: 19
          name: root._iconName()
          color: root._toneColor()
        }
      }
      Text {
        text: root.heading
        color: root.theme.text
        font.pixelSize: 16
        font.weight: Font.DemiBold
        wrapMode: Text.Wrap
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
      }
      WindowButton {
        theme: root.theme
        iconName: "close"
        Layout.alignment: Qt.AlignTop
        onClicked: root.close()
      }
    }

    Text {
      visible: root.bodyText.length > 0
      text: root.bodyText
      color: root.theme.textSecondary
      font.pixelSize: root.theme.fontBody
      wrapMode: Text.Wrap
      lineHeight: 1.25
      Layout.fillWidth: true
    }

    RowLayout {
      visible: root.hintText.length > 0
      Layout.fillWidth: true
      spacing: 7

      AppIcon {
        name: "info"
        color: root.theme.accent
        Layout.preferredWidth: 15
        Layout.preferredHeight: 15
        Layout.alignment: Qt.AlignTop
      }
      Text {
        text: root.hintText
        color: root.theme.textSecondary
        font.pixelSize: root.theme.fontSmall
        wrapMode: Text.Wrap
        lineHeight: 1.2
        Layout.fillWidth: true
      }
    }

    ScrollView {
      id: detailsScroll
      visible: root.detailsText.length > 0
      Layout.fillWidth: true
      Layout.preferredHeight: Math.min(175, Math.max(54, detailsArea.implicitHeight + 10))
      clip: true

      TextArea {
        id: detailsArea
        width: detailsScroll.availableWidth
        text: root.detailsText
        readOnly: true
        selectByMouse: true
        color: root.theme.textSecondary
        selectionColor: root.theme.primary
        selectedTextColor: root.theme.textOnPrimary
        font.family: "monospace"
        font.pixelSize: 11
        wrapMode: TextEdit.WrapAnywhere
        leftPadding: 10
        rightPadding: 10
        topPadding: 9
        bottomPadding: 9
        background: Rectangle {
          radius: 6
          color: root.theme.field
          border.width: 1
          border.color: root.theme.border
        }
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Item { Layout.fillWidth: true }
      FtButton {
        visible: root.secondaryLabel.length > 0
        theme: root.theme
        text: root.secondaryLabel
        variant: "outline"
        iconName: "copy"
        onClicked: {
          root.secondaryClicked()
          root.close()
        }
      }
      FtButton {
        theme: root.theme
        text: root.actionLabel
        onClicked: root.close()
      }
    }
  }
}
