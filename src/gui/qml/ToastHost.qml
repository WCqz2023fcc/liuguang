import QtQuick
import QtQuick.Layouts

// Non-modal bottom-right toast stack (above the status bar). It only renders
// ToastCenter's queue: orange warnings, red errors and blue info toasts fade and
// slide in/out, collapse smoothly when dismissed, and never cover or block the
// rest of the page (only the individual cards consume clicks).
Item {
  id: root
  objectName: "toastHost"

  required property var theme
  required property var toasts
  property real spacing: 8
  property int enterDuration: 220
  property int exitDuration: 220
  property real maxWidth: 440

  readonly property int count: toastModel.count

  width: Math.min(root.maxWidth, parent ? parent.width - 36 : root.maxWidth)
  height: stack.height

  function _rowFor(entry_id) {
    for (var i = 0; i < toastModel.count; ++i) {
      if (toastModel.get(i).entryId === entry_id)
        return i
    }
    return -1
  }

  // Reconcile the rendered rows with ToastCenter's list. New entries are
  // appended (newest at the bottom), removed entries are marked closing so the
  // delegate can fade/slide/collapse before it is deleted.
  function sync() {
    var remote = root.toasts && root.toasts.toasts ? root.toasts.toasts : []
    var seen = {}
    for (var r = 0; r < remote.length; ++r) {
      var item = remote[r]
      var id = item.id
      seen[String(id)] = true
      var row = root._rowFor(id)
      var tone = String(item.tone ? item.tone : "info")
      var title = String(item.title ? item.title : "")
      var message = String(item.message ? item.message : "")
      if (row < 0) {
        toastModel.append({
          entryId: id,
          tone: tone,
          title: title,
          message: message,
          closing: false
        })
      } else {
        var current = toastModel.get(row)
        if (current.tone !== tone)
          toastModel.setProperty(row, "tone", tone)
        if (current.title !== title)
          toastModel.setProperty(row, "title", title)
        if (current.message !== message)
          toastModel.setProperty(row, "message", message)
      }
    }
    for (var j = toastModel.count - 1; j >= 0; --j) {
      var rowData = toastModel.get(j)
      if (!seen[String(rowData.entryId)] && !rowData.closing)
        toastModel.setProperty(j, "closing", true)
    }
  }

  function finishClose(entry_id) {
    var row = root._rowFor(entry_id)
    if (row >= 0)
      toastModel.remove(row)
  }

  onToastsChanged: sync()
  Component.onCompleted: sync()

  Connections {
    target: root.toasts
    function onChanged() { root.sync() }
  }

  ListModel {
    id: toastModel
  }

  Column {
    id: stack
    objectName: "toastStack"
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    width: root.width
    spacing: 0

    Repeater {
      model: toastModel
      delegate: Item {
        id: toastRoot

        required property int entryId
        required property string tone
        required property string title
        required property string message
        required property bool closing

        readonly property bool isWarning: toastRoot.tone === "warning"
        readonly property bool isError: toastRoot.tone === "error"
        readonly property bool isInfo: toastRoot.tone === "info"
        readonly property color toneColor: toastRoot.isError
                                           ? root.theme.error
                                           : toastRoot.isWarning ? root.theme.warning
                                                                 : root.theme.accent
        readonly property color toneSoft: toastRoot.isError
                                          ? root.theme.errorSoft
                                          : toastRoot.isWarning ? root.theme.warningSoft
                                                                : root.theme.primarySoft
        readonly property real enterHeight: card.height + root.spacing

        width: stack.width
        // Animate the row's own height so old toasts slide up smoothly when a
        // new one arrives and collapse smoothly when one leaves. The card is
        // anchored to the bottom of the row, keeping it in place at the stack's
        // bottom edge while the row grows or shrinks.
        height: 0
        opacity: 0
        x: 18

        Component.onCompleted: enterAnimation.restart()
        onClosingChanged: {
          if (toastRoot.closing) {
            enterAnimation.stop()
            exitAnimation.restart()
          }
        }

        ParallelAnimation {
          id: enterAnimation
          NumberAnimation {
            target: toastRoot
            property: "height"
            from: 0
            to: toastRoot.enterHeight
            duration: root.enterDuration
            easing.type: Easing.OutCubic
          }
          NumberAnimation {
            target: toastRoot
            property: "opacity"
            from: 0
            to: 1
            duration: root.enterDuration
            easing.type: Easing.OutCubic
          }
          NumberAnimation {
            target: toastRoot
            property: "x"
            from: 18
            to: 0
            duration: root.enterDuration
            easing.type: Easing.OutCubic
          }
        }

        ParallelAnimation {
          id: exitAnimation
          NumberAnimation {
            target: toastRoot
            property: "opacity"
            to: 0
            duration: root.exitDuration
            easing.type: Easing.InCubic
          }
          NumberAnimation {
            target: toastRoot
            property: "x"
            to: 18
            duration: root.exitDuration
            easing.type: Easing.InCubic
          }
          NumberAnimation {
            target: toastRoot
            property: "height"
            to: 0
            duration: root.exitDuration
            easing.type: Easing.OutCubic
          }
          onFinished: root.finishClose(toastRoot.entryId)
        }

        Rectangle {
          id: card
          objectName: "toastCard"
          anchors.bottom: parent.bottom
          width: parent.width
          height: toastLayout.implicitHeight + 20
          radius: 10
          color: root.theme.dialog
          border.width: 1
          border.color: toastRoot.toneColor

          MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton
            onClicked: {}
          }

          Rectangle {
            anchors.left: parent.left
            anchors.leftMargin: 4
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 10
            anchors.bottomMargin: 10
            width: 3
            radius: 1.5
            color: toastRoot.toneColor
          }

          RowLayout {
            id: toastLayout
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 12
            anchors.rightMargin: 5
            spacing: 8

            Rectangle {
              Layout.preferredWidth: 24
              Layout.preferredHeight: 24
              radius: 7
              color: toastRoot.toneSoft
              Layout.alignment: Qt.AlignTop

              AppIcon {
                anchors.centerIn: parent
                width: 14
                height: 14
                name: toastRoot.isError ? "error" : toastRoot.isWarning ? "warning" : "info"
                color: toastRoot.toneColor
              }
            }

            ColumnLayout {
              Layout.fillWidth: true
              Layout.alignment: Qt.AlignVCenter
              spacing: 2

              Text {
                Layout.fillWidth: true
                visible: toastRoot.title.length > 0
                text: toastRoot.title
                color: root.theme.text
                font.pixelSize: 12
                font.weight: Font.Medium
                elide: Text.ElideRight
                maximumLineCount: 1
                textFormat: Text.PlainText
              }
              Text {
                Layout.fillWidth: true
                visible: toastRoot.message.length > 0
                text: toastRoot.message
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                textFormat: Text.PlainText
              }
            }

            WindowButton {
              objectName: "toastClose"
              theme: root.theme
              iconName: "close"
              iconSize: 12
              implicitWidth: 24
              implicitHeight: 24
              Layout.alignment: Qt.AlignTop
              onClicked: root.toasts.dismiss(toastRoot.entryId)
            }
          }
        }
      }
    }
  }
}
