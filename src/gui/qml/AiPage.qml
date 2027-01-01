import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  readonly property var ai: root.backend.ai
  readonly property bool blocked: !root.ai.enabled || !root.ai.configured
                                  || !root.ai.runtimeReady
  readonly property string blockReason: {
    if (!root.ai.enabled)
      return "AI 助手已关闭，启用后可以读取当前设备状态并回答问题"
    if (!root.ai.configured)
      return root.ai.apiSource === "official_quota"
          ? "请先在 AI 助手的设置面板中选择官方模型并完成设备注册"
          : "请先在 AI 助手的设置面板中填写 API Key 和模型（Base URL 留空时使用默认地址）"
    if (!root.ai.runtimeReady)
      return root.ai.runtimeMessage
    return ""
  }
  readonly property bool officialGate: root.ai.apiSource === "official_quota"
                                      && root.ai.enabled && root.ai.configured
                                      && root.ai.runtimeReady
                                      && root.ai.officialSendBlocked
  readonly property string deviceLabel: root.backend.hasDevice
      ? root.backend.selectedModel + " · " + root.backend.selectedSerial
        + " · " + root.backend.selectedStateLabel
      : "未选择设备"
  readonly property var visibleSteps: root.ai.taskSteps.length > 4
      ? root.ai.taskSteps.slice(-4) : root.ai.taskSteps

  function scrollToEnd() {
    Qt.callLater(function() {
      chatFlick.contentY = Math.max(0, chatFlick.contentHeight - chatFlick.height)
    })
  }

  function sendCurrent() {
    if (!root.ai.canSend)
      return
    const text = inputField.text.trim()
    if (text.length === 0)
      return
    root.ai.sendMessage(text)
    inputField.text = ""
  }

  function statusLabel(status) {
    if (status === "completed")
      return "已完成"
    if (status === "error")
      return "失败"
    if (status === "running")
      return "进行中"
    if (status === "pending")
      return "待处理"
    return "未知"
  }

  function statusTone(status) {
    if (status === "completed")
      return root.theme.success
    if (status === "error")
      return root.theme.error
    if (status === "running")
      return root.theme.warning
    return root.theme.textMuted
  }

  function toolDetailText(message) {
    var parts = []
    if (message.input && message.input.length > 0 && message.input !== "{}")
      parts.push("参数\n" + message.input)
    if (message.result && message.result.length > 0)
      parts.push("原始输出\n" + message.result)
    if (message.error && message.error.length > 0)
      parts.push("错误\n" + message.error)
    return parts.join("\n\n")
  }

  Component.onCompleted: {
    root.ai.refreshSessions()
    if (root.ai.apiSource === "official_quota" && root.ai.enabled
        && !root.ai.officialBusy)
      root.ai.refreshOfficial()
    root.scrollToEnd()
  }

  Connections {
    target: root.ai
    function onMessagesChanged() { root.scrollToEnd() }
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
            name: "ai"
            color: root.theme.accent
          }
        }
        Text {
          text: "AI 助手"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: root.ai.enabled ? "AI 运行时 · 模型 " + (root.ai.model || "—")
                    + " · 文件权限：" + root.ai.accessLevelLabel
                                : "默认关闭 · 文件权限：" + root.ai.accessLevelLabel
                                  + " · 在设置中启用模型"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }
        FtButton {
          theme: root.theme
          text: "设置"
          iconName: "settings"
          variant: "ghost"
          onClicked: settingsPanel.open()
        }
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.fillHeight: true
      spacing: root.theme.cardSpacing

      // History, new conversation and the configured model list.
      Card {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.preferredWidth: 238
        Layout.fillHeight: true

        ColumnLayout {
          anchors.fill: parent
          anchors.leftMargin: 12
          anchors.rightMargin: 12
          anchors.topMargin: 12
          anchors.bottomMargin: 12
          spacing: 8

          FtButton {
            theme: root.theme
            Layout.fillWidth: true
            text: "新对话"
            iconName: "ai"
            enabled: !root.ai.busy && root.ai.importingAttachments === 0
            onClicked: root.ai.newConversation()
          }

          Text {
            text: "历史会话"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }

          Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 110

            ListView {
              id: historyList
              anchors.fill: parent
              clip: true
              spacing: 4
              model: root.ai.sessions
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
                id: historyRow
                required property var modelData
                width: historyList.width
                height: historyTitle.implicitHeight + historyTime.implicitHeight + 18
                radius: 8
                color: historyRow.modelData.current ? root.theme.primarySoft
                                                    : (historyMouse.containsMouse
                                                       ? root.theme.hover : "transparent")
                border.width: historyRow.modelData.current ? 1 : 0
                border.color: root.theme.primaryLine

                ColumnLayout {
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  anchors.leftMargin: 8
                  anchors.rightMargin: 8
                  spacing: 2

                  Text {
                    id: historyTitle
                    Layout.fillWidth: true
                    text: historyRow.modelData.title
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSmall
                    elide: Text.ElideRight
                    maximumLineCount: 1
                  }
                  Text {
                    id: historyTime
                    Layout.fillWidth: true
                    text: historyRow.modelData.updatedAt
                          + " · " + historyRow.modelData.messageCount + " 条"
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                  }
                }
                MouseArea {
                  id: historyMouse
                  anchors.fill: parent
                  hoverEnabled: true
                  enabled: !root.ai.busy && root.ai.importingAttachments === 0
                  cursorShape: Qt.PointingHandCursor
                  onClicked: root.ai.openSession(historyRow.modelData.id)
                }
              }
            }

            Text {
              anchors.centerIn: parent
              visible: root.ai.sessions.length === 0
              text: "还没有历史会话"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontSmall
            }
          }

          Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: root.theme.divider
          }

          Text {
            text: "已添加模型"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }

          ColumnLayout {
            Layout.fillWidth: true
            spacing: 4

            Repeater {
              model: root.ai.models

              Rectangle {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredHeight: 42
                radius: 8
                color: root.theme.field
                border.width: 1
                border.color: root.theme.border

                ColumnLayout {
                  anchors.fill: parent
                  anchors.leftMargin: 8
                  anchors.rightMargin: 8
                  anchors.topMargin: 5
                  anchors.bottomMargin: 5
                  spacing: 1
                  Text {
                    Layout.fillWidth: true
                    text: modelData.name
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSmall
                    elide: Text.ElideRight
                  }
                  Text {
                    Layout.fillWidth: true
                    text: modelData.active ? "当前使用" : "已保存"
                    color: modelData.active ? root.theme.success : root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                  }
                }
              }
            }

            Text {
              visible: root.ai.models.length === 0
              Layout.fillWidth: true
              text: "未添加模型"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontSmall
            }
          }

          Text {
            Layout.fillWidth: true
            text: "提示词：" + root.ai.promptPluginStatus
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }

          Text {
            visible: root.ai.apiSource === "official_quota"
                     && root.ai.officialAccountBound
                     && root.ai.officialAccountSummary.length > 0
            Layout.fillWidth: true
            text: root.ai.officialAccountSummary
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }

          Text {
            visible: root.ai.apiSource === "official_quota"
                       && root.ai.officialAccountBound
                       && root.ai.officialQuotaSummary.length > 0
            Layout.fillWidth: true
            text: root.ai.officialQuotaSummary
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }
        }
      }

      // Chat, steps and composer.
      Card {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.fillWidth: true
        Layout.fillHeight: true

        ColumnLayout {
          anchors.fill: parent
          anchors.leftMargin: 16
          anchors.rightMargin: 16
          anchors.topMargin: 12
          anchors.bottomMargin: 14
          spacing: 8

          RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            spacing: 8

            Rectangle {
              Layout.preferredWidth: 7
              Layout.preferredHeight: 7
              radius: 3.5
              color: root.backend.hasDevice ? root.theme.success : root.theme.textMuted
              Layout.alignment: Qt.AlignVCenter
            }
            Text {
              text: "当前设备：" + root.deviceLabel
              color: root.theme.textSecondary
              font.pixelSize: root.theme.fontSmall
              elide: Text.ElideRight
              Layout.fillWidth: true
            }
            Text {
              visible: root.ai.busy
              text: "正在回答…"
              color: root.theme.warning
              font.pixelSize: root.theme.fontSmall
            }
            FtButton {
              theme: root.theme
              visible: root.ai.busy
              text: "停止"
              variant: "ghost"
              onClicked: root.ai.cancel()
            }
          }

          Rectangle {
            visible: root.ai.taskSteps.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: taskColumn.implicitHeight + 20
            radius: 8
            color: root.theme.field
            border.width: 1
            border.color: root.theme.border

            ColumnLayout {
              id: taskColumn
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.top: parent.top
              anchors.leftMargin: 10
              anchors.rightMargin: 10
              anchors.topMargin: 9
              spacing: 4

              Text {
                Layout.fillWidth: true
                text: "当前任务步骤 · " + root.ai.taskSteps.length
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontTiny
                font.weight: Font.Medium
              }

              Repeater {
                model: root.visibleSteps

                RowLayout {
                  required property var modelData
                  Layout.fillWidth: true
                  spacing: 7

                  Rectangle {
                    Layout.preferredWidth: 6
                    Layout.preferredHeight: 6
                    radius: 3
                    color: root.statusTone(modelData.status)
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 4
                  }
                  Text {
                    Layout.fillWidth: true
                    text: modelData.title
                    color: root.theme.text
                    font.pixelSize: root.theme.fontSmall
                    elide: Text.ElideRight
                  }
                  Text {
                    text: modelData.detail ? modelData.detail : root.statusLabel(modelData.status)
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    elide: Text.ElideRight
                    Layout.maximumWidth: 240
                  }
                  Text {
                    text: root.statusLabel(modelData.status)
                    color: root.statusTone(modelData.status)
                    font.pixelSize: root.theme.fontTiny
                  }
                }
              }
            }
          }

          Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 180
            clip: true

            Flickable {
              id: chatFlick
              anchors.fill: parent
              contentWidth: width
              contentHeight: chatColumn.implicitHeight
              clip: true
              boundsBehavior: Flickable.StopAtBounds

              ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
                contentItem: Rectangle {
                  implicitWidth: 5
                  radius: 2.5
                  color: root.theme.textMuted
                  opacity: 0.55
                }
              }

              Column {
                id: chatColumn
                width: chatFlick.width
                spacing: 8

                Text {
                  visible: root.ai.messages.length === 0 && !root.blocked
                  width: chatColumn.width
                  topPadding: 60
                  horizontalAlignment: Text.AlignHCenter
                  text: "可以询问当前设备的序列号、机型、连接模式与槽位\n"
                        + "也可以解析刷机包、查看最近日志，或发起需要确认的备份/刷入/擦除/重启\n"
                        + "把文件或目录拖入窗口，或点击“选择文件”添加附件"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontBody
                  lineHeight: 1.25
                  wrapMode: Text.Wrap
                }

                Repeater {
                  model: root.ai.messages

                  Item {
                    id: delegateItem
                    required property var modelData
                    property var msg: modelData
                    property bool expanded: false
                    readonly property bool hasToolDetail:
                        msg.role === "tool" &&
                        ((msg.input && msg.input.length > 0 && msg.input !== "{}")
                         || (msg.result && msg.result.length > 0)
                         || (msg.error && msg.error.length > 0))
                    width: chatColumn.width
                    height: msg.role === "user" ? userBubble.height
                            : msg.role === "assistant" ? assistantBubble.height
                            : toolBubble.height

                    Rectangle {
                      id: userBubble
                      visible: delegateItem.msg.role === "user"
                      anchors.right: parent.right
                      width: Math.min(delegateItem.width * 0.78, 720)
                      height: userText.implicitHeight + 22
                      radius: 10
                      color: root.theme.primarySoft
                      border.width: 1
                      border.color: root.theme.primaryLine

                      Text {
                        id: userText
                        anchors.centerIn: parent
                        width: parent.width - 28
                        text: delegateItem.msg.text
                        color: root.theme.text
                        font.pixelSize: root.theme.fontBody
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                      }
                    }

                    Rectangle {
                      id: assistantBubble
                      visible: delegateItem.msg.role === "assistant"
                      anchors.left: parent.left
                      width: Math.min(delegateItem.width * 0.86, 760)
                      height: assistantMarkdown.implicitHeight + 22
                      radius: 10
                      color: root.theme.cardStrong
                      border.width: 1
                      border.color: root.theme.border

                      MarkdownView {
                        id: assistantMarkdown
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        anchors.topMargin: 11
                        theme: root.theme
                        ai: root.ai
                        markdownText: delegateItem.msg.text
                      }
                    }

                    Rectangle {
                      id: toolBubble
                      visible: delegateItem.msg.role === "tool"
                      anchors.left: parent.left
                      width: Math.min(delegateItem.width * 0.9, 780)
                      height: toolLayout.implicitHeight + 20
                      radius: 8
                      color: root.theme.field
                      border.width: 1
                      border.color: root.theme.border

                      ColumnLayout {
                        id: toolLayout
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        anchors.topMargin: 10
                        spacing: 5

                        RowLayout {
                          Layout.fillWidth: true
                          spacing: 7

                          Rectangle {
                            Layout.preferredWidth: 7
                            Layout.preferredHeight: 7
                            radius: 3.5
                            color: delegateItem.msg.failed ? root.theme.error
                                   : (delegateItem.msg.running ? root.theme.warning
                                                               : root.theme.success)
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 5
                          }
                          Text {
                            text: delegateItem.msg.summary
                                  ? delegateItem.msg.summary
                                  : (delegateItem.msg.running ? "正在执行…"
                                                              : "工具调用已完成")
                            color: delegateItem.msg.failed ? root.theme.error
                                                           : root.theme.text
                            font.pixelSize: root.theme.fontSmall
                            font.weight: Font.Medium
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                          }
                          Text {
                            visible: delegateItem.hasToolDetail
                            text: delegateItem.expanded ? "收起" : "详情"
                            color: root.theme.accent
                            font.pixelSize: root.theme.fontTiny
                            Layout.alignment: Qt.AlignTop
                            MouseArea {
                              anchors.fill: parent
                              anchors.margins: -4
                              cursorShape: Qt.PointingHandCursor
                              onClicked: delegateItem.expanded = !delegateItem.expanded
                            }
                          }
                        }

                        Rectangle {
                          visible: delegateItem.expanded && delegateItem.hasToolDetail
                          Layout.fillWidth: true
                          Layout.preferredHeight: 190
                          radius: 6
                          color: root.theme.cardStrong
                          border.width: 1
                          border.color: root.theme.border
                          clip: true

                          ScrollView {
                            id: toolDetailScroll
                            anchors.fill: parent
                            anchors.margins: 8
                            clip: true

                            TextArea {
                              width: toolDetailScroll.availableWidth
                              text: root.toolDetailText(delegateItem.msg)
                              readOnly: true
                              selectByMouse: true
                              color: root.theme.textSecondary
                              selectionColor: root.theme.primary
                              selectedTextColor: root.theme.textOnPrimary
                              font.family: "monospace"
                              font.pixelSize: 11
                              wrapMode: TextEdit.WrapAnywhere
                              textFormat: TextEdit.PlainText
                              background: null
                              leftPadding: 2
                              rightPadding: 2
                              topPadding: 0
                              bottomPadding: 0
                            }
                          }
                        }
                      }
                    }
                  }
                }
              }
            }

            Rectangle {
              anchors.fill: parent
              visible: root.blocked
              radius: root.theme.radius
              color: root.theme.cardStrong
              border.width: 1
              border.color: root.theme.border

              ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 70, 460)
                spacing: 12

                AppIcon {
                  name: "ai"
                  color: root.theme.accent
                  Layout.preferredWidth: 34
                  Layout.preferredHeight: 34
                  Layout.alignment: Qt.AlignHCenter
                }
                Text {
                  Layout.fillWidth: true
                  text: "AI 助手尚未就绪"
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSection
                  font.weight: Font.DemiBold
                  horizontalAlignment: Text.AlignHCenter
                }
                Text {
                  Layout.fillWidth: true
                  text: root.blockReason
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.Wrap
                  horizontalAlignment: Text.AlignHCenter
                }
                FtButton {
                  Layout.alignment: Qt.AlignHCenter
                  theme: root.theme
                  text: "打开设置"
                  onClicked: settingsPanel.open("api")
                }
              }
            }
          }

          Flow {
            Layout.fillWidth: true
            visible: root.ai.attachments.length > 0
            spacing: 6

            Repeater {
              model: root.ai.attachments

              Rectangle {
                required property var modelData
                height: 26
                width: attachmentRow.implicitWidth + 20
                radius: 13
                color: root.theme.field
                border.width: 1
                border.color: root.theme.border

                RowLayout {
                  id: attachmentRow
                  anchors.centerIn: parent
                  spacing: 6
                  AppIcon {
                    name: modelData.directory ? "folder" : "file"
                    color: root.theme.accent
                    Layout.preferredWidth: 13
                    Layout.preferredHeight: 13
                  }
                  Text {
                    text: modelData.name
                    color: root.theme.text
                    font.pixelSize: root.theme.fontTiny
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 220
                  }
                  AppIcon {
                    name: "close"
                    color: root.theme.textMuted
                    Layout.preferredWidth: 11
                    Layout.preferredHeight: 11
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: root.ai.removeAttachment(modelData.path)
                    }
                  }
                }
              }
            }
          }

          Text {
            Layout.fillWidth: true
            visible: root.ai.importingAttachments > 0
            text: "正在导入 " + root.ai.importingAttachments
                  + " 个附件到 AI 工作区，完成后才能发送…"
            color: root.theme.warning
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }

          Rectangle {
            Layout.fillWidth: true
            visible: root.ai.errorMessage.length > 0
            Layout.preferredHeight: errorText.implicitHeight + 16
            radius: root.theme.controlRadius
            color: root.theme.errorSoft
            border.width: 1
            border.color: root.theme.error

            Text {
              id: errorText
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              anchors.leftMargin: 10
              anchors.rightMargin: 10
              text: root.ai.errorMessage
              color: root.theme.text
              font.pixelSize: root.theme.fontSmall
              wrapMode: Text.Wrap
              textFormat: Text.PlainText
            }
          }

          Rectangle {
            Layout.fillWidth: true
            visible: root.officialGate
            Layout.preferredHeight: loginPromptRow.implicitHeight + 16
            radius: root.theme.controlRadius
            color: root.theme.warningSoft
            border.width: 1
            border.color: root.theme.warning

            RowLayout {
              id: loginPromptRow
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              anchors.leftMargin: 10
              anchors.rightMargin: 10
              spacing: 8

              Text {
                Layout.fillWidth: true
                text: root.ai.officialSendBlockReason.length > 0
                      ? root.ai.officialSendBlockReason
                      : root.ai.officialLoginPrompt
                color: root.theme.text
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
              }
              FtButton {
                theme: root.theme
                text: "打开账号设置"
                variant: "outline"
                onClicked: settingsPanel.open("account")
              }
            }
          }

          RowLayout {
            Layout.fillWidth: true
            spacing: 8

            FtButton {
              theme: root.theme
              text: "选择文件"
              iconName: "file"
              variant: "outline"
              enabled: !root.ai.busy && root.ai.importingAttachments === 0
              onClicked: attachFileDialog.open()
            }
            Text {
              Layout.fillWidth: true
              text: "从本机选择任意文件，完整路径可直接传给流光工具；不会复制文件"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.Wrap
            }
          }

          RowLayout {
            Layout.fillWidth: true
            spacing: 8

            FtTextField {
              id: inputField
              theme: root.theme
              Layout.fillWidth: true
              Layout.preferredHeight: 38
              placeholderText: root.blocked ? "AI 助手不可用"
                               : (root.officialGate ? "每日使用需先登录 GitHub"
                               : (root.ai.importingAttachments > 0
                                  ? "正在导入附件…"
                                  : "输入需求，Enter 发送；可拖入或选择文件"))
              enabled: root.ai.canSend
              onAccepted: root.sendCurrent()
            }
            FtButton {
              theme: root.theme
              text: "发送"
              iconName: "send"
              enabled: root.ai.canSend && inputField.text.trim().length > 0
              onClicked: root.sendCurrent()
            }
          }
        }
      }
    }
  }

  DropArea {
    id: dropArea
    anchors.fill: parent
    onDropped: function(drop) {
      for (var index = 0; index < drop.urls.length; ++index)
        root.ai.attachFile(drop.urls[index].toString())
      drop.accept()
    }
  }

  FileDialog {
    id: attachFileDialog
    title: "选择文件"
    fileMode: FileDialog.OpenFile
    onAccepted: {
      root.ai.attachFileReference(root.backend.localPath(selectedFile.toString()))
    }
  }

  Rectangle {
    anchors.fill: parent
    visible: dropArea.containsDrag
    z: 300
    radius: root.theme.radius
    color: Qt.rgba(root.theme.primary.r, root.theme.primary.g, root.theme.primary.b, 0.12)
    border.width: 2
    border.color: root.theme.accent

    ColumnLayout {
      anchors.centerIn: parent
      spacing: 8
      AppIcon {
        name: "upload"
        color: root.theme.accent
        Layout.preferredWidth: 34
        Layout.preferredHeight: 34
        Layout.alignment: Qt.AlignHCenter
      }
      Text {
        text: "松开以导入附件"
        color: root.theme.text
        font.pixelSize: root.theme.fontSection
        font.weight: Font.DemiBold
      }
      Text {
        text: "外部文件会导入 AI 工作区；只有你拖入的附件才允许 AI 读取"
        color: root.theme.textSecondary
        font.pixelSize: root.theme.fontSmall
      }
    }
  }

  AiSettingsPanel {
    id: settingsPanel
    anchors.fill: parent
    visible: false
    z: 520
    theme: root.theme
    backend: root.backend
    backdropItem: root.backdropItem
  }
}
