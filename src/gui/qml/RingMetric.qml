import QtQuick

Item {
  id: root

  required property var theme
  property string label: ""
  property int percent: 0
  property string detail: ""
  property bool available: true

  implicitWidth: 92
  implicitHeight: 110

  Item {
    id: ringBox
    width: 76
    height: 76
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: parent.top

    Canvas {
      id: ring
      anchors.fill: parent

      onPaint: {
        var ctx = getContext("2d")
        ctx.clearRect(0, 0, width, height)
        var lineWidth = 8
        var radius = (Math.min(width, height) - lineWidth) / 2
        var cx = width / 2
        var cy = height / 2

        ctx.lineWidth = lineWidth
        ctx.lineCap = "round"
        ctx.strokeStyle = root.theme.track
        ctx.beginPath()
        ctx.arc(cx, cy, radius, 0, Math.PI * 2)
        ctx.stroke()

        if (root.available && root.percent > 0) {
          var fraction = Math.min(root.percent, 100) / 100
          ctx.strokeStyle = root.theme.accent
          ctx.beginPath()
          if (fraction >= 0.999) {
            ctx.arc(cx, cy, radius, 0, Math.PI * 2)
          } else {
            ctx.arc(cx, cy, radius, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * fraction)
          }
          ctx.stroke()
        }
      }

      onWidthChanged: requestPaint()
      onHeightChanged: requestPaint()
    }

    Text {
      anchors.centerIn: parent
      text: root.available ? root.percent + "%" : "—"
      color: root.available ? root.theme.accent : root.theme.textMuted
      font.pixelSize: 18
      font.weight: Font.DemiBold
    }
  }

  Text {
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: ringBox.bottom
    anchors.topMargin: 5
    text: root.label
    color: root.theme.textSecondary
    font.pixelSize: 12
    font.weight: Font.Medium
  }

  Text {
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: ringBox.bottom
    anchors.topMargin: 22
    width: Math.max(0, root.width - 2)
    text: root.detail.length > 0 ? root.detail : "—"
    color: root.theme.textMuted
    font.pixelSize: 10
    elide: Text.ElideRight
    horizontalAlignment: Text.AlignHCenter
  }

  Connections {
    target: root
    function onPercentChanged() { ring.requestPaint() }
    function onAvailableChanged() { ring.requestPaint() }
  }
}
