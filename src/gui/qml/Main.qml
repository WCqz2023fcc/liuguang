import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Ft.Gui 1.0

Window {
  id: root

  visible: true
  width: startupWidth > 0 ? startupWidth : 1280
  height: startupHeight > 0 ? startupHeight : 800
  minimumWidth: 1080
  minimumHeight: 700
  title: "ft 工具箱"
  color: "transparent"
  flags: Qt.Window | Qt.FramelessWindowHint

  // Initial properties are supplied by main.cpp through QQmlApplicationEngine.
  property string startupAdb: ""
  property string startupFastboot: ""
  property bool startupDemo: false
  property bool startupSmoke: false
  property bool startupHeadless: false
  property int startupWidth: 0
  property int startupHeight: 0

  readonly property bool initialLoadFinished: backend.initialLoadFinished
  property bool smokeDone: false
  property string activeNav: "overview"

  Theme { id: theme }
  AppBackend {
    id: backend
    objectName: "appBackend"
  }
  WindowChrome {
    id: chrome
    window: root
  }

  Component.onCompleted: backend.start(startupAdb, startupFastboot, startupDemo, startupSmoke)

  onClosing: function(close) {
    if (backend.busy && !startupHeadless) {
      close.accepted = false
      closeBlockedDialog.showMessage("操作进行中",
                                     "请等待当前操作完成后再关闭窗口，避免刷写或备份被中断。",
                                     "warning")
    }
  }

  function handleNav(key) {
    if (backend.busy)
      return
    if (key === "overview") {
      activeNav = "overview"
      return
    }
    if (key === "logs") {
      activeNav = "logs"
      logDialog.open()
      return
    }
    if (key === "about") {
      activeNav = "about"
      aboutDialog.open()
      return
    }
    if (["flash", "erase", "backup", "verify", "restore", "getvar", "wait"].indexOf(key) >= 0) {
      activeNav = key
      operationDialog.openFor(key)
    }
  }

  function submitOperation(request) {
    if (request.kind === "flash")
      backend.prepareFlash(request.partition, request.image)
    else if (request.kind === "erase")
      backend.prepareErase(request.partition)
    else if (request.kind === "backup")
      backend.runBackup(request.partition, request.image)
    else if (request.kind === "verify")
      backend.verifyBackup(request.image)
    else if (request.kind === "restore")
      backend.prepareRestore(request.image)
    else if (request.kind === "getvar")
      backend.readGetvar(request.variable)
    else if (request.kind === "wait")
      backend.waitForState(request.waitState, request.timeoutSeconds)
  }

  Connections {
    target: backend

    function onSmokeFinished() {
      root.smokeDone = true
    }
    function onErrorOccurred(payload) {
      errorDialog.showError(payload)
    }
    function onConfirmationRequested(request) {
      riskDialog.request = request
      riskDialog.open()
    }
    function onCompletionMessage(title, message, tone) {
      infoDialog.showMessage(title, message, tone)
    }
  }

  Rectangle {
    id: frame
    anchors.fill: parent
    radius: root.visibility === Window.Maximized ? 0 : 12
    color: theme.backgroundFallback
    clip: true

    Image {
      anchors.fill: parent
      source: "qrc:/assets/background.png"
      fillMode: Image.PreserveAspectCrop
      asynchronous: false
      cache: true
      smooth: true
    }
    Rectangle {
      anchors.fill: parent
      color: theme.scrim
    }

    ColumnLayout {
      anchors.fill: parent
      spacing: 0

      TitleBar {
        id: titleBar
        Layout.fillWidth: true
        Layout.preferredHeight: theme.titleBarHeight
        theme: theme
        backend: backend
        chrome: chrome
        maximized: root.visibility === Window.Maximized
        onMinimizeRequested: root.showMinimized()
        onMaximizeRequested: {
          if (root.visibility === Window.Maximized)
            root.showNormal()
          else
            root.showMaximized()
        }
        onCloseRequested: root.close()
      }

      RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0

        SideBar {
          id: sidebar
          Layout.preferredWidth: theme.sidebarWidth
          Layout.fillHeight: true
          theme: theme
          backend: backend
          activeKey: root.activeNav
          onActionTriggered: function(key) { root.handleNav(key) }
        }

        Item {
          Layout.fillWidth: true
          Layout.fillHeight: true

          Dashboard {
            anchors.fill: parent
            theme: theme
            backend: backend
          }
        }
      }

      StatusBar {
        id: statusBar
        Layout.fillWidth: true
        Layout.preferredHeight: theme.statusBarHeight
        theme: theme
        backend: backend
      }
    }

    // Frameless windows need their own hit areas for edge resizing. The title
    // bar handles moving the window; these thin strips handle each edge/corner.
    MouseArea {
      anchors.left: parent.left
      anchors.top: parent.top
      anchors.bottom: parent.bottom
      width: 5
      z: 150
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeHorCursor
      onPressed: chrome.startSystemResize(Qt.LeftEdge)
    }
    MouseArea {
      anchors.right: parent.right
      anchors.top: parent.top
      anchors.bottom: parent.bottom
      width: 5
      z: 150
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeHorCursor
      onPressed: chrome.startSystemResize(Qt.RightEdge)
    }
    MouseArea {
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.top: parent.top
      height: 5
      z: 150
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeVerCursor
      onPressed: chrome.startSystemResize(Qt.TopEdge)
    }
    MouseArea {
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      height: 5
      z: 150
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeVerCursor
      onPressed: chrome.startSystemResize(Qt.BottomEdge)
    }
    MouseArea {
      anchors.left: parent.left
      anchors.top: parent.top
      width: 8
      height: 8
      z: 151
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeFDiagCursor
      onPressed: chrome.startSystemResize(Qt.LeftEdge | Qt.TopEdge)
    }
    MouseArea {
      anchors.right: parent.right
      anchors.top: parent.top
      width: 8
      height: 8
      z: 151
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeBDiagCursor
      onPressed: chrome.startSystemResize(Qt.RightEdge | Qt.TopEdge)
    }
    MouseArea {
      anchors.left: parent.left
      anchors.bottom: parent.bottom
      width: 8
      height: 8
      z: 151
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeBDiagCursor
      onPressed: chrome.startSystemResize(Qt.LeftEdge | Qt.BottomEdge)
    }
    MouseArea {
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      width: 8
      height: 8
      z: 151
      enabled: root.visibility !== Window.Maximized
      acceptedButtons: Qt.LeftButton
      cursorShape: Qt.SizeFDiagCursor
      onPressed: chrome.startSystemResize(Qt.RightEdge | Qt.BottomEdge)
    }

    // A glassy hairline around the custom window frame.
    Rectangle {
      anchors.fill: parent
      radius: frame.radius
      color: "transparent"
      border.width: 1
      border.color: "#A6FFFFFF"
      visible: root.visibility !== Window.Maximized
      z: 200
    }

    Rectangle {
      id: busyVeil
      anchors.fill: parent
      anchors.topMargin: titleBar.height
      anchors.bottomMargin: statusBar.height
      color: "#1AFFFFFF"
      visible: backend.busy
      z: 80

      MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: function(wheel) { wheel.accepted = true }
      }

      Rectangle {
        id: busyCard
        width: Math.min(390, busyVeil.width - 48)
        height: busyColumn.implicitHeight + 32
        anchors.centerIn: parent
        radius: 12
        color: theme.dialog
        border.width: 1
        border.color: theme.border

        ColumnLayout {
          id: busyColumn
          anchors.left: parent.left
          anchors.right: parent.right
          anchors.top: parent.top
          anchors.topMargin: 16
          spacing: 11

          RowLayout {
            Layout.fillWidth: true
            spacing: 10

            AppIcon {
              id: busySpinner
              name: "refresh"
              color: theme.primary
              Layout.preferredWidth: 18
              Layout.preferredHeight: 18
              Layout.alignment: Qt.AlignVCenter

              RotationAnimator {
                target: busySpinner
                from: 0
                to: 360
                duration: 900
                loops: Animation.Infinite
                running: backend.busy
              }
            }
            Text {
              text: backend.busyText.length > 0 ? backend.busyText : "正在处理…"
              color: theme.text
              font.pixelSize: 13
              font.weight: Font.Medium
              wrapMode: Text.Wrap
              Layout.fillWidth: true
              Layout.alignment: Qt.AlignVCenter
            }
          }

          Rectangle {
            id: busyTrack
            Layout.fillWidth: true
            Layout.preferredHeight: 4
            radius: 2
            color: "#E4ECF7"
            clip: true

            Rectangle {
              id: busyThumb
              width: 86
              height: 4
              radius: 2
              color: theme.primary

              NumberAnimation on x {
                from: -busyThumb.width
                to: busyTrack.width
                duration: 1100
                loops: Animation.Infinite
                running: backend.busy
                easing.type: Easing.InOutQuad
              }
            }
          }

          Text {
            text: "操作在后台线程执行，请稍候"
            color: theme.textMuted
            font.pixelSize: theme.fontTiny
            Layout.fillWidth: true
          }
        }
      }
    }
  }

  OperationDialog {
    id: operationDialog
    theme: theme
    backend: backend
    onSubmitted: function(request) { root.submitOperation(request) }
    onClosed: {
      if (root.activeNav === operationDialog.kind)
        root.activeNav = "overview"
    }
  }

  RiskDialog {
    id: riskDialog
    theme: theme
    backend: backend
  }

  MessageDialog {
    id: infoDialog
    theme: theme
  }

  MessageDialog {
    id: errorDialog
    theme: theme
  }

  MessageDialog {
    id: closeBlockedDialog
    theme: theme
  }

  LogDialog {
    id: logDialog
    theme: theme
    backend: backend
    onClosed: {
      if (root.activeNav === "logs")
        root.activeNav = "overview"
    }
  }

  AboutDialog {
    id: aboutDialog
    theme: theme
    backend: backend
    onClosed: {
      if (root.activeNav === "about")
        root.activeNav = "overview"
    }
  }
}
