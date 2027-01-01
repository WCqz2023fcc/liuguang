import QtQuick

// Small line-icon set drawn with Canvas so the UI needs no external icon
// font or SVG theme. Icons are drawn on a 24x24 grid and scale smoothly.
Canvas {
  id: root

  required property string name
  property color color: "#B8C7E6"
  property bool filled: false
  property real strokeWidth: 1.7

  implicitWidth: 20
  implicitHeight: 20

  onPaint: {
    var ctx = getContext("2d")
    ctx.clearRect(0, 0, width, height)
    var scale = Math.min(width, height) / 24
    ctx.save()
    ctx.scale(scale, scale)
    ctx.strokeStyle = root.color
    ctx.fillStyle = root.color
    ctx.lineWidth = root.strokeWidth
    ctx.lineCap = "round"
    ctx.lineJoin = "round"
    root._draw(ctx, root.name)
    ctx.restore()
  }

  onNameChanged: requestPaint()
  onColorChanged: requestPaint()
  onFilledChanged: requestPaint()
  onStrokeWidthChanged: requestPaint()
  onWidthChanged: requestPaint()
  onHeightChanged: requestPaint()

  function _roundRect(ctx, x, y, w, h, radius) {
    var r = Math.min(radius, Math.min(w, h) / 2)
    ctx.beginPath()
    ctx.moveTo(x + r, y)
    ctx.lineTo(x + w - r, y)
    ctx.quadraticCurveTo(x + w, y, x + w, y + r)
    ctx.lineTo(x + w, y + h - r)
    ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h)
    ctx.lineTo(x + r, y + h)
    ctx.quadraticCurveTo(x, y + h, x, y + h - r)
    ctx.lineTo(x, y + r)
    ctx.quadraticCurveTo(x, y, x + r, y)
    ctx.closePath()
  }

  function _rect(ctx, x, y, w, h, radius, fill) {
    _roundRect(ctx, x, y, w, h, radius)
    if (fill)
      ctx.fill()
    else
      ctx.stroke()
  }

  function _path(ctx, points, close, fill) {
    ctx.beginPath()
    ctx.moveTo(points[0], points[1])
    for (var i = 2; i < points.length; i += 2)
      ctx.lineTo(points[i], points[i + 1])
    if (close)
      ctx.closePath()
    if (fill) {
      ctx.fill()
      ctx.stroke()
    } else {
      ctx.stroke()
    }
  }

  function _line(ctx, x1, y1, x2, y2) {
    ctx.beginPath()
    ctx.moveTo(x1, y1)
    ctx.lineTo(x2, y2)
    ctx.stroke()
  }

  function _circle(ctx, cx, cy, radius) {
    ctx.beginPath()
    ctx.arc(cx, cy, radius, 0, Math.PI * 2)
    ctx.stroke()
  }

  function _draw(ctx, name) {
    if (name === "overview") {
      _rect(ctx, 3, 3, 7, 7, 1.4, false)
      _rect(ctx, 14, 3, 7, 7, 1.4, false)
      _rect(ctx, 3, 14, 7, 7, 1.4, false)
      _rect(ctx, 14, 14, 7, 7, 1.4, false)
    } else if (name === "bolt") {
      _path(ctx, [13, 2, 4, 14, 11, 14, 10, 22, 20, 10, 13, 10], true, root.filled)
    } else if (name === "flash") {
      _path(ctx, [13, 2, 4, 14, 11, 14, 10, 22, 20, 10, 13, 10], true, false)
    } else if (name === "trash") {
      _line(ctx, 4, 7, 20, 7)
      _path(ctx, [9, 7, 9, 4, 15, 4, 15, 7], false, false)
      _path(ctx, [6, 7, 7, 21, 17, 21, 18, 7], false, false)
      _line(ctx, 10, 11, 10, 17)
      _line(ctx, 14, 11, 14, 17)
    } else if (name === "erase") {
      _path(ctx, [4, 7, 20, 7], false, false)
      _path(ctx, [9, 7, 9, 4, 15, 4, 15, 7], false, false)
      _path(ctx, [6, 7, 7, 21, 17, 21, 18, 7], false, false)
      _line(ctx, 10, 11, 10, 17)
      _line(ctx, 14, 11, 14, 17)
    } else if (name === "download") {
      _path(ctx, [4, 15, 4, 20, 20, 20, 20, 15], false, false)
      _line(ctx, 12, 4, 12, 15)
      _path(ctx, [8, 11, 12, 15, 16, 11], false, false)
    } else if (name === "upload") {
      _path(ctx, [4, 15, 4, 20, 20, 20, 20, 15], false, false)
      _line(ctx, 12, 15, 12, 4)
      _path(ctx, [8, 8, 12, 4, 16, 8], false, false)
    } else if (name === "shield") {
      _path(ctx, [12, 3, 20, 6, 20, 13, 16, 19, 12, 21, 8, 19, 4, 13, 4, 6], true, false)
      _path(ctx, [8, 12, 11, 15, 16, 9], false, false)
    } else if (name === "verify") {
      _path(ctx, [12, 3, 20, 6, 20, 13, 16, 19, 12, 21, 8, 19, 4, 13, 4, 6], true, false)
      _path(ctx, [8, 12, 11, 15, 16, 9], false, false)
    } else if (name === "restore") {
      _path(ctx, [4, 15, 4, 20, 20, 20, 20, 15], false, false)
      _line(ctx, 12, 15, 12, 4)
      _path(ctx, [8, 8, 12, 4, 16, 8], false, false)
    } else if (name === "terminal") {
      _rect(ctx, 3, 4, 18, 16, 2.2, false)
      _path(ctx, [7, 9, 11, 12, 7, 15], false, false)
      _line(ctx, 13, 15, 17, 15)
    } else if (name === "ai") {
      _rect(ctx, 3, 4, 18, 13, 2.4, false)
      _path(ctx, [8, 17, 8, 21, 13, 17], false, false)
      _line(ctx, 7, 9, 17, 9)
      _line(ctx, 7, 13, 14, 13)
    } else if (name === "settings") {
      _line(ctx, 4, 7, 20, 7)
      _line(ctx, 4, 12, 20, 12)
      _line(ctx, 4, 17, 20, 17)
      _circle(ctx, 9, 7, 2)
      _circle(ctx, 15, 12, 2)
      _circle(ctx, 10, 17, 2)
    } else if (name === "send") {
      _path(ctx, [3, 20, 21, 12, 3, 4, 6, 12], true, false)
      _line(ctx, 6, 12, 13, 12)
    } else if (name === "clock") {
      _circle(ctx, 12, 12, 9)
      _path(ctx, [12, 7, 12, 12, 16, 14], false, false)
    } else if (name === "list") {
      _line(ctx, 9, 6, 20, 6)
      _line(ctx, 9, 12, 20, 12)
      _line(ctx, 9, 18, 20, 18)
      ctx.beginPath()
      ctx.arc(4.5, 6, 1.2, 0, Math.PI * 2)
      ctx.fill()
      ctx.beginPath()
      ctx.arc(4.5, 12, 1.2, 0, Math.PI * 2)
      ctx.fill()
      ctx.beginPath()
      ctx.arc(4.5, 18, 1.2, 0, Math.PI * 2)
      ctx.fill()
    } else if (name === "info") {
      _circle(ctx, 12, 12, 9)
      ctx.beginPath()
      ctx.arc(12, 7.7, 1.15, 0, Math.PI * 2)
      ctx.fill()
      _line(ctx, 12, 11, 12, 17)
    } else if (name === "refresh") {
      ctx.beginPath()
      ctx.arc(12, 12, 8, -Math.PI * 0.25, Math.PI * 1.25)
      ctx.stroke()
      // Arrow at the clockwise end of the arc, pointing along the clockwise tangent.
      _path(ctx, [7.8, 4.9, 7.3, 8.0, 4.7, 5.4], true, true)
    } else if (name === "close") {
      _line(ctx, 6, 6, 18, 18)
      _line(ctx, 18, 6, 6, 18)
    } else if (name === "minimize") {
      _line(ctx, 5, 12, 19, 12)
    } else if (name === "maximize") {
      _rect(ctx, 4, 4, 16, 16, 1.6, false)
    } else if (name === "restore-window") {
      _rect(ctx, 8, 3, 13, 13, 1.6, false)
      _rect(ctx, 3, 8, 13, 13, 1.6, false)
    } else if (name === "chevron-down") {
      _path(ctx, [6, 9, 12, 15, 18, 9], false, false)
    } else if (name === "chevron-right") {
      _path(ctx, [9, 6, 15, 12, 9, 18], false, false)
    } else if (name === "phone") {
      _rect(ctx, 5.5, 2, 13, 20, 2.2, false)
      _line(ctx, 9, 18, 15, 18)
    } else if (name === "code" || name === "memory") {
      _rect(ctx, 7, 7, 10, 10, 1.2, false)
      _rect(ctx, 10, 10, 4, 4, 0.5, false)
      _line(ctx, 4, 9, 7, 9)
      _line(ctx, 4, 15, 7, 15)
      _line(ctx, 17, 9, 20, 9)
      _line(ctx, 17, 15, 20, 15)
      _line(ctx, 9, 4, 9, 7)
      _line(ctx, 15, 4, 15, 7)
      _line(ctx, 9, 17, 9, 20)
      _line(ctx, 15, 17, 15, 20)
    } else if (name === "barcode") {
      _line(ctx, 4, 5, 4, 19)
      _line(ctx, 7.5, 5, 7.5, 19)
      _line(ctx, 11, 3, 11, 21)
      _line(ctx, 14, 5, 14, 19)
      _line(ctx, 17, 5, 17, 19)
      _line(ctx, 20, 5, 20, 19)
    } else if (name === "signal") {
      _path(ctx, [4, 19, 4, 15], false, false)
      _path(ctx, [9, 19, 9, 11], false, false)
      _path(ctx, [14, 19, 14, 8], false, false)
      _path(ctx, [19, 19, 19, 4], false, false)
    } else if (name === "storage") {
      _rect(ctx, 3, 5, 18, 14, 2, false)
      _line(ctx, 3, 10, 21, 10)
      _line(ctx, 7, 15, 13, 15)
      ctx.beginPath()
      ctx.arc(17, 15, 1.2, 0, Math.PI * 2)
      ctx.fill()
    } else if (name === "battery") {
      _rect(ctx, 3, 8, 16, 9, 1.8, false)
      _line(ctx, 21, 10.5, 21, 14.5)
      _rect(ctx, 5, 10, 5, 5, 0.7, true)
      _rect(ctx, 11.5, 10, 5, 5, 0.7, true)
    } else if (name === "power") {
      ctx.beginPath()
      ctx.arc(12, 13, 8, -Math.PI * 0.28, Math.PI * 1.28)
      ctx.stroke()
      _line(ctx, 12, 2, 12, 11)
    } else if (name === "fastboot") {
      _path(ctx, [13, 2, 4, 14, 11, 14, 10, 22, 20, 10, 13, 10], true, false)
    } else if (name === "fastbootd" || name === "layers") {
      _path(ctx, [12, 3, 21, 8, 12, 13, 3, 8], true, false)
      _path(ctx, [3, 13, 12, 18, 21, 13], false, false)
      _path(ctx, [3, 17.5, 12, 22, 21, 17.5], false, false)
    } else if (name === "recovery") {
      ctx.beginPath()
      ctx.arc(12, 12, 8, -Math.PI * 0.55, Math.PI * 1.1)
      ctx.stroke()
      _path(ctx, [17, 4, 20, 8, 15.5, 8.5], false, false)
      ctx.beginPath()
      ctx.arc(12, 12, 2.1, 0, Math.PI * 2)
      ctx.fill()
    } else if (name === "edl") {
      _circle(ctx, 12, 12, 9)
      _path(ctx, [13, 6, 8, 13, 12, 13, 11, 18, 16, 11, 12, 11], true, false)
    } else if (name === "folder") {
      _path(ctx, [3, 7, 10, 7, 12, 9, 21, 9, 21, 20, 3, 20], true, false)
    } else if (name === "check") {
      _path(ctx, [5, 12, 10, 17, 19, 7], false, false)
    } else if (name === "copy") {
      _rect(ctx, 8, 8, 11, 12, 1.6, false)
      _path(ctx, [5, 16, 5, 4, 15, 4], false, false)
    } else if (name === "warning") {
      _path(ctx, [12, 3, 22, 20, 2, 20], true, false)
      _line(ctx, 12, 9, 12, 14.5)
      ctx.beginPath()
      ctx.arc(12, 17.2, 1.05, 0, Math.PI * 2)
      ctx.fill()
    } else if (name === "error") {
      _circle(ctx, 12, 12, 9)
      _line(ctx, 8.5, 8.5, 15.5, 15.5)
      _line(ctx, 15.5, 8.5, 8.5, 15.5)
    } else if (name === "success") {
      _circle(ctx, 12, 12, 9)
      _path(ctx, [8, 12, 11, 15, 16.5, 8.5], false, false)
    } else if (name === "file") {
      _path(ctx, [6, 3, 14, 3, 19, 8, 19, 21, 6, 21], true, false)
      _path(ctx, [14, 3, 14, 8, 19, 8], false, false)
    } else if (name === "chevron-up") {
      _path(ctx, [6, 15, 12, 9, 18, 15], false, false)
    }
  }
}
