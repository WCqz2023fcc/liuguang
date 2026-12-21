import QtQuick

Rectangle {
  id: root
  required property var theme
  property int markSize: 40
  property bool large: false

  width: markSize
  height: markSize
  radius: large ? markSize * 0.28 : markSize * 0.26
  color: theme.primary
  border.width: 0

  // Soft highlight in the top-left corner keeps the mark from looking like a
  // flat solid block while staying within the blue palette.
  Rectangle {
    anchors.left: parent.left
    anchors.top: parent.top
    anchors.leftMargin: 2
    anchors.topMargin: 2
    width: root.markSize * 0.45
    height: width
    radius: width / 2
    color: "#2EFFFFFF"
  }

  AppIcon {
    anchors.centerIn: parent
    width: root.markSize * 0.62
    height: width
    name: "bolt"
    color: "#FFFFFF"
    filled: true
    strokeWidth: 1.3
  }
}
