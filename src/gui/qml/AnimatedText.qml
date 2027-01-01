import QtQuick

// Single-line (or fixed-height) text that cross-fades and slides whenever its
// value changes. Home page cards use it for device values, subtitles and
// resource captions so found/lost and ADB <-> fastboot transitions never swap
// text instantly. Only the current value contributes to the implicit height,
// so surrounding layouts stay stable while the previous layer animates out.
Item {
  id: root

  property string text: ""
  property color color: "#F4F8FF"
  property int pixelSize: 12
  property int weight: Font.Normal
  property bool bold: false
  property string family: ""
  property int elide: Text.ElideRight
  property int horizontalAlignment: Text.AlignLeft
  property int wrapMode: Text.NoWrap
  property int maximumLineCount: 1
  property int duration: 240
  property real slideDistance: 8

  property string currentText: root.text
  property string previousText: ""
  property bool animating: false
  property bool ready: false

  implicitWidth: currentLabel.implicitWidth
  implicitHeight: currentLabel.implicitHeight

  function _font() {
    if (root.family.length > 0)
      return Qt.font({ pixelSize: root.pixelSize, weight: root.weight, bold: root.bold,
                       family: root.family })
    return Qt.font({ pixelSize: root.pixelSize, weight: root.weight, bold: root.bold })
  }

  function animateTo(value) {
    if (value === root.currentText)
      return
    transition.stop()
    root.animating = false
    root.previousText = root.currentText
    root.currentText = value
    previousLabel.opacity = 1
    previousLabel.x = 0
    currentLabel.opacity = 0
    currentLabel.x = root.slideDistance
    root.animating = true
    transition.restart()
  }

  onTextChanged: {
    if (!root.ready) {
      root.currentText = root.text
      return
    }
    root.animateTo(root.text)
  }

  Component.onCompleted: {
    root.currentText = root.text
    root.previousText = ""
    currentLabel.opacity = 1
    currentLabel.x = 0
    previousLabel.opacity = 0
    previousLabel.x = 0
    root.ready = true
  }

  Behavior on color {
    ColorAnimation { duration: root.duration; easing.type: Easing.OutCubic }
  }

  Text {
    id: previousLabel
    width: root.width
    x: 0
    anchors.verticalCenter: parent.verticalCenter
    text: root.previousText
    color: root.color
    font: root._font()
    elide: root.elide
    horizontalAlignment: root.horizontalAlignment
    wrapMode: root.wrapMode
    maximumLineCount: root.maximumLineCount
    opacity: 0
    visible: opacity > 0
  }

  Text {
    id: currentLabel
    width: root.width
    x: 0
    anchors.verticalCenter: parent.verticalCenter
    text: root.currentText
    color: root.color
    font: root._font()
    elide: root.elide
    horizontalAlignment: root.horizontalAlignment
    wrapMode: root.wrapMode
    maximumLineCount: root.maximumLineCount
    opacity: 1
  }

  ParallelAnimation {
    id: transition
    running: false
    NumberAnimation {
      target: previousLabel
      property: "opacity"
      from: 1
      to: 0
      duration: root.duration
      easing.type: Easing.OutCubic
    }
    NumberAnimation {
      target: previousLabel
      property: "x"
      from: 0
      to: -root.slideDistance
      duration: root.duration
      easing.type: Easing.OutCubic
    }
    NumberAnimation {
      target: currentLabel
      property: "opacity"
      from: 0
      to: 1
      duration: root.duration
      easing.type: Easing.OutCubic
    }
    NumberAnimation {
      target: currentLabel
      property: "x"
      from: root.slideDistance
      to: 0
      duration: root.duration
      easing.type: Easing.OutCubic
    }
    onFinished: {
      root.previousText = ""
      previousLabel.opacity = 0
      root.animating = false
    }
  }
}
