import QtQuick
import QtQuick.Controls.Basic

ComboBox {
  id: root

  required property var theme
  property string placeholderText: ""

  implicitHeight: 34
  leftPadding: 10
  rightPadding: 30
  topPadding: 0
  bottomPadding: 0
  font.pixelSize: theme.fontBody
  hoverEnabled: true
  palette.window: theme.dialog
  palette.windowText: theme.text
  palette.base: theme.field
  palette.text: theme.text
  palette.button: theme.field
  palette.buttonText: theme.text
  palette.highlight: theme.primary
  palette.highlightedText: theme.textOnPrimary
  palette.mid: theme.border
  palette.dark: theme.accent

  contentItem: Text {
    leftPadding: 0
    rightPadding: 4
    text: root.currentIndex >= 0 ? root.displayText : root.placeholderText
    color: root.currentIndex >= 0 ? root.theme.text : root.theme.textMuted
    font: root.font
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
  }

  background: Rectangle {
    radius: root.theme.controlRadius
    color: root.enabled ? root.theme.field : root.theme.fieldDisabled
    border.width: root.activeFocus || root.popup.visible ? 1.2 : 1
    border.color: root.activeFocus || root.popup.visible ? root.theme.accent
                                                          : root.theme.fieldBorder
    Behavior on border.color { ColorAnimation { duration: 100 } }
  }

  indicator: AppIcon {
    x: root.width - width - 9
    y: (root.height - height) / 2
    width: 14
    height: 14
    name: "chevron-down"
    color: root.theme.textSecondary
  }

  delegate: ItemDelegate {
    id: item
    width: root.popup.availableWidth
    implicitHeight: 32
    highlighted: root.highlightedIndex === index

    contentItem: Text {
      text: root.textAt(index)
      color: item.highlighted ? root.theme.accent : root.theme.text
      font.pixelSize: root.theme.fontBody
      verticalAlignment: Text.AlignVCenter
      elide: Text.ElideRight
    }
    background: Rectangle {
      color: item.highlighted ? root.theme.primarySoft : "transparent"
      radius: 4
    }
  }
}
