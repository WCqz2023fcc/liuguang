import QtQuick
import QtQuick.Effects

// Blurred copy of the static window backdrop for one glass surface. The
// ShaderEffectSource is cached (live: false) and only the sourceRect needed by
// this panel is used, so the window is never blurred as one full-screen pass.
Item {
  id: root

  property Item backdropItem: null
  property real radius: 0
  property real blurRadius: 26
  readonly property bool hasBackdrop: root.backdropItem !== null &&
                                      root.width > 0 && root.height > 0
  property rect sourceArea: Qt.rect(0, 0, 0, 0)

  visible: root.hasBackdrop

  function updateSourceArea() {
    if (!root.backdropItem || root.width <= 0 || root.height <= 0) {
      root.sourceArea = Qt.rect(0, 0, 0, 0)
      return
    }
    const origin = root.mapToItem(root.backdropItem, 0, 0)
    root.sourceArea = Qt.rect(origin.x, origin.y, root.width, root.height)
  }

  onBackdropItemChanged: updateSourceArea()
  onWidthChanged: updateSourceArea()
  onHeightChanged: updateSourceArea()
  onXChanged: updateSourceArea()
  onYChanged: updateSourceArea()
  Component.onCompleted: updateSourceArea()

  Connections {
    target: root.parent
    function onXChanged() { root.updateSourceArea() }
    function onYChanged() { root.updateSourceArea() }
    function onWidthChanged() { root.updateSourceArea() }
    function onHeightChanged() { root.updateSourceArea() }
  }

  Rectangle {
    id: maskShape
    anchors.fill: parent
    radius: root.radius
    color: "white"
    visible: false
    layer.enabled: true
  }

  ShaderEffectSource {
    id: blurredBackdrop
    anchors.fill: parent
    sourceItem: root.backdropItem
    sourceRect: root.sourceArea
    live: false
    visible: false
  }

  MultiEffect {
    anchors.fill: parent
    source: blurredBackdrop
    blurEnabled: true
    // MultiEffect.blur is normalized (0..1); blurMax is the pixel radius.
    blur: 1.0
    blurMax: root.blurRadius
    maskEnabled: root.radius > 0
    maskSource: maskShape
  }
}
