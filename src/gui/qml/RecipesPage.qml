import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  readonly property var replay: root.backend.recipeReplay
  readonly property bool hasDetail:
    root.backend.recipeDetail && root.backend.recipeDetail.id !== undefined
    && root.backend.recipeDetail.id.length > 0
  readonly property bool draftVisible:
    root.backend.recipeRecording || root.backend.recipeDraftSteps.length > 0
  readonly property bool replayActive: root.replay && root.replay.active === true
  readonly property bool replayConfirming: root.replay && root.replay.confirming === true
  readonly property bool replayPrepared: root.replay && root.replay.prepared === true
  readonly property bool replayValid: root.replay && root.replay.valid === true
  readonly property bool replayVisible:
    root.replay && (root.replayPrepared || root.replayActive || root.replayConfirming
                    || root.replay.finished === true)
  readonly property var replayWarnings:
    root.replay && root.replay.warnings ? root.replay.warnings : []
  readonly property var replayDevice:
    root.replay && root.replay.device ? root.replay.device : ({})
  property bool draftFormReady: false
  property string pendingBindSha: ""
  property string pendingDeleteShare: ""
  property int pendingReplayFileIndex: -1

  function syncDraftForm() {
    draftNameField.text = "新配方"
    draftNoteField.text = ""
    draftModelField.text = root.backend.recipeDraftDevice.model || ""
    draftCodenameField.text = root.backend.recipeDraftDevice.codename || ""
    draftBuildField.text = root.backend.recipeDraftDevice.build || ""
    root.draftFormReady = true
  }

  function clearDraftForm() {
    draftNameField.text = ""
    draftNoteField.text = ""
    draftModelField.text = ""
    draftCodenameField.text = ""
    draftBuildField.text = ""
    root.draftFormReady = false
  }

  function replayStepTone(status) {
    if (status === "completed")
      return root.theme.success
    if (status === "error")
      return root.theme.error
    if (status === "running")
      return root.theme.warning
    if (status === "ready")
      return root.theme.accent
    if (status === "blocked")
      return root.theme.textMuted
    return root.theme.textMuted
  }

  function replayStepLabel(status) {
    if (status === "completed")
      return "已完成"
    if (status === "error")
      return "失败"
    if (status === "running")
      return "执行中"
    if (status === "ready")
      return "待执行"
    if (status === "blocked")
      return "不可执行"
    return "待处理"
  }

  function replayFileTone(status) {
    if (status === "matched")
      return root.theme.success
    if (status === "mismatch")
      return root.theme.warning
    if (status === "missing" || status === "unreadable")
      return root.theme.error
    return root.theme.textMuted
  }

  function replayFileLabel(status) {
    if (status === "matched")
      return "SHA-256 一致"
    if (status === "mismatch")
      return "SHA-256 不一致（仅提示，可继续回放）"
    if (status === "missing")
      return "文件缺失，请重新选择"
    if (status === "unreadable")
      return "无法读取，请重新选择"
    return "待校验"
  }

  function replayFileDetail(file) {
    if (!file)
      return ""
    if (file.error && String(file.error).length > 0)
      return String(file.error)
    if (file.warning && String(file.warning).length > 0)
      return String(file.warning)
    return root.replayFileLabel(file.status ? String(file.status) : "pending")
  }

  function replayDeviceText() {
    var device = root.replay && root.replay.device ? root.replay.device : null
    if (!device || device.connected !== true)
      return "未检测到匹配设备"
    var parts = []
    if (device.model && String(device.model).length > 0)
      parts.push(String(device.model))
    if (device.codename && String(device.codename).length > 0
        && String(device.codename) !== String(device.model ? device.model : ""))
      parts.push(String(device.codename))
    if (device.serial && String(device.serial).length > 0)
      parts.push(String(device.serial))
    if (device.mode && String(device.mode).length > 0)
      parts.push(String(device.mode))
    if (device.state && String(device.state).length > 0
        && String(device.state) !== String(device.mode ? device.mode : ""))
      parts.push(String(device.state))
    if (device.slot && String(device.slot).length > 0)
      parts.push("槽位 " + String(device.slot))
    return parts.length > 0 ? parts.join(" · ") : "已连接"
  }

  Component.onCompleted: {
    root.backend.refreshRecipes()
    root.backend.clearCloudMessage()
    if (root.backend.recipeRecording || root.backend.recipeDraftSteps.length > 0)
      root.syncDraftForm()
  }

  Connections {
    target: root.backend
    function onRecipeRecordingChanged() {
      if (root.backend.recipeRecording)
        root.syncDraftForm()
    }
  }

  ColumnLayout {
    anchors.fill: parent
    anchors.leftMargin: root.theme.pagePadding
    anchors.rightMargin: root.theme.pagePadding
    anchors.topMargin: 14
    anchors.bottomMargin: 14
    spacing: root.theme.cardSpacing

    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 44
      radius: root.theme.radius
      color: root.theme.headerSurface
      border.width: 1
      border.color: root.theme.border

      RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.topMargin: 6
        anchors.bottomMargin: 6
        spacing: 10

        Rectangle {
          Layout.preferredWidth: 32
          Layout.preferredHeight: 32
          radius: 9
          color: root.theme.primarySoft
          Layout.alignment: Qt.AlignVCenter

          AppIcon {
            anchors.centerIn: parent
            width: 18
            height: 18
            name: "flash"
            color: root.theme.accent
          }
        }
        Text {
          text: "刷机配方"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: "录制、校验、导出与回放；回放开始前确认一次，SHA-256 不一致仅提示"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }
        FtButton {
          theme: root.theme
          text: "导入配方"
          iconName: "upload"
          variant: "ghost"
          enabled: !root.backend.busy && !root.backend.recipeReplay.active
          onClicked: importRecipeDialog.open()
        }
        FtButton {
          theme: root.theme
          text: "云端分享"
          iconName: "upload"
          variant: "outline"
          enabled: !root.backend.busy
          onClicked: cloudShareDialog.open()
        }
        FtButton {
          theme: root.theme
          text: "刷新"
          iconName: "refresh"
          variant: "ghost"
          onClicked: root.backend.refreshRecipes()
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      visible: root.backend.recipeMessage.length > 0
      Layout.preferredHeight: recipeMessageText.implicitHeight + 16
      radius: root.theme.controlRadius
      color: root.backend.recipeMessageError ? root.theme.errorSoft : root.theme.primarySoft
      border.width: 1
      border.color: root.backend.recipeMessageError ? root.theme.error : root.theme.primaryLine

      Text {
        id: recipeMessageText
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        text: root.backend.recipeMessage
        color: root.backend.recipeMessageError ? root.theme.error : root.theme.text
        font.pixelSize: root.theme.fontSmall
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.fillHeight: true
      spacing: root.theme.cardSpacing

      Card {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.preferredWidth: 310
        Layout.fillHeight: true

        ColumnLayout {
          anchors.fill: parent
          anchors.margins: 12
          spacing: 8

          RowLayout {
            Layout.fillWidth: true
            Text {
              text: "配方库"
              color: root.theme.textSecondary
              font.pixelSize: root.theme.fontSmall
              font.weight: Font.Medium
            }
            Item { Layout.fillWidth: true }
            Text {
              text: root.backend.recipes.length + " 个"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
            }
          }

          FtButton {
            theme: root.theme
            Layout.fillWidth: true
            text: root.backend.recipeRecording ? "停止录制" : "开始录制"
            iconName: root.backend.recipeRecording ? "close" : "file"
            variant: root.backend.recipeRecording ? "danger" : "primary"
            enabled: !root.backend.busy
                     && (root.backend.recipeRecording || !root.backend.recipeReplay.active)
            onClicked: {
              if (root.backend.recipeRecording)
                root.backend.stopRecipeRecording()
              else
                root.backend.startRecipeRecording()
            }
          }
          Text {
            Layout.fillWidth: true
            text: root.backend.recipeRecording
                  ? "正在录制：去执行备份、刷入、擦除或重启，成功的动作会自动成为步骤"
                  : "录制会记录成功的备份、刷入、擦除、重启步骤，并保存文件 SHA-256"
            color: root.backend.recipeRecording ? root.theme.warning : root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }

          ListView {
            id: recipeList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: root.backend.recipes
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
              policy: ScrollBar.AsNeeded
              contentItem: Rectangle {
                implicitWidth: 4
                radius: 2
                color: root.theme.textMuted
                opacity: 0.45
              }
            }

            delegate: Rectangle {
              id: recipeRow
              required property var modelData
              readonly property bool selected:
                root.hasDetail && root.backend.recipeDetail.id === modelData.id
              width: recipeList.width
              height: recipeRowColumn.implicitHeight + 18
              radius: 8
              color: selected ? root.theme.primarySoft
                              : (recipeMouse.containsMouse ? root.theme.hover : "transparent")
              border.width: selected ? 1 : 0
              border.color: root.theme.primaryLine

              ColumnLayout {
                id: recipeRowColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 9
                anchors.rightMargin: 9
                spacing: 3

                Text {
                  Layout.fillWidth: true
                  text: recipeRow.modelData.name
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                  elide: Text.ElideRight
                }
                Text {
                  Layout.fillWidth: true
                  text: recipeRow.modelData.stepCount + " 步 · "
                        + (recipeRow.modelData.deviceSummary || "未限制机型")
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  elide: Text.ElideRight
                }
              }
              MouseArea {
                id: recipeMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.backend.loadRecipe(recipeRow.modelData.id)
              }
            }
          }

          Text {
            Layout.fillWidth: true
            visible: root.backend.recipes.length === 0
            text: "还没有配方，可以为当前设备录制动作，也可以导入 JSON 配方"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }
        }
      }

      Card {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.fillHeight: true

        Flickable {
          id: recipeFlick
          anchors.fill: parent
          anchors.leftMargin: 16
          anchors.rightMargin: 16
          anchors.topMargin: 14
          anchors.bottomMargin: 14
          contentWidth: width
          contentHeight: recipeColumn.implicitHeight
          clip: true
          boundsBehavior: Flickable.StopAtBounds
          flickableDirection: Flickable.VerticalFlick

          ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
            contentItem: Rectangle {
              implicitWidth: 5
              radius: 2.5
              color: root.theme.textMuted
              opacity: 0.55
            }
          }

          ColumnLayout {
            id: recipeColumn
            width: recipeFlick.width
            spacing: 12

            ColumnLayout {
              visible: root.draftVisible
              Layout.fillWidth: true
              spacing: 8

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                  text: "配方草稿"
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSection
                  font.weight: Font.DemiBold
                }
                Rectangle {
                  visible: root.backend.recipeRecording
                  radius: 9
                  color: root.theme.warningSoft
                  border.width: 1
                  border.color: root.theme.warning
                  implicitHeight: 20
                  implicitWidth: recordingTag.implicitWidth + 14
                  Text {
                    id: recordingTag
                    anchors.centerIn: parent
                    text: "录制中"
                    color: root.theme.warning
                    font.pixelSize: root.theme.fontTiny
                    font.weight: Font.Medium
                  }
                }
                Item { Layout.fillWidth: true }
                Text {
                  text: root.backend.recipeDraftSteps.length + " 步"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                }
              }

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                FtTextField {
                  id: draftNameField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: "配方名称"
                }
                FtTextField {
                  id: draftNoteField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: "备注（可选）"
                }
              }
              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                FtTextField {
                  id: draftModelField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: "机型匹配 · model"
                }
                FtTextField {
                  id: draftCodenameField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: "codename"
                }
                FtTextField {
                  id: draftBuildField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: "build"
                }
              }
              Text {
                Layout.fillWidth: true
                text: "机型匹配条件留空表示不限制；回放前会与当前设备比对"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }

              Repeater {
                model: root.backend.recipeDraftSteps
                delegate: Rectangle {
                  required property var modelData
                  Layout.fillWidth: true
                  implicitHeight: draftStepColumn.implicitHeight + 16
                  radius: 7
                  color: root.theme.field
                  border.width: 1
                  border.color: root.theme.border

                  ColumnLayout {
                    id: draftStepColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 3
                    Text {
                      Layout.fillWidth: true
                      text: (modelData.index + 1) + ". " + modelData.summary
                      color: root.theme.text
                      font.pixelSize: root.theme.fontSmall
                      font.weight: Font.Medium
                    }
                    Text {
                      Layout.fillWidth: true
                      text: modelData.argumentsText
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      font.family: "monospace"
                      wrapMode: Text.WrapAnywhere
                    }
                  }
                }
              }
              Text {
                Layout.fillWidth: true
                visible: root.backend.recipeDraftSteps.length === 0
                text: root.backend.recipeRecording
                      ? "还没有步骤；去执行一次成功的动作后回来停止录制"
                      : "草稿中还没有步骤"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                FtButton {
                  theme: root.theme
                  text: "保存配方"
                  variant: "primary"
                  iconName: "check"
                  enabled: !root.backend.recipeRecording
                           && root.backend.recipeDraftSteps.length > 0
                  onClicked: {
                    root.backend.saveRecipeDraft(draftNameField.text, draftNoteField.text,
                                                 draftModelField.text, draftCodenameField.text,
                                                 draftBuildField.text)
                    if (root.backend.recipeDraftSteps.length === 0 && !root.backend.recipeRecording)
                      root.clearDraftForm()
                  }
                }
                FtButton {
                  theme: root.theme
                  text: "丢弃草稿"
                  variant: "ghost"
                  enabled: !root.backend.busy
                  onClicked: {
                    root.backend.discardRecipeDraft()
                    root.clearDraftForm()
                  }
                }
              }

              Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: root.theme.divider
              }
            }

            ColumnLayout {
              visible: root.hasDetail
              Layout.fillWidth: true
              spacing: 8

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                ColumnLayout {
                  Layout.fillWidth: true
                  spacing: 2
                  Text {
                    Layout.fillWidth: true
                    text: root.hasDetail ? root.backend.recipeDetail.name : ""
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSection
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                  }
                  Text {
                    Layout.fillWidth: true
                    text: "版本 " + (root.hasDetail ? root.backend.recipeDetail.version : "")
                          + " · " + (root.hasDetail ? root.backend.recipeDetail.deviceSummary : "")
                    color: root.theme.textSecondary
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                  }
                }
                FtButton {
                  theme: root.theme
                  text: "导出配方"
                  iconName: "download"
                  variant: "ghost"
                  enabled: root.hasDetail
                  onClicked: exportRecipeDialog.open()
                }
                FtButton {
                  theme: root.theme
                  text: "校验并预演"
                  iconName: "verify"
                  variant: "outline"
                  enabled: root.hasDetail && !root.backend.busy
                           && !root.backend.recipeReplay.active
                           && root.backend.recipeReplay.confirming !== true
                           && !root.backend.recipeRecording
                  onClicked: root.backend.prepareRecipeReplay(root.backend.recipeDetail.id)
                }
              }

              Text {
                Layout.fillWidth: true
                visible: root.hasDetail && root.backend.recipeDetail.note.length > 0
                text: root.hasDetail ? ("备注：" + root.backend.recipeDetail.note) : ""
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }

              Text {
                Layout.fillWidth: true
                visible: root.hasDetail && root.backend.recipeDetail.files.length > 0
                text: "文件与 SHA-256"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
              }
              Repeater {
                model: root.hasDetail ? root.backend.recipeDetail.files : []
                delegate: Rectangle {
                  required property var modelData
                  Layout.fillWidth: true
                  implicitHeight: fileColumn.implicitHeight + 14
                  radius: 6
                  color: root.theme.field

                  ColumnLayout {
                    id: fileColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 9
                    anchors.rightMargin: 9
                    spacing: 2
                    Text {
                      Layout.fillWidth: true
                      text: modelData.path
                      color: root.theme.text
                      font.pixelSize: root.theme.fontTiny
                      font.family: "monospace"
                      wrapMode: Text.WrapAnywhere
                    }
                    Text {
                      Layout.fillWidth: true
                      text: "SHA-256 " + modelData.sha256
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      font.family: "monospace"
                      wrapMode: Text.WrapAnywhere
                    }
                  }
                }
              }

              Text {
                Layout.fillWidth: true
                visible: root.hasDetail
                text: "步骤"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
              }
              Repeater {
                model: root.hasDetail ? root.backend.recipeDetail.steps : []
                delegate: Rectangle {
                  required property var modelData
                  Layout.fillWidth: true
                  implicitHeight: stepColumn.implicitHeight + 16
                  radius: 7
                  color: root.theme.field
                  border.width: 1
                  border.color: root.theme.border

                  ColumnLayout {
                    id: stepColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 3
                    Text {
                      Layout.fillWidth: true
                      text: (modelData.index + 1) + ". " + modelData.summary
                      color: root.theme.text
                      font.pixelSize: root.theme.fontSmall
                      font.weight: Font.Medium
                    }
                    Text {
                      Layout.fillWidth: true
                      text: modelData.argumentsText
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      font.family: "monospace"
                      wrapMode: Text.WrapAnywhere
                    }
                  }
                }
              }

              ColumnLayout {
                visible: root.replayVisible
                Layout.fillWidth: true
                spacing: 7

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 8
                  Text {
                    text: "回放预演"
                    color: root.theme.text
                    font.pixelSize: root.theme.fontBody
                    font.weight: Font.DemiBold
                  }
                  Rectangle {
                    visible: root.replayActive || root.replayConfirming
                    radius: 9
                    color: root.theme.warningSoft
                    border.width: 1
                    border.color: root.theme.warning
                    implicitHeight: 20
                    implicitWidth: replayTag.implicitWidth + 14
                    Text {
                      id: replayTag
                      anchors.centerIn: parent
                      text: root.replayActive ? "执行中" : "等待确认"
                      color: root.theme.warning
                      font.pixelSize: root.theme.fontTiny
                      font.weight: Font.Medium
                    }
                  }
                  Item { Layout.fillWidth: true }
                  Text {
                    visible: String(root.replay.error ? root.replay.error : "").length > 0
                    Layout.fillWidth: true
                    text: root.replay.error ? String(root.replay.error) : ""
                    color: root.theme.error
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    Layout.maximumWidth: 420
                    horizontalAlignment: Text.AlignRight
                    textFormat: Text.PlainText
                  }
                }

                RowLayout {
                  Layout.fillWidth: true
                  visible: root.replayVisible
                  spacing: 6
                  AppIcon {
                    name: "phone"
                    color: root.theme.accent
                    Layout.preferredWidth: 14
                    Layout.preferredHeight: 14
                    Layout.alignment: Qt.AlignTop
                  }
                  Text {
                    Layout.fillWidth: true
                    text: "目标设备：" + root.replayDeviceText()
                          + (root.replay && root.replay.deviceSummary
                             && String(root.replay.deviceSummary).length > 0
                             ? " · 配方机型：" + String(root.replay.deviceSummary) : "")
                    color: root.theme.textSecondary
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }
                }

                Rectangle {
                  Layout.fillWidth: true
                  visible: root.replayWarnings.length > 0
                  implicitHeight: replayWarningsColumn.implicitHeight + 18
                  radius: 8
                  color: root.theme.warningSoft
                  border.width: 1
                  border.color: root.theme.warning

                  ColumnLayout {
                    id: replayWarningsColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 4

                    Repeater {
                      model: root.replayWarnings
                      RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 6
                        AppIcon {
                          name: "warning"
                          color: root.theme.warning
                          Layout.preferredWidth: 13
                          Layout.preferredHeight: 13
                          Layout.alignment: Qt.AlignTop
                          Layout.topMargin: 1
                        }
                        Text {
                          Layout.fillWidth: true
                          text: String(modelData)
                          color: root.theme.text
                          font.pixelSize: root.theme.fontTiny
                          wrapMode: Text.Wrap
                          textFormat: Text.PlainText
                        }
                      }
                    }
                  }
                }

                Text {
                  Layout.fillWidth: true
                  visible: root.replay && root.replay.files !== undefined
                           && root.replay.files.length > 0
                  text: "文件校验"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }

                Repeater {
                  model: root.replay.files ? root.replay.files : []
                  delegate: Rectangle {
                    id: replayFileRow
                    required property var modelData
                    required property int index
                    readonly property string status:
                      modelData.status ? String(modelData.status) : "pending"
                    readonly property color tone: root.replayFileTone(status)
                    readonly property string displayPath:
                      modelData.path && String(modelData.path).length > 0
                      ? String(modelData.path)
                      : (modelData.recipePath ? String(modelData.recipePath) : "—")
                    readonly property bool overridden:
                      modelData.overridden === true
                      || (modelData.recipePath && modelData.path
                          && String(modelData.recipePath) !== String(modelData.path))
                    readonly property string detail: root.replayFileDetail(modelData)

                    Layout.fillWidth: true
                    implicitHeight: replayFileColumn.implicitHeight + 14
                    radius: 7
                    color: root.theme.field
                    border.width: 1
                    border.color: tone === root.theme.textMuted ? root.theme.border : tone

                    ColumnLayout {
                      id: replayFileColumn
                      anchors.left: parent.left
                      anchors.right: parent.right
                      anchors.verticalCenter: parent.verticalCenter
                      anchors.leftMargin: 9
                      anchors.rightMargin: 9
                      spacing: 3

                      RowLayout {
                        Layout.fillWidth: true
                        spacing: 7
                        Rectangle {
                          Layout.preferredWidth: 7
                          Layout.preferredHeight: 7
                          radius: 3.5
                          color: replayFileRow.tone
                          Layout.alignment: Qt.AlignTop
                          Layout.topMargin: 4
                        }
                        ColumnLayout {
                          Layout.fillWidth: true
                          spacing: 2
                          Text {
                            Layout.fillWidth: true
                            text: replayFileRow.displayPath
                            color: root.theme.text
                            font.pixelSize: root.theme.fontTiny
                            font.family: "monospace"
                            wrapMode: Text.WrapAnywhere
                            textFormat: Text.PlainText
                          }
                          Text {
                            Layout.fillWidth: true
                            visible: replayFileRow.overridden
                            text: "配方记录路径："
                                  + (modelData.recipePath ? String(modelData.recipePath) : "")
                            color: root.theme.textMuted
                            font.pixelSize: root.theme.fontTiny
                            font.family: "monospace"
                            wrapMode: Text.WrapAnywhere
                            textFormat: Text.PlainText
                          }
                        }
                        FtButton {
                          theme: root.theme
                          text: "重新选择"
                          iconName: "folder"
                          iconSize: 13
                          variant: "outline"
                          Layout.preferredHeight: 28
                          Layout.alignment: Qt.AlignTop
                          enabled: root.replayVisible && !root.replayActive
                                   && !root.replayConfirming && !root.backend.busy
                          onClicked: {
                            root.pendingReplayFileIndex = modelData.index !== undefined
                                ? modelData.index : index
                            replayFileDialog.open()
                          }
                        }
                      }
                      Text {
                        Layout.fillWidth: true
                        visible: replayFileRow.detail.length > 0
                        text: replayFileRow.detail
                        color: replayFileRow.tone
                        font.pixelSize: root.theme.fontTiny
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                      }
                      Text {
                        Layout.fillWidth: true
                        visible: replayFileRow.status === "mismatch"
                                 && String(modelData.expectedSha256
                                           ? modelData.expectedSha256 : "").length > 0
                        text: "期望 SHA-256："
                              + (modelData.expectedSha256
                                 ? String(modelData.expectedSha256) : "")
                              + "\n实际 SHA-256："
                              + (modelData.actualSha256
                                 ? String(modelData.actualSha256) : "—")
                        color: root.theme.textMuted
                        font.pixelSize: root.theme.fontTiny
                        font.family: "monospace"
                        wrapMode: Text.WrapAnywhere
                        textFormat: Text.PlainText
                      }
                    }
                  }
                }

                Repeater {
                  model: root.replay.steps ? root.replay.steps : []
                  delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 7
                    Rectangle {
                      Layout.preferredWidth: 7
                      Layout.preferredHeight: 7
                      radius: 3.5
                      color: root.replayStepTone(modelData.status)
                      Layout.alignment: Qt.AlignVCenter
                    }
                    Text {
                      Layout.fillWidth: true
                      text: (modelData.index + 1) + ". " + modelData.summary
                      color: root.theme.textSecondary
                      font.pixelSize: root.theme.fontTiny
                      elide: Text.ElideRight
                      textFormat: Text.PlainText
                    }
                    Text {
                      text: root.replayStepLabel(modelData.status)
                      color: root.replayStepTone(modelData.status)
                      font.pixelSize: root.theme.fontTiny
                    }
                  }
                }

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 8
                  FtButton {
                    theme: root.theme
                    text: root.replayActive ? "执行中"
                          : (root.replayConfirming ? "等待确认" : "开始回放")
                    iconName: "flash"
                    variant: "primary"
                    enabled: root.replayPrepared && root.replayValid
                             && !root.replayActive && !root.replayConfirming
                             && !root.backend.busy && !root.backend.recipeRecording
                    onClicked: root.backend.startRecipeReplay()
                  }
                  FtButton {
                    theme: root.theme
                    text: "取消回放"
                    variant: "ghost"
                    enabled: root.replayActive || root.replayConfirming
                             || root.replayPrepared
                    onClicked: root.backend.cancelRecipeReplay()
                  }
                }
                Text {
                  Layout.fillWidth: true
                  text: "开始回放前只需确认一次：确认框会列出设备、机型、槽位、步骤、文件与风险；高风险配方同样只需单击确认，风险等级与警告会保留。文件 SHA-256 不一致仅以橙色提示，不阻止回放；缺失或无法读取的文件需重新选择。回放中只有设备切换或等待超时会失败，任意步骤失败会立即停止。"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                  lineHeight: 1.25
                }
              }

              Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: root.theme.divider
              }
            }

            Text {
              visible: !root.hasDetail && !root.draftVisible
              Layout.fillWidth: true
              topPadding: 50
              horizontalAlignment: Text.AlignHCenter
              text: "选择左侧配方查看详情，或点击“开始录制”创建新配方\n"
                    + "只有白名单中的备份、刷入、擦除、重启步骤可以写入配方"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontBody
              wrapMode: Text.Wrap
              lineHeight: 1.25
            }
          }
        }
      }
    }
  }

  FileDialog {
    id: importRecipeDialog
    title: "导入刷机配方"
    fileMode: FileDialog.OpenFile
    nameFilters: ["JSON 配方 (*.json)"]
    onAccepted: {
      root.backend.importRecipe(root.backend.localPath(selectedFile.toString()))
    }
  }

  FileDialog {
    id: exportRecipeDialog
    title: "导出刷机配方"
    fileMode: FileDialog.SaveFile
    defaultSuffix: "json"
    nameFilters: ["JSON 配方 (*.json)"]
    onAccepted: {
      if (root.hasDetail)
        root.backend.exportRecipe(root.backend.recipeDetail.id,
                                  root.backend.localPath(selectedFile.toString()))
    }
  }

  // Re-selecting a recipe file only overrides the file for this replay; the
  // recipe JSON on disk is never modified.
  FileDialog {
    id: replayFileDialog
    title: "重新选择配方文件（仅本次回放）"
    fileMode: FileDialog.OpenFile
    nameFilters: ["镜像文件 (*.img *.bin)", "所有文件 (*)"]
    onAccepted: {
      if (root.pendingReplayFileIndex >= 0) {
        root.backend.selectRecipeReplayFile(root.pendingReplayFileIndex,
                                            root.backend.localPath(selectedFile.toString()))
      }
      root.pendingReplayFileIndex = -1
    }
    onRejected: root.pendingReplayFileIndex = -1
  }

  Timer {
    id: cloudCopyTimer
    interval: 2200
    onTriggered: cloudShareDialog.copyNotice = ""
  }

  FileDialog {
    id: bindRecipeFileDialog
    title: "选择与 SHA-256 匹配的本机文件"
    fileMode: FileDialog.OpenFile
    onAccepted: {
      root.backend.cloudBindRecipeFile(root.pendingBindSha,
                                       root.backend.localPath(selectedFile.toString()))
    }
  }

  Popup {
    id: cloudShareDialog
    parent: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(800, parent ? parent.width - 80 : 800)
    height: Math.min(700, parent ? parent.height - 60 : 700)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    padding: 20

    property string copyNotice: ""

    Overlay.modal: Rectangle { color: root.theme.overlay }

    background: Rectangle {
      radius: 12
      color: root.theme.dialog
      border.width: 1
      border.color: root.theme.border
    }

    onOpened: {
      root.pendingDeleteShare = ""
      root.backend.cloudRefreshShares()
    }

    contentItem: ColumnLayout {
      spacing: 10

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          text: "云端分享"
          color: root.theme.text
          font.pixelSize: root.theme.fontSection
          font.weight: Font.DemiBold
        }
        Text {
          Layout.fillWidth: true
          text: "配方分享保留 30 天，单账号最多 100 个；上传与删除需要已绑定 GitHub 的设备令牌"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontTiny
          wrapMode: Text.Wrap
          Layout.alignment: Qt.AlignVCenter
        }
        WindowButton {
          theme: root.theme
          iconName: "close"
          onClicked: cloudShareDialog.close()
        }
      }

      Rectangle {
        Layout.fillWidth: true
        visible: root.backend.cloudMessage.length > 0
        implicitHeight: cloudMessageColumn.implicitHeight + 16
        radius: root.theme.controlRadius
        color: root.backend.cloudMessageError ? root.theme.errorSoft : root.theme.primarySoft
        border.width: 1
        border.color: root.backend.cloudMessageError ? root.theme.error : root.theme.primaryLine

        ColumnLayout {
          id: cloudMessageColumn
          anchors.left: parent.left
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          anchors.leftMargin: 10
          anchors.rightMargin: 10
          spacing: 4

          Text {
            Layout.fillWidth: true
            text: root.backend.cloudMessage
            color: root.backend.cloudMessageError ? root.theme.error : root.theme.text
            font.pixelSize: root.theme.fontSmall
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
          }
          RowLayout {
            visible: root.backend.cloudLastShareCode.length > 0
                     && !root.backend.cloudMessageError
            spacing: 8
            Text {
              text: "分享码 " + root.backend.cloudLastShareCode
              color: root.theme.text
              font.pixelSize: root.theme.fontSmall
              font.family: "monospace"
              textFormat: Text.PlainText
            }
            FtButton {
              theme: root.theme
              text: "复制分享码"
              iconName: "copy"
              variant: "outline"
              onClicked: {
                if (root.backend.ai.copyToClipboard(root.backend.cloudLastShareCode)) {
                  cloudShareDialog.copyNotice = "已复制分享码 "
                                                + root.backend.cloudLastShareCode
                  cloudCopyTimer.restart()
                }
              }
            }
          }
        }
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          Layout.fillWidth: true
          text: root.hasDetail
                ? "当前配方：" + root.backend.recipeDetail.name
                : "请先在左侧选择一个配方再上传分享"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          textFormat: Text.PlainText
        }
        FtButton {
          theme: root.theme
          text: "上传当前配方并生成分享码"
          iconName: "upload"
          variant: "primary"
          enabled: root.hasDetail && !root.backend.cloudBusy
                   && !root.backend.recipeReplay.active
          onClicked: root.backend.cloudUploadRecipe(root.backend.recipeDetail.id)
        }
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          text: "我的分享（" + root.backend.cloudShares.length + "）"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          font.weight: Font.Medium
        }
        Item { Layout.fillWidth: true }
        FtButton {
          theme: root.theme
          text: "刷新"
          iconName: "refresh"
          variant: "ghost"
          enabled: !root.backend.cloudBusy
          onClicked: root.backend.cloudRefreshShares()
        }
      }

      Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 150
        radius: 8
        color: root.theme.field
        border.width: 1
        border.color: root.theme.border
        clip: true

        ListView {
          id: cloudShareList
          anchors.fill: parent
          anchors.margins: 8
          clip: true
          spacing: 6
          model: root.backend.cloudShares
          boundsBehavior: Flickable.StopAtBounds

          ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
            contentItem: Rectangle {
              implicitWidth: 4
              radius: 2
              color: root.theme.textMuted
              opacity: 0.45
            }
          }

          delegate: Rectangle {
            id: cloudShareRow
            required property var modelData
            width: cloudShareList.width
            height: shareRowColumn.implicitHeight + 14
            radius: 7
            color: root.theme.cardStrong
            border.width: 1
            border.color: root.theme.border

            ColumnLayout {
              id: shareRowColumn
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              anchors.leftMargin: 10
              anchors.rightMargin: 10
              spacing: 3

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                  Layout.fillWidth: true
                  text: cloudShareRow.modelData.name
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                  elide: Text.ElideRight
                  textFormat: Text.PlainText
                }
                Text {
                  text: cloudShareRow.modelData.shareCode
                  color: root.theme.accent
                  font.pixelSize: root.theme.fontSmall
                  font.family: "monospace"
                  textFormat: Text.PlainText
                }
              }
              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                  Layout.fillWidth: true
                  text: "创建 " + cloudShareRow.modelData.createdAt
                        + " · 到期 " + cloudShareRow.modelData.expiresAt
                        + " · 读取 " + cloudShareRow.modelData.fetchCount + " 次"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  elide: Text.ElideRight
                  textFormat: Text.PlainText
                }
                FtButton {
                  theme: root.theme
                  text: "复制"
                  iconName: "copy"
                  variant: "ghost"
                  onClicked: {
                    if (root.backend.ai.copyToClipboard(cloudShareRow.modelData.shareCode)) {
                      cloudShareDialog.copyNotice = "已复制分享码 "
                                                    + cloudShareRow.modelData.shareCode
                      cloudCopyTimer.restart()
                    }
                  }
                }
                FtButton {
                  theme: root.theme
                  text: root.pendingDeleteShare === cloudShareRow.modelData.shareCode
                        ? "确认删除" : "删除"
                  variant: root.pendingDeleteShare === cloudShareRow.modelData.shareCode
                           ? "danger" : "ghost"
                  enabled: !root.backend.cloudBusy
                  onClicked: {
                    if (root.pendingDeleteShare === cloudShareRow.modelData.shareCode) {
                      root.pendingDeleteShare = ""
                      root.backend.cloudDeleteRecipe(cloudShareRow.modelData.shareCode)
                    } else {
                      root.pendingDeleteShare = cloudShareRow.modelData.shareCode
                    }
                  }
                }
              }
            }
          }
        }

        Text {
          anchors.centerIn: parent
          visible: root.backend.cloudShares.length === 0
          width: Math.min(parent.width - 40, 460)
          horizontalAlignment: Text.AlignHCenter
          text: "还没有云端分享，选中配方后点击上方“上传当前配方并生成分享码”"
          color: root.theme.textMuted
          font.pixelSize: root.theme.fontTiny
          wrapMode: Text.Wrap
        }
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          text: "按分享码导入"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          font.weight: Font.Medium
        }
        FtTextField {
          id: cloudCodeField
          theme: root.theme
          Layout.fillWidth: true
          placeholderText: "rc_ 开头的分享码"
        }
        FtButton {
          theme: root.theme
          text: "获取配方"
          iconName: "download"
          variant: "outline"
          enabled: cloudCodeField.text.trim().length > 0 && !root.backend.cloudBusy
          onClicked: root.backend.cloudFetchRecipe(cloudCodeField.text)
        }
      }

      Rectangle {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: root.backend.cloudImport.shareCode !== undefined
                 && String(root.backend.cloudImport.shareCode).length > 0
        radius: 8
        color: root.theme.field
        border.width: 1
        border.color: root.theme.border
        clip: true

        ColumnLayout {
          anchors.fill: parent
          anchors.margins: 10
          spacing: 6

          Text {
            Layout.fillWidth: true
            text: "共享配方：" + (root.backend.cloudImport.name || "")
                  + " · " + (root.backend.cloudImport.deviceSummary || "未限制机型")
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
            elide: Text.ElideRight
            textFormat: Text.PlainText
          }
          Text {
            Layout.fillWidth: true
            text: "步骤数 " + (root.backend.cloudImport.steps
                             ? root.backend.cloudImport.steps.length : 0)
                  + "；分享里的文件路径不适用于本机，请按 SHA-256 逐一匹配本机文件后再导入"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }

          ListView {
            id: cloudImportFiles
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: root.backend.cloudImport.files ? root.backend.cloudImport.files : []
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
              policy: ScrollBar.AsNeeded
              contentItem: Rectangle {
                implicitWidth: 4
                radius: 2
                color: root.theme.textMuted
                opacity: 0.45
              }
            }

            delegate: Rectangle {
              id: importFileRow
              required property var modelData
              width: cloudImportFiles.width
              height: importFileColumn.implicitHeight + 12
              radius: 7
              color: root.theme.cardStrong
              border.width: 1
              border.color: importFileRow.modelData.bound ? root.theme.success
                                                          : root.theme.border

              ColumnLayout {
                id: importFileColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 9
                anchors.rightMargin: 9
                spacing: 3

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 8
                  Text {
                    Layout.fillWidth: true
                    text: importFileRow.modelData.basename
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSmall
                    elide: Text.ElideMiddle
                    textFormat: Text.PlainText
                  }
                  FtButton {
                    theme: root.theme
                    text: "选择本机文件"
                    iconName: "file"
                    variant: "ghost"
                    onClicked: {
                      root.pendingBindSha = importFileRow.modelData.sha256
                      bindRecipeFileDialog.open()
                    }
                  }
                }
                Text {
                  Layout.fillWidth: true
                  text: "SHA-256 " + importFileRow.modelData.sha256
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  font.family: "monospace"
                  elide: Text.ElideMiddle
                  textFormat: Text.PlainText
                }
                Text {
                  Layout.fillWidth: true
                  text: importFileRow.modelData.bound
                        ? "已匹配：" + importFileRow.modelData.boundPath
                        : "尚未匹配本机文件"
                  color: importFileRow.modelData.bound ? root.theme.success
                                                       : root.theme.warning
                  font.pixelSize: root.theme.fontTiny
                  elide: Text.ElideMiddle
                  textFormat: Text.PlainText
                }
              }
            }
          }

          RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text {
              Layout.fillWidth: true
              text: root.backend.cloudImport.ready === true
                    ? "所有文件已匹配，可以导入到本机配方库"
                    : "匹配完所有文件后才能导入"
              color: root.backend.cloudImport.ready === true ? root.theme.success
                                                             : root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.Wrap
            }
            FtButton {
              theme: root.theme
              text: "导入到本机配方"
              iconName: "check"
              variant: "primary"
              enabled: root.backend.cloudImport.ready === true && !root.backend.cloudBusy
              onClicked: root.backend.cloudImportRecipe()
            }
          }
        }
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
          visible: cloudShareDialog.copyNotice.length > 0
          Layout.fillWidth: true
          text: cloudShareDialog.copyNotice
          color: root.theme.success
          font.pixelSize: root.theme.fontTiny
          elide: Text.ElideRight
          textFormat: Text.PlainText
        }
        Item { Layout.fillWidth: true }
        FtButton {
          theme: root.theme
          text: "关闭"
          onClicked: cloudShareDialog.close()
        }
      }
    }
  }
}
