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
  title: "流光 Liuguang"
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
  property bool smokeNavigationChecked: false
  property string activeNav: "overview"
  property bool diagnosticsOfferVisible: false
  property string diagnosticsTrigger: ""
  property string diagnosticsTool: ""
  property string diagnosticsCommand: ""
  property string diagnosticsError: ""
  property string diagnosticsSummary: ""
  readonly property Item backdropItem: backdrop
  readonly property var uiTheme: theme
  readonly property var uiBackend: backend
  readonly property bool recipeReplayActive:
    backend.recipeReplay && backend.recipeReplay.active === true
  readonly property bool recipeReplayConfirming:
    backend.recipeReplay && backend.recipeReplay.confirming === true

  Theme { id: theme }
  AppBackend {
    id: backend
    objectName: "appBackend"
  }
  WindowChrome {
    id: chrome
    window: root
  }

  readonly property bool windowVisible: visibility !== Window.Hidden
                                        && visibility !== Window.Minimized

  onActiveChanged: backend.setWindowActivity(active, root.windowVisible)
  onVisibilityChanged: backend.setWindowActivity(active, root.windowVisible)

  Component.onCompleted: {
    backend.start(startupAdb, startupFastboot, startupDemo, startupSmoke)
    backend.setWindowActivity(active, root.windowVisible)
  }

  onClosing: function(close) {
    if ((backend.busy || backend.ai.busy || root.recipeReplayActive
         || root.recipeReplayConfirming)
        && !startupHeadless) {
      close.accepted = false
      if (backend.ai.busy) {
        closeBlockedDialog.showMessage("AI 助手正在回答",
                                       "请等待当前回答完成，或先在 AI 助手页面停止后再关闭窗口",
                                       "warning")
      } else if (root.recipeReplayConfirming) {
        closeBlockedDialog.showMessage("等待确认配方回放",
                                       "请先在确认框中确认或取消配方回放后再关闭窗口",
                                       "warning")
      } else if (root.recipeReplayActive) {
        closeBlockedDialog.showMessage("配方回放进行中",
                                       "请先在刷机配方页面完成或取消配方回放后再关闭窗口",
                                       "warning")
      } else {
        closeBlockedDialog.showMessage("操作进行中",
                                       "请等待当前操作完成后再关闭窗口，避免刷写或备份被中断",
                                       "warning")
      }
    }
  }

  function handleNav(key) {
    if (["overview", "flash", "erase", "backup", "verify", "restore", "getvar", "wait",
         "logs", "about", "ai", "device-archive", "recipes"].indexOf(key) >= 0) {
      activeNav = key
    }
  }

  function offerDiagnostics(trigger, tool, command, error, summary) {
    root.diagnosticsTrigger = trigger
    root.diagnosticsTool = tool
    root.diagnosticsCommand = command
    root.diagnosticsError = error
    root.diagnosticsSummary = summary && summary.length > 0
        ? summary : "操作失败，是否生成脱敏后的本地诊断包？"
    root.diagnosticsOfferVisible = true
  }

  function acceptDiagnosticsOffer() {
    root.diagnosticsOfferVisible = false
    backend.generateDiagnostics(root.diagnosticsTrigger, root.diagnosticsTool,
                                root.diagnosticsCommand, root.diagnosticsError)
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

    // Do not unload the operation page while its button signal is still on
    // the call stack. Move back to the dashboard after the event loop turn.
    Qt.callLater(function() { root.activeNav = "overview" })
  }

  Component {
    id: dashboardComponent
    Dashboard {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Component {
    id: operationPageComponent
    OperationPage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
      kind: root.activeNav
      onSubmitted: function(request) { root.submitOperation(request) }
      onCancelRequested: Qt.callLater(function() { root.activeNav = "overview" })
    }
  }

  Component {
    id: logPageComponent
    LogPage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Component {
    id: aboutPageComponent
    AboutPage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Component {
    id: aiPageComponent
    AiPage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Component {
    id: deviceArchivePageComponent
    DeviceArchivePage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Component {
    id: recipesPageComponent
    RecipesPage {
      theme: root.uiTheme
      backend: root.uiBackend
      backdropItem: root.backdropItem
    }
  }

  Connections {
    target: backend

    function onSmokeFinished() {
      root.smokeDone = true
    }
    function onErrorOccurred(payload) {
      errorDialog.showError(payload)
    }
    function onCompletionMessage(title, message, tone) {
      infoDialog.showMessage(title, message, tone)
    }
    function onDiagnosticsGenerated(path, message) {
      diagnosticsDialog.showDiagnostics("诊断包已生成", message)
    }
    function onRecipeConfirmationRequested(request) {
      recipeRiskDialog.request = request
      recipeRiskDialog.open()
    }
    function onRecipeConfirmationDismissed() {
      recipeRiskDialog.close()
    }
    function onDiagnosticsSuggested(trigger, tool, command, error, summary) {
      root.offerDiagnostics(trigger, tool, command, error, summary)
    }
  }

  Connections {
    target: backend.ai

    function onActionConfirmationRequested(request) {
      aiRiskDialog.request = request
      aiRiskDialog.open()
    }
    function onActionConfirmationDismissed() {
      aiRiskDialog.close()
    }
    function onDiagnosticsSuggested(tool, command, error, summary) {
      root.offerDiagnostics("ai_tool_failure", tool, command, error, summary)
    }
  }

  Connections {
    target: backend.notifications

    function onStateChanged() {
      if (root.startupSmoke) {
        console.log("Smoke: capsule " + backend.notifications.state + " "
                    + backend.notifications.title)
      }
    }
  }

  Timer {
    id: smokeNavigationProbe
    interval: 30
    repeat: true
    running: root.startupSmoke && !root.smokeNavigationChecked
    onTriggered: {
      if (!backend.busy)
        return
      root.handleNav("logs")
      if (root.activeNav === "logs") {
        console.log("Smoke: navigation while busy accepted")
        root.smokeNavigationChecked = true
        root.handleNav("overview")
      }
    }
  }

  Rectangle {
    id: frame
    anchors.fill: parent
    radius: root.visibility === Window.Maximized ? 0 : 12
    color: theme.backgroundFallback
    clip: true

    Item {
      id: backdrop
      anchors.fill: parent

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
          backdropItem: root.backdropItem
          activeKey: root.activeNav
          onActionTriggered: function(key) { root.handleNav(key) }
        }

        Item {
          Layout.fillWidth: true
          Layout.fillHeight: true

          Loader {
            id: mainLoader
            anchors.fill: parent
            sourceComponent: {
              if (root.activeNav === "overview")
                return dashboardComponent
              if (root.activeNav === "logs")
                return logPageComponent
              if (root.activeNav === "about")
                return aboutPageComponent
              if (root.activeNav === "ai")
                return aiPageComponent
              if (root.activeNav === "device-archive")
                return deviceArchivePageComponent
              if (root.activeNav === "recipes")
                return recipesPageComponent
              return operationPageComponent
            }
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
      border.color: theme.border
      visible: root.visibility !== Window.Maximized
      z: 200
    }

    TaskCapsule {
      id: taskCapsule
      objectName: "taskCapsule"
      anchors.horizontalCenter: parent.horizontalCenter
      theme: theme
      notifications: backend.notifications
      backdropItem: root.backdropItem
      topOffset: titleBar.height + 10
      onOpenLogsRequested: root.activeNav = "logs"
    }

    Rectangle {
      id: diagnosticsOffer
      visible: root.diagnosticsOfferVisible
      z: 85
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      anchors.rightMargin: 24
      anchors.bottomMargin: statusBar.height + 18
      width: Math.min(450, parent.width - 48)
      height: offerColumn.implicitHeight + 24
      radius: 12
      color: theme.dialog
      border.width: 1
      border.color: theme.warning

      ColumnLayout {
        id: offerColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 12
        spacing: 10

        RowLayout {
          Layout.fillWidth: true
          spacing: 9
          AppIcon {
            name: "warning"
            color: theme.warning
            Layout.preferredWidth: 17
            Layout.preferredHeight: 17
            Layout.alignment: Qt.AlignTop
          }
          Text {
            Layout.fillWidth: true
            text: root.diagnosticsSummary
            color: theme.text
            font.pixelSize: theme.fontSmall
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            textFormat: Text.PlainText
          }
        }
        RowLayout {
          Layout.fillWidth: true
          spacing: 8
          Item { Layout.fillWidth: true }
          FtButton {
            theme: theme
            text: "忽略"
            variant: "ghost"
            onClicked: root.diagnosticsOfferVisible = false
          }
          FtButton {
            theme: theme
            text: "生成诊断包"
            iconName: "info"
            variant: "outline"
            onClicked: root.acceptDiagnosticsOffer()
          }
        }
      }
    }

    // Non-modal warnings (SHA-256 mismatch, flash SHA drift) stack above the
    // status bar without covering the page. Modal Popup overlays still sit on
    // top of the window, so the toast host never steals focus from dialogs.
    ToastHost {
      id: toastHost
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      anchors.rightMargin: 18
      anchors.bottomMargin: statusBar.height + 14
      z: 140
      theme: theme
      toasts: backend.toasts
    }
  }

  AiRiskDialog {
    id: aiRiskDialog
    theme: theme
    ai: backend.ai
  }

  RecipeRiskDialog {
    id: recipeRiskDialog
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
    id: diagnosticsDialog
    theme: theme
    onSecondaryClicked: backend.ai.copyToClipboard(backend.lastDiagnosticsPath)
  }

  MessageDialog {
    id: closeBlockedDialog
    theme: theme
  }

}
