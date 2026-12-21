import QtQuick
import QtQuick.Controls.Basic

TextField {
  id: root

  required property var theme
  property bool invalid: false

  implicitHeight: 34
  leftPadding: 10
  rightPadding: 10
  topPadding: 0
  bottomPadding: 0
  color: enabled ? theme.text : theme.textMuted
  placeholderTextColor: theme.textMuted
  selectionColor: theme.primary
  selectedTextColor: "#FFFFFF"
  font.pixelSize: theme.fontBody
  selectByMouse: true
  verticalAlignment: TextInput.AlignVCenter

  background: Rectangle {
    radius: root.theme.controlRadius
    color: root.enabled ? root.theme.field : root.theme.fieldDisabled
    border.width: root.activeFocus ? 1.4 : 1
    border.color: root.invalid ? root.theme.error : root.activeFocus ? root.theme.accent
                                                                      : root.theme.fieldBorder
    Behavior on border.color { ColorAnimation { duration: 100 } }
  }
}
