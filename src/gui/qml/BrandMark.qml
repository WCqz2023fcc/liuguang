import QtQuick

Item {
  id: root
  required property var theme
  property int markSize: 40
  property bool large: false

  width: markSize
  height: markSize

  Image {
    anchors.fill: parent
    source: "qrc:/assets/icons/liuguang-256.png"
    sourceSize.width: 256
    sourceSize.height: 256
    fillMode: Image.PreserveAspectFit
    smooth: true
    mipmap: true
  }
}
