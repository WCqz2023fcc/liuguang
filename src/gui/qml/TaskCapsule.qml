import QtQuick
import QtQuick.Layouts

// Non-modal top-of-window notification. Every feature feeds the shared
// NotificationCenter; this item only renders the current capsule state.
Item {
  id: root

  required property var theme
  required property var notifications
  property Item backdropItem: null
  property real topOffset: 54

  signal openLogsRequested()

  readonly property bool shown: root.notifications && root.notifications.state !== "hidden"
  readonly property bool running: root.notifications && root.notifications.state === "running"
  readonly property bool success: root.notifications && root.notifications.state === "success"
  readonly property bool error: root.notifications && root.notifications.state === "error"
  readonly property bool info: root.notifications && root.notifications.state === "info"
  readonly property bool expanded: root.notifications
                                    && root.notifications.expanded === true
  readonly property bool cancellable: root.notifications
                                      && root.notifications.cancellable === true
  readonly property real maxWidth: root.parent ? Math.min(520, root.parent.width - 48) : 520
  readonly property real capsuleRadius: root.expanded ? 14 : 20
  readonly property color toneColor: {
    if (root.success)
      return root.theme.success
    if (root.error)
      return root.theme.error
    if (root.info)
      return root.theme.accent
    return root.theme.accent
  }

  width: root.expanded ? root.maxWidth
                       : Math.min(root.maxWidth,
                                  Math.max(220, headerRow.implicitWidth + 50
                                                + (root.running && root.cancellable ? 56 : 0)))
  height: 40 + (root.expanded ? detailSection.implicitHeight : 0)
  y: root.shown ? root.topOffset : -(root.height + 24)
  opacity: root.shown ? 1 : 0
  visible: opacity > 0
  enabled: root.shown
  z: 120

  Behavior on y { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
  Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
  Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
  Behavior on height { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

  Rectangle {
    anchors.fill: parent
    anchors.topMargin: 3
    anchors.bottomMargin: -3
    radius: root.capsuleRadius + 0.5
    color: root.theme.shadow
    opacity: 0.55
  }
  Rectangle {
    anchors.fill: parent
    anchors.topMargin: 1
    anchors.bottomMargin: -1
    radius: root.capsuleRadius
    color: root.theme.shadow
    opacity: 0.8
  }
  GlassBackdrop {
    anchors.fill: parent
    backdropItem: root.backdropItem
    radius: root.capsuleRadius
  }
  Rectangle {
    anchors.fill: parent
    radius: root.capsuleRadius
    color: root.theme.dialog
    border.width: 1
    border.color: root.theme.border
  }

  Item {
    id: headerArea
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: parent.top
    height: 40

    MouseArea {
      anchors.fill: parent
      anchors.rightMargin: 34
      acceptedButtons: Qt.LeftButton
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: root.notifications.toggleExpanded()
    }

    Row {
      id: headerRow
      anchors.left: parent.left
      anchors.leftMargin: 14
      anchors.verticalCenter: parent.verticalCenter
      spacing: 9

      Item {
        width: 18
        height: 18

        AppIcon {
          id: spinner
          visible: root.running
          anchors.centerIn: parent
          width: 17
          height: 17
          name: "refresh"
          color: root.theme.accent

          RotationAnimator on rotation {
            from: 0
            to: 360
            duration: 900
            loops: Animation.Infinite
            running: root.running
            direction: RotationAnimator.Clockwise
          }
        }
        Rectangle {
          visible: root.shown && !root.running
          anchors.centerIn: parent
          width: 9
          height: 9
          radius: 4.5
          color: root.toneColor
        }
      }

      TextMetrics {
        id: titleMetrics
        font: titleText.font
        text: titleText.text
      }

      Text {
        id: titleText
        // Measure with TextMetrics instead of binding to implicitWidth: elide
        // can make implicitWidth depend on width and trigger a binding loop
        // while progress updates change the capsule.
        width: Math.min(titleMetrics.advanceWidth,
                        root.expanded ? (root.cancellable ? 344 : 400)
                                      : (root.cancellable ? 264 : 320))
        text: root.notifications ? root.notifications.title : ""
        color: root.theme.text
        font.pixelSize: root.theme.fontBody
        font.weight: Font.Medium
        elide: Text.ElideRight
        maximumLineCount: 1
      }

      Text {
        visible: root.notifications && root.notifications.progress >= 0
        text: visible
              ? Math.round(root.notifications.progress * 100) + "%" : ""
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
      }
    }

    Rectangle {
      visible: root.notifications && root.notifications.progress >= 0
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      anchors.leftMargin: root.capsuleRadius
      anchors.rightMargin: root.capsuleRadius
      height: 2
      radius: 1
      color: root.theme.track
      clip: true

      Rectangle {
        height: parent.height
        width: parent.width * Math.max(0, Math.min(1, root.notifications
                                                     ? root.notifications.progress : 0))
        radius: 1
        color: root.theme.accent
        Behavior on width { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
      }
    }

    WindowButton {
      anchors.right: parent.right
      anchors.rightMargin: 6
      anchors.verticalCenter: parent.verticalCenter
      theme: root.theme
      iconName: "close"
      iconSize: 13
      onClicked: root.notifications.dismiss()
    }
    FtButton {
      anchors.right: parent.right
      anchors.rightMargin: 42
      anchors.verticalCenter: parent.verticalCenter
      visible: root.running && root.cancellable
      implicitHeight: 26
      leftPadding: 10
      rightPadding: 10
      theme: root.theme
      text: "取消"
      variant: "ghost"
      onClicked: root.notifications.requestCancel()
    }
  }

  Column {
    id: detailSection
    visible: root.expanded
    anchors.left: parent.left
    anchors.right: parent.right
    anchors.top: headerArea.bottom
    spacing: 8

    Rectangle {
      width: parent.width
      height: 1
      color: root.theme.divider
    }
    Text {
      x: 14
      width: Math.max(0, parent.width - 28)
      text: {
        if (!root.notifications)
          return ""
        return root.notifications.detail.length > 0
            ? root.notifications.detail : "可在运行日志查看完整输出"
      }
      color: root.theme.textSecondary
      font.pixelSize: root.theme.fontSmall
      wrapMode: Text.Wrap
      maximumLineCount: 8
      elide: Text.ElideRight
      textFormat: Text.PlainText
    }
    RowLayout {
      x: 14
      width: Math.max(0, parent.width - 28)
      spacing: 8

      FtButton {
        theme: root.theme
        text: "运行日志"
        iconName: "list"
        variant: "outline"
        onClicked: {
          root.notifications.collapse()
          root.openLogsRequested()
        }
      }
      Item { Layout.fillWidth: true }
      FtButton {
        theme: root.theme
        text: "关闭"
        variant: "ghost"
        onClicked: root.notifications.dismiss()
      }
    }
    Item {
      width: 1
      height: 4
    }
  }
}
