import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Button {
  id: root

  required property var theme
  property string variant: "primary"
  property string iconName: ""
  property int iconSize: 16

  implicitHeight: 34
  hoverEnabled: true
  leftPadding: 12
  rightPadding: 12
  topPadding: 0
  bottomPadding: 0
  font.pixelSize: theme.fontBody
  font.weight: Font.Medium

  opacity: enabled ? 1.0 : 0.46
  Behavior on opacity { NumberAnimation { duration: 90 } }

  function _bgColor() {
    if (variant === "soft") {
      return down || hovered ? theme.primarySoftHover : theme.primarySoft
    }
    if (variant === "ghost") {
      return down ? theme.primarySoft : hovered ? theme.hover : "transparent"
    }
    if (variant === "outline") {
      return down ? theme.primarySoft : hovered ? theme.hover : "transparent"
    }
    if (variant === "danger") {
      return down ? theme.dangerPressed : hovered ? theme.dangerHover : theme.danger
    }
    return down ? theme.primaryPressed : hovered ? theme.primaryHover : theme.primary
  }

  function _fgColor() {
    if (variant === "primary" || variant === "danger")
      return theme.textOnPrimary
    if (variant === "soft" || variant === "outline")
      return theme.accent
    return theme.textSecondary
  }

  function _borderColor() {
    if (activeFocus)
      return theme.accent
    if (variant === "outline")
      return theme.primaryLine
    return "transparent"
  }

  background: Rectangle {
    radius: root.theme.controlRadius
    color: root._bgColor()
    border.width: root.activeFocus || root.variant === "outline" ? 1 : 0
    border.color: root._borderColor()
    Behavior on color { ColorAnimation { duration: 90 } }
  }

  contentItem: RowLayout {
    spacing: 6
    AppIcon {
      visible: root.iconName.length > 0
      name: root.iconName
      color: root._fgColor()
      Layout.preferredWidth: root.iconSize
      Layout.preferredHeight: root.iconSize
      Layout.alignment: Qt.AlignVCenter
    }
    Text {
      visible: root.text.length > 0
      text: root.text
      color: root._fgColor()
      font: root.font
      elide: Text.ElideRight
      verticalAlignment: Text.AlignVCenter
      Layout.alignment: Qt.AlignVCenter
      Layout.fillWidth: true
      horizontalAlignment: Text.AlignHCenter
    }
  }
}
