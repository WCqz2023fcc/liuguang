import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null
  property string localMessage: ""
  property bool localError: false
  property string activeCategory: "account"

  readonly property var ai: root.backend.ai
  readonly property bool officialSource: root.ai.apiSource === "official_quota"
  readonly property bool fullAccess: root.ai.accessLevel === "full"
  property string pendingAccessLevel: "full"

  readonly property var categories: [
    { key: "account", label: "账号与额度", icon: "shield" },
    { key: "api", label: "API 来源与模型", icon: "ai" },
    { key: "access", label: "权限等级", icon: "settings" },
    { key: "prompt", label: "提示词插件", icon: "file" },
    { key: "plugins", label: "插件", icon: "layers" },
    { key: "usage", label: "用量", icon: "clock" },
    { key: "runtime", label: "运行时状态", icon: "memory" }
  ]
  readonly property string categoryTitle: {
    if (root.activeCategory === "account") return "账号与额度"
    if (root.activeCategory === "api") return "API 来源与模型"
    if (root.activeCategory === "access") return "权限等级"
    if (root.activeCategory === "prompt") return "提示词插件"
    if (root.activeCategory === "plugins") return "DSH 插件"
    if (root.activeCategory === "usage") return "用量"
    return "运行时状态"
  }
  readonly property string categorySubtitle: {
    if (root.activeCategory === "account") return "GitHub 登录/解绑、设备注册与额度"
    if (root.activeCategory === "api") return "官方限额 API 或自定义 BYOK、模型与启用开关"
    if (root.activeCategory === "access") return "AI 可访问的文件与命令范围"
    if (root.activeCategory === "prompt") return "流光刷机助手提示词注入"
    if (root.activeCategory === "plugins") return "内嵌 profile 中已安装的 DSH 插件"
    if (root.activeCategory === "usage") return "官方额度与用量概览"
    return "流光自己的 AI 运行时与数据目录"
  }
  readonly property string guideText: {
    if (!root.ai.configured)
      return "首次使用：先在“API 来源与模型”选择 API 来源并填写模型（BYOK 还需 API Key），保存后再启用。"
    if (!root.ai.enabled)
      return "配置已完成：在“API 来源与模型”打开“启用 AI 助手”并保存设置后即可发送。"
    if (!root.ai.runtimeReady)
      return "未找到 AI 运行时：" + root.ai.runtimeMessage
    if (root.officialSource && root.ai.enabled && !root.ai.officialAccountBound)
      return "官方来源每日使用需先登录 GitHub：打开“账号与额度”完成绑定。"
    return ""
  }
  readonly property string guideCategory: {
    if (!root.ai.configured || !root.ai.enabled) return "api"
    if (!root.ai.runtimeReady) return "runtime"
    return "account"
  }
  readonly property string guideActionLabel: {
    if (!root.ai.configured) return "去配置"
    if (!root.ai.enabled) return "去开启"
    if (!root.ai.runtimeReady) return "查看运行时"
    return "去登录"
  }

  function loadFromBackend() {
    urlField.text = root.ai.baseUrl
    modelField.text = root.ai.model
    keyField.text = ""
    enableSwitch.on = root.ai.enabled
    urlField.invalid = false
    keyField.invalid = false
    modelField.invalid = false
    root.syncFetchedModels()
  }

  function syncFetchedModels() {
    if (root.officialSource) {
      if (root.ai.fetchedModels.length > 0) {
        const current = modelField.text.trim()
        if (current.length === 0 || root.ai.fetchedModels.indexOf(current) < 0)
          modelField.text = root.ai.fetchedModels[0]
        modelCombo.currentIndex = root.ai.fetchedModels.indexOf(modelField.text)
      } else {
        modelCombo.currentIndex = -1
      }
      return
    }
    if (root.ai.fetchedModels.length === 1) {
      modelField.text = root.ai.fetchedModels[0]
      modelCombo.currentIndex = modelCombo.count > 0 ? 0 : -1
    } else if (root.ai.fetchedModels.length > 1) {
      const index = root.ai.fetchedModels.indexOf(modelField.text)
      modelCombo.currentIndex = index >= 0 ? index : -1
    } else {
      modelCombo.currentIndex = -1
    }
  }

  function fetchModelsFromForm() {
    if (root.ai.fetchingModels)
      return
    if (!root.officialSource && keyField.text.trim().length === 0 && !root.ai.hasApiKey)
      return
    root.localMessage = ""
    root.localError = false
    root.ai.fetchModels(root.officialSource ? "" : urlField.text.trim(),
                        root.officialSource ? "" : keyField.text.trim())
  }

  function requestAccessLevel(level) {
    if (root.ai.busy || root.ai.importingAttachments > 0)
      return
    if (level === root.ai.accessLevel)
      return
    root.localMessage = ""
    root.localError = false
    if (level === "full") {
      root.pendingAccessLevel = level
      accessConfirmPopup.open()
      return
    }
    root.ai.setAccessLevel(level)
    if (root.ai.errorMessage.length === 0) {
      root.localMessage = "文件访问权限已切换为：" + root.ai.accessLevelLabel
                          + "，AI 会话已重载"
      root.localError = false
    }
  }

  function confirmAccessLevel() {
    const level = root.pendingAccessLevel
    accessConfirmPopup.close()
    root.ai.setAccessLevel(level)
    if (root.ai.errorMessage.length === 0) {
      root.localMessage = "文件访问权限已切换为：" + root.ai.accessLevelLabel
                          + "，AI 会话已重载"
      root.localError = false
    }
  }

  function save() {
    root.localMessage = ""
    root.localError = false
    urlField.invalid = false
    keyField.invalid = false
    modelField.invalid = false
    if (!root.officialSource) {
      const url = urlField.text.trim()
      if (url.length > 0 && !/^https?:\/\/\S+$/i.test(url)) {
        root.localError = true
        root.localMessage = "Base URL 必须以 http:// 或 https:// 开头，且不能包含空白字符"
        urlField.invalid = true
        return
      }
      if (keyField.text.trim().length === 0 && !root.ai.hasApiKey) {
        root.localError = true
        root.localMessage = "保存前请填写 API Key"
        keyField.invalid = true
        return
      }
    }
    if (modelField.text.trim().length === 0) {
      root.localError = true
      root.localMessage = "保存前请填写模型名称，或点击“获取模型”选择"
      modelField.invalid = true
      return
    }
    root.ai.saveSettings(root.officialSource ? "" : urlField.text.trim(),
                         root.officialSource ? "" : keyField.text.trim(),
                         modelField.text.trim(), enableSwitch.on)
    if (root.ai.errorMessage.length === 0) {
      root.localMessage = "设置已保存"
      root.localError = false
      keyField.text = ""
    }
  }

  function selectCategory(key) {
    root.activeCategory = key
    root.localMessage = ""
    root.localError = false
    if (settingsFlick)
      settingsFlick.contentY = 0
    if (key === "plugins")
      root.ai.refreshPlugins()
    if (key === "account" && root.officialSource && !root.ai.officialBusy)
      root.ai.refreshOfficial()
  }

  function open(category) {
    if (category && category.length > 0)
      root.activeCategory = category
    else if (!root.ai.configured || !root.ai.enabled)
      root.activeCategory = "api"
    else
      root.activeCategory = "account"
    root.loadFromBackend()
    root.localMessage = ""
    root.localError = false
    if (settingsFlick)
      settingsFlick.contentY = 0
    root.visible = true
    if (root.officialSource && !root.ai.officialBusy)
      root.ai.refreshOfficial()
    if (root.activeCategory === "plugins")
      root.ai.refreshPlugins()
  }

  function close() {
    root.visible = false
  }

  Component.onCompleted: {
    root.loadFromBackend()
  }

  Connections {
    target: root.ai
    function onFetchedModelsChanged() { root.syncFetchedModels() }
  }

  Rectangle {
    anchors.fill: parent
    color: root.theme.overlay
  }
  MouseArea {
    anchors.fill: parent
    acceptedButtons: Qt.AllButtons
    hoverEnabled: true
    onWheel: function(wheel) { wheel.accepted = true }
  }

  Card {
    id: settingsCard
    theme: root.theme
    backdropItem: root.backdropItem
    anchors.fill: parent
    anchors.leftMargin: root.theme.pagePadding
    anchors.rightMargin: root.theme.pagePadding
    anchors.topMargin: 14
    anchors.bottomMargin: 14

    RowLayout {
      anchors.fill: parent
      spacing: 0

      Rectangle {
        Layout.preferredWidth: 198
        Layout.fillHeight: true
        color: root.theme.headerSurface
        radius: root.theme.radius

        ColumnLayout {
          anchors.fill: parent
          anchors.leftMargin: 10
          anchors.rightMargin: 10
          anchors.topMargin: 12
          anchors.bottomMargin: 10
          spacing: 4

          RowLayout {
            spacing: 8
            Rectangle {
              Layout.preferredWidth: 30
              Layout.preferredHeight: 30
              radius: 8
              color: root.theme.primarySoft
              AppIcon {
                anchors.centerIn: parent
                width: 17
                height: 17
                name: "settings"
                color: root.theme.accent
              }
            }
            ColumnLayout {
              spacing: 0
              Layout.fillWidth: true
              Text {
                text: "AI 设置"
                color: root.theme.text
                font.pixelSize: root.theme.fontSection
                font.weight: Font.DemiBold
              }
              Text {
                text: "流光 AI 助手"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                elide: Text.ElideRight
                Layout.fillWidth: true
              }
            }
          }

          Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 8
            Layout.bottomMargin: 4
            Layout.preferredHeight: 1
            color: root.theme.divider
          }

          Repeater {
            model: root.categories
            NavItem {
              required property var modelData
              Layout.fillWidth: true
              theme: root.theme
              label: modelData.label
              iconName: modelData.icon
              actionKey: modelData.key
              active: root.activeCategory === modelData.key
              onClicked: function(key) { root.selectCategory(key) }
            }
          }

          Item { Layout.fillHeight: true }

          Text {
            Layout.fillWidth: true
            text: "插件管理失败不会影响 AI 助手启动"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.Wrap
          }
        }
      }

      Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        Layout.leftMargin: 1
        Layout.rightMargin: 1
        color: root.theme.divider
      }

      ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Layout.topMargin: 14
        Layout.bottomMargin: 14
        spacing: 10

        RowLayout {
          Layout.fillWidth: true
          spacing: 10
          ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Text {
              text: root.categoryTitle
              color: root.theme.text
              font.pixelSize: root.theme.fontTitle
              font.weight: Font.DemiBold
            }
            Text {
              Layout.fillWidth: true
              text: root.categorySubtitle
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontSmall
              elide: Text.ElideRight
            }
          }
          FtButton {
            theme: root.theme
            text: "返回助手"
            iconName: "close"
            variant: "ghost"
            onClicked: root.close()
          }
        }

        Rectangle {
          Layout.fillWidth: true
          visible: root.guideText.length > 0
          Layout.preferredHeight: guideRow.implicitHeight + 18
          radius: root.theme.controlRadius
          color: root.theme.primarySoft
          border.width: 1
          border.color: root.theme.primaryLine

          RowLayout {
            id: guideRow
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 8
            AppIcon {
              name: "info"
              color: root.theme.accent
              Layout.preferredWidth: 15
              Layout.preferredHeight: 15
              Layout.alignment: Qt.AlignTop
            }
            Text {
              Layout.fillWidth: true
              text: root.guideText
              color: root.theme.text
              font.pixelSize: root.theme.fontSmall
              wrapMode: Text.Wrap
              textFormat: Text.PlainText
            }
            FtButton {
              theme: root.theme
              text: root.guideActionLabel
              variant: "outline"
              onClicked: root.selectCategory(root.guideCategory)
            }
          }
        }

        Rectangle {
          Layout.fillWidth: true
          visible: root.ai.errorMessage.length > 0 || root.localMessage.length > 0
          Layout.preferredHeight: formMessage.implicitHeight + 16
          radius: root.theme.controlRadius
          color: root.ai.errorMessage.length > 0 || root.localError
                 ? root.theme.errorSoft : root.theme.successSoft
          border.width: 1
          border.color: root.ai.errorMessage.length > 0 || root.localError
                        ? root.theme.error : root.theme.success

          Text {
            id: formMessage
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            text: root.ai.errorMessage.length > 0 ? root.ai.errorMessage
                                                   : root.localMessage
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
          }
        }

        Flickable {
          id: settingsFlick
          Layout.fillWidth: true
          Layout.fillHeight: true
          contentWidth: width
          contentHeight: settingsColumn.implicitHeight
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
            id: settingsColumn
            width: settingsFlick.width
            spacing: 12

            ColumnLayout {
              visible: root.activeCategory === "account"
              Layout.fillWidth: true
              spacing: 12

              Text {
                Layout.fillWidth: true
                text: root.officialSource
                      ? "官方设备注册、每日额度与 GitHub 账号绑定。"
                      : "当前使用自定义 BYOK，不经过流光账号系统。"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }

              Rectangle {
                visible: root.officialSource
                Layout.fillWidth: true
                Layout.preferredHeight: officialPanel.implicitHeight + 24
                radius: root.theme.controlRadius
                color: root.theme.field
                border.width: 1
                border.color: root.theme.border

                ColumnLayout {
                  id: officialPanel
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.top: parent.top
                  anchors.leftMargin: 12
                  anchors.rightMargin: 12
                  anchors.topMargin: 12
                  spacing: 6

                  RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                      text: "官方设备与额度"
                      color: root.theme.text
                      font.pixelSize: root.theme.fontSmall
                      font.weight: Font.Medium
                    }
                    Item { Layout.fillWidth: true }
                    FtButton {
                      theme: root.theme
                      text: root.ai.officialBusy ? "同步中…" : "刷新"
                      variant: "outline"
                      iconName: "refresh"
                      enabled: !root.ai.officialBusy
                      onClicked: root.ai.refreshOfficial()
                    }
                  }

                  Text {
                    Layout.fillWidth: true
                    text: "服务地址：" + root.ai.officialBaseUrl
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.WrapAnywhere
                  }

                  Text {
                    Layout.fillWidth: true
                    text: root.ai.officialTokenInvalid
                          ? "官方设备令牌已失效，请重新注册设备"
                          : (root.ai.officialRegistered
                             ? "官方设备已注册"
                               + (root.ai.officialDeviceId.length > 0
                                  ? "：" + root.ai.officialDeviceId : "")
                             : "官方设备尚未注册")
                    color: root.ai.officialTokenInvalid ? root.theme.error
                                                        : root.theme.textSecondary
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.WrapAnywhere
                  }

                  Text {
                    visible: root.ai.officialAccountBound
                             && root.ai.officialQuotaSummary.length > 0
                    Layout.fillWidth: true
                    text: root.ai.officialQuotaSummary
                    color: root.theme.text
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                  }

                  Text {
                    visible: root.ai.officialAccountSummary.length > 0
                    Layout.fillWidth: true
                    text: root.ai.officialAccountSummary
                    color: root.theme.textSecondary
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                  }

                  Text {
                    visible: root.ai.officialRegistered
                             && !root.ai.officialTokenInvalid
                             && root.ai.officialAccountSummary.length > 0
                             && !root.ai.officialAccountBound
                    Layout.fillWidth: true
                    text: root.ai.officialLoginPrompt
                    color: root.theme.warning
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }

                  Text {
                    visible: root.ai.officialRegistrationError.length > 0
                    Layout.fillWidth: true
                    text: root.ai.officialRegistrationError
                    color: root.theme.error
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }

                  Text {
                    visible: root.ai.officialMeError.length > 0
                    Layout.fillWidth: true
                    text: root.ai.officialMeError
                    color: root.theme.error
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }

                  RowLayout {
                    visible: root.ai.officialTokenInvalid || !root.ai.officialRegistered
                    spacing: 8
                    FtButton {
                      theme: root.theme
                      text: "重新注册设备"
                      variant: "outline"
                      enabled: !root.ai.officialBusy
                      onClicked: root.ai.reregisterOfficialDevice()
                    }
                  }

                  Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: root.theme.divider
                  }

                  RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                      Layout.fillWidth: true
                      spacing: 1
                      Text {
                        text: "GitHub 账号"
                        color: root.theme.text
                        font.pixelSize: root.theme.fontSmall
                        font.weight: Font.Medium
                      }
                      Text {
                        Layout.fillWidth: true
                        text: "每日使用需先登录；绑定后使用账号额度，额度在账号下的设备间共享"
                        color: root.theme.textMuted
                        font.pixelSize: root.theme.fontTiny
                        wrapMode: Text.Wrap
                      }
                    }
                  }

                  RowLayout {
                    visible: root.ai.githubLoginActive
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                      Layout.fillWidth: true
                      spacing: 3
                      Text {
                        text: "GitHub 验证码"
                        color: root.theme.textSecondary
                        font.pixelSize: root.theme.fontTiny
                      }
                      Text {
                        text: root.ai.githubUserCode
                        color: root.theme.text
                        font.pixelSize: 22
                        font.weight: Font.DemiBold
                        font.family: "monospace"
                      }
                      Text {
                        Layout.fillWidth: true
                        text: root.ai.githubVerificationUri
                        color: root.theme.textMuted
                        font.pixelSize: root.theme.fontTiny
                        wrapMode: Text.WrapAnywhere
                      }
                    }
                  }

                  RowLayout {
                    visible: root.ai.githubLoginActive
                    Layout.fillWidth: true
                    spacing: 8
                    FtButton {
                      theme: root.theme
                      text: "复制验证码"
                      variant: "outline"
                      onClicked: root.ai.copyToClipboard(root.ai.githubUserCode)
                    }
                    FtButton {
                      theme: root.theme
                      text: "打开验证页"
                      variant: "outline"
                      iconName: "code"
                      onClicked: root.ai.openExternalLink(root.ai.githubVerificationUri)
                    }
                    FtButton {
                      theme: root.theme
                      text: "取消登录"
                      variant: "ghost"
                      onClicked: root.ai.cancelGithubLogin()
                    }
                  }

                  Text {
                    visible: root.ai.githubLoginActive && root.ai.githubStatus.length > 0
                    Layout.fillWidth: true
                    text: root.ai.githubStatus
                    color: root.theme.warning
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                  }

                  Text {
                    visible: root.ai.githubError.length > 0
                    Layout.fillWidth: true
                    text: root.ai.githubError
                    color: root.theme.error
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }

                  RowLayout {
                    visible: !root.ai.githubLoginActive
                    spacing: 8
                    FtButton {
                      theme: root.theme
                      visible: root.ai.officialAccountBound
                      text: root.ai.githubBusy ? "处理中…" : "解绑 GitHub"
                      variant: "outline"
                      enabled: !root.ai.githubBusy
                      onClicked: root.ai.unbindGithub()
                    }
                    FtButton {
                      theme: root.theme
                      visible: !root.ai.officialAccountBound
                      text: root.ai.githubBusy ? "处理中…" : "绑定 GitHub 账号"
                      variant: "outline"
                      enabled: !root.ai.githubBusy
                      onClicked: root.ai.startGithubLogin()
                    }
                  }
                }
              }

              Text {
                visible: !root.officialSource
                Layout.fillWidth: true
                text: "切换到官方来源后，可在这里查看设备注册状态、每日额度并绑定/解绑 GitHub 账号。"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
              FtButton {
                visible: !root.officialSource
                theme: root.theme
                text: "去选择 API 来源"
                variant: "outline"
                onClicked: root.selectCategory("api")
              }
            }

            ColumnLayout {
              visible: root.activeCategory === "api"
              Layout.fillWidth: true
              spacing: 12

            ColumnLayout {
              Layout.fillWidth: true
              spacing: 6

              Text {
                text: "模型来源"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
              }

              RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Rectangle {
                  id: officialSourceCard
                  readonly property bool selected: root.officialSource
                  Layout.fillWidth: true
                  Layout.preferredHeight: 72
                  radius: root.theme.controlRadius
                  color: selected ? root.theme.primarySoft : root.theme.field
                  border.width: 1
                  border.color: selected ? root.theme.accent : root.theme.fieldBorder

                  ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    spacing: 3

                    RowLayout {
                      Layout.fillWidth: true
                      spacing: 6
                      Text {
                        text: "流光限额 API（官方）"
                        color: root.theme.text
                        font.pixelSize: root.theme.fontSmall
                        font.weight: Font.Medium
                      }
                      Rectangle {
                        implicitWidth: officialTag.implicitWidth + 10
                        implicitHeight: 17
                        radius: 8.5
                        color: root.theme.successSoft
                        Text {
                          id: officialTag
                          anchors.centerIn: parent
                          text: "默认"
                          color: root.theme.success
                          font.pixelSize: root.theme.fontTiny
                        }
                      }
                    }
                    Text {
                      Layout.fillWidth: true
                      text: "由官方限额服务提供模型；每日使用需先登录 GitHub，登录后显示账号额度"
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      wrapMode: Text.Wrap
                    }
                  }
                  MouseArea {
                    anchors.fill: parent
                    enabled: !root.ai.busy
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                      root.localMessage = ""
                      root.localError = false
                      root.ai.setApiSource("official_quota")
                    }
                  }
                }

                Rectangle {
                  id: byokSourceCard
                  readonly property bool selected: root.ai.apiSource === "byok"
                  Layout.fillWidth: true
                  Layout.preferredHeight: 72
                  radius: root.theme.controlRadius
                  color: selected ? root.theme.primarySoft : root.theme.field
                  border.width: 1
                  border.color: selected ? root.theme.accent : root.theme.fieldBorder

                  ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    spacing: 3

                    RowLayout {
                      Layout.fillWidth: true
                      spacing: 6
                      Text {
                        text: "自定义 BYOK"
                        color: root.theme.text
                        font.pixelSize: root.theme.fontSmall
                        font.weight: Font.Medium
                      }
                      Rectangle {
                        implicitWidth: byokTag.implicitWidth + 10
                        implicitHeight: 17
                        radius: 8.5
                        color: root.theme.primarySoft
                        Text {
                          id: byokTag
                          anchors.centerIn: parent
                          text: "自定义"
                          color: root.theme.accent
                          font.pixelSize: root.theme.fontTiny
                        }
                      }
                    }
                    Text {
                      Layout.fillWidth: true
                      text: "使用你填写的 Base URL、API Key 和模型"
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      wrapMode: Text.Wrap
                    }
                  }
                  MouseArea {
                    anchors.fill: parent
                    enabled: !root.ai.busy
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                      root.localMessage = ""
                      root.localError = false
                      root.ai.setApiSource("byok")
                    }
                  }
                }
              }

              Text {
                Layout.fillWidth: true
                text: "官方来源会注册本机设备并把令牌保存在本机 AI 数据目录；"
                      + "每日使用需先登录 GitHub（设置 → 账号与额度 → GitHub 登录；没有 GitHub 请联系作者开号）；"
                      + "使用官方来源时，“AI 提示词插件”强制开启并灰掉不可关闭"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
            }

            RowLayout {
              Layout.fillWidth: true
              spacing: 14

              ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                  text: "启用 AI 助手"
                  color: root.theme.text
                  font.pixelSize: root.theme.fontBody
                  font.weight: Font.Medium
                }
                Text {
                  Layout.fillWidth: true
                  text: "默认关闭，启用后才会在本机数据目录启动 AI 运行时并请求你配置的模型"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                }
              }

              Rectangle {
                id: enableSwitch
                property bool on: false
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: 44
                Layout.preferredHeight: 24
                radius: 12
                color: on ? root.theme.primary : root.theme.field
                border.width: 1
                border.color: on ? root.theme.primary : root.theme.fieldBorder

                Rectangle {
                  width: 18
                  height: 18
                  radius: 9
                  anchors.verticalCenter: parent.verticalCenter
                  x: enableSwitch.on ? 22 : 3
                  color: "#FFFFFF"
                  Behavior on x {
                    NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
                  }
                }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: enableSwitch.on = !enableSwitch.on
                }
              }
            }

            ColumnLayout {
              visible: !root.officialSource
              Layout.fillWidth: true
              spacing: 5
              Text {
                text: "Base URL"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
              }
              FtTextField {
                id: urlField
                theme: root.theme
                Layout.fillWidth: true
                placeholderText: root.ai.defaultBaseUrl
                onEditingFinished: root.fetchModelsFromForm()
              }
              Text {
                Layout.fillWidth: true
                text: "OpenAI 兼容接口，留空默认 " + root.ai.defaultBaseUrl
                      + "；不要包含 /chat/completions，修改后会尝试重新获取模型列表"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
            }

            ColumnLayout {
              visible: !root.officialSource
              Layout.fillWidth: true
              spacing: 5
              Text {
                text: "API Key"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
              }
              FtTextField {
                id: keyField
                theme: root.theme
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: root.ai.hasApiKey ? "已保存，留空保持不变" : "输入 API Key"
                onEditingFinished: root.fetchModelsFromForm()
              }
              Text {
                Layout.fillWidth: true
                text: root.ai.hasApiKey ? "本机已保存 API Key，不会显示原文，也不会写入设置文件或日志"
                                        : "API Key 只保存在本机 AI 数据目录的独立文件中"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
            }

            ColumnLayout {
              Layout.fillWidth: true
              spacing: 5
              Text {
                text: "模型"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
              }

              FtComboBox {
                id: modelCombo
                visible: root.ai.fetchedModels.length > 1
                theme: root.theme
                Layout.fillWidth: true
                model: root.ai.fetchedModels
                placeholderText: "选择一个模型"
                onActivated: function(index) {
                  if (index >= 0)
                    modelField.text = root.ai.fetchedModels[index]
                }
              }

              RowLayout {
                Layout.fillWidth: true
                spacing: 8

                FtTextField {
                  id: modelField
                  theme: root.theme
                  Layout.fillWidth: true
                  placeholderText: root.officialSource ? root.ai.officialDefaultModel
                                                       : "deepseek-chat"
                }
                FtButton {
                  theme: root.theme
                  text: root.ai.fetchingModels ? "获取中…"
                        : (root.officialSource ? "获取官方模型" : "获取模型")
                  variant: "outline"
                  iconName: "refresh"
                  enabled: !root.ai.fetchingModels
                  onClicked: root.fetchModelsFromForm()
                }
              }

              Text {
                Layout.fillWidth: true
                text: root.ai.modelFetchMessage.length > 0
                      ? root.ai.modelFetchMessage
                      : (root.officialSource
                         ? "模型列表来自官方 /v1/models（deepseek-flash、deepseek-v4-pro）；"
                           + "多个模型可从上方下拉选择，获取失败时仍可手填"
                         : "填写 API Key 后会请求 {base}/models；单个模型自动选中，"
                           + "多个模型可从上方下拉选择，获取失败时仍可手填")
                color: root.ai.modelFetchFailed ? root.theme.error
                                                : root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
              }
            }

            RowLayout {
              Layout.fillWidth: true
              spacing: 8
              FtButton {
                theme: root.theme
                text: "保存设置"
                variant: "primary"
                enabled: !root.ai.busy
                onClicked: root.save()
              }
              FtButton {
                theme: root.theme
                text: "检查运行时"
                variant: "ghost"
                iconName: "refresh"
                onClicked: {
                  root.ai.refreshRuntime()
                  root.localMessage = "已重新检查 AI 运行时"
                }
              }
            }
            }

            ColumnLayout {
              visible: root.activeCategory === "access"
              Layout.fillWidth: true
              spacing: 12

            Rectangle {
              Layout.fillWidth: true
              visible: root.fullAccess
              Layout.preferredHeight: fullAccessWarning.implicitHeight + 20
              radius: root.theme.controlRadius
              color: root.theme.errorSoft
              border.width: 1
              border.color: root.theme.error

              RowLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 8
                AppIcon {
                  name: "warning"
                  color: root.theme.error
                  Layout.preferredWidth: 16
                  Layout.preferredHeight: 16
                  Layout.alignment: Qt.AlignTop
                }
                Text {
                  id: fullAccessWarning
                  Layout.fillWidth: true
                  text: "完全权限已开启：AI 可读写任意本地文件并执行命令，风险由你承担"
                        + "流光工具的写操作仍需确认（普通写操作一键确认，高风险同样单击确认并保留风险说明），"
                        + "请只在信任当前模型和任务时使用"
                  color: root.theme.error
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                  wrapMode: Text.Wrap
                }
              }
            }

            ColumnLayout {
              Layout.fillWidth: true
              spacing: 7

              RowLayout {
                Layout.fillWidth: true
                Text {
                  text: "AI 文件访问权限"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Item { Layout.fillWidth: true }
                Text {
                  text: "当前：" + root.ai.accessLevelLabel
                  color: root.fullAccess ? root.theme.error : root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  font.weight: root.fullAccess ? Font.DemiBold : Font.Normal
                }
              }

              RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Repeater {
                  model: [
                    {
                      level: "standard",
                      title: "标准（默认）",
                      description: "只用流光工具；文件限 AI 工作区和你选择/拖入的附件；不启用 shell 与文件工具"
                    },
                    {
                      level: "extended",
                      title: "扩展",
                      description: "流光工具可读取任意本地文件（刷机包、镜像、日志）；仍不启用 shell 与文件工具"
                    },
                    {
                      level: "full",
                      title: "完全权限",
                      description: "读写任意文件并执行命令；启用 AI 运行时的文件/shell 工具，sandbox 为 danger-full-access；切换权限需二次确认"
                    }
                  ]

                  Rectangle {
                    required property var modelData
                    readonly property bool selected: root.ai.accessLevel === modelData.level
                    readonly property bool destructive: modelData.level === "full"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 126
                    radius: root.theme.controlRadius
                    color: selected
                           ? (destructive ? root.theme.errorSoft : root.theme.primarySoft)
                           : root.theme.field
                    border.width: 1
                    border.color: selected
                                  ? (destructive ? root.theme.error : root.theme.accent)
                                  : root.theme.fieldBorder
                    opacity: root.ai.busy || root.ai.importingAttachments > 0 ? 0.55 : 1.0

                    ColumnLayout {
                      anchors.fill: parent
                      anchors.leftMargin: 10
                      anchors.rightMargin: 10
                      anchors.topMargin: 9
                      anchors.bottomMargin: 9
                      spacing: 5

                      RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text {
                          text: modelData.title
                          color: modelData.level === "full" && selected
                                 ? root.theme.error : root.theme.text
                          font.pixelSize: root.theme.fontSmall
                          font.weight: Font.DemiBold
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                          visible: selected
                          text: "当前"
                          color: selected && destructive ? root.theme.error
                                                         : root.theme.accent
                          font.pixelSize: root.theme.fontTiny
                        }
                      }
                      Text {
                        Layout.fillWidth: true
                        text: modelData.description
                        color: root.theme.textMuted
                        font.pixelSize: root.theme.fontTiny
                        lineHeight: 1.25
                        wrapMode: Text.Wrap
                      }
                    }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: root.requestAccessLevel(modelData.level)
                    }
                  }
                }
              }

              Text {
                Layout.fillWidth: true
                text: root.ai.accessLevel === "standard"
                      ? "标准：AI 只能使用流光工具，文件限你选择/拖入的附件；流光工具的写操作仍需确认（普通一键确认，高风险同样单击确认并保留风险说明）"
                      : (root.ai.accessLevel === "extended"
                         ? "扩展：AI 可用流光工具读取任意本地文件，但不能执行命令；写操作仍需确认（普通一键确认，高风险同样单击确认并保留风险说明）"
                         : "完全权限：AI 可读写任意文件并执行命令；任何等级下流光工具的写操作仍需确认，普通写操作一键确认，高风险同样单击确认并保留风险说明")
                color: root.fullAccess ? root.theme.error : root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
                lineHeight: 1.25
              }
            }

            Text {
              Layout.fillWidth: true
              text: root.ai.accessLevel === "full"
                    ? "完全权限下 AI 还可使用本地文件与命令工具；流光工具桥的 7 个工具与每次写操作的"
                      + "确认弹窗仍然保留（普通写操作一键确认，高风险同样单击确认并保留风险说明），不能绕过"
                    : (root.ai.accessLevel === "extended"
                       ? "AI 只能使用流光工具桥上的 7 个工具，可读取任意本地文件但不能执行命令；"
                         + "写操作都要经过确认弹窗：普通写操作一键确认，高风险同样单击确认并保留风险说明"
                       : "AI 只能使用流光工具桥上的 7 个工具：设备状态、刷机包解析、最近日志，"
                         + "以及备份、刷入、擦除、重启；写操作都需经过流光确认弹窗：普通写操作一键确认，"
                         + "高风险同样单击确认并保留风险说明；AI 不能启动 shell 或任意命令")
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.Wrap
              lineHeight: 1.3
            }
            }

            ColumnLayout {
              visible: root.activeCategory === "prompt"
              Layout.fillWidth: true
              spacing: 12

            RowLayout {
              Layout.fillWidth: true
              spacing: 14

              ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                  text: "AI 提示词插件"
                  color: root.theme.text
                  font.pixelSize: root.theme.fontBody
                  font.weight: Font.Medium
                }
                Text {
                  Layout.fillWidth: true
                  text: "默认开启，切换会写入 profile 的 cordis.patch.yml 的 enabled；"
                        + "关闭或插件缺失时回退内置提示词，启用时只保留一份角色提示词"
                        + "使用流光限额 API（官方）时此开关强制开启，不能关闭"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                }
                Text {
                  Layout.fillWidth: true
                  text: root.ai.promptPluginStatus
                  color: root.ai.promptPluginActive ? root.theme.success : root.theme.warning
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                }
              }

              Rectangle {
                id: promptSwitch
                readonly property bool on: root.ai.promptPluginEnabled
                readonly property bool locked: root.ai.promptPluginForced
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: 44
                Layout.preferredHeight: 24
                radius: 12
                opacity: root.ai.busy || locked ? 0.5 : 1.0
                color: on ? root.theme.primary : root.theme.field
                border.width: 1
                border.color: on ? root.theme.primary : root.theme.fieldBorder

                Rectangle {
                  width: 18
                  height: 18
                  radius: 9
                  anchors.verticalCenter: parent.verticalCenter
                  x: promptSwitch.on ? 22 : 3
                  color: "#FFFFFF"
                  Behavior on x {
                    NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
                  }
                }
                MouseArea {
                  anchors.fill: parent
                  enabled: !root.ai.busy && !promptSwitch.locked
                  cursorShape: promptSwitch.locked ? Qt.ArrowCursor
                                                   : Qt.PointingHandCursor
                  onClicked: {
                    root.localMessage = ""
                    root.localError = false
                    root.ai.setPromptPluginEnabled(!root.ai.promptPluginEnabled)
                    if (root.ai.errorMessage.length === 0)
                      root.localMessage = root.ai.promptPluginEnabled
                        ? "AI 提示词插件已开启"
                        : "AI 提示词插件已关闭，使用内置提示词"
                  }
                }
              }
            }

              Text {
                Layout.fillWidth: true
                text: "所有已安装的 DSH 插件（包括本提示词插件与本地导入插件）可在“插件”分类查看、启用或禁用。"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
              FtButton {
                theme: root.theme
                text: "打开插件管理"
                variant: "outline"
                iconName: "layers"
                onClicked: root.selectCategory("plugins")
              }
            }

            ColumnLayout {
              visible: root.activeCategory === "plugins"
              Layout.fillWidth: true
              spacing: 10

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                  text: "已安装插件"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Item { Layout.fillWidth: true }
                FtButton {
                  theme: root.theme
                  text: "刷新列表"
                  variant: "ghost"
                  iconName: "refresh"
                  enabled: !root.ai.busy
                  onClicked: root.ai.refreshPlugins()
                }
                FtButton {
                  theme: root.theme
                  text: "导入本地目录"
                  variant: "outline"
                  iconName: "folder"
                  enabled: !root.ai.busy
                  onClicked: pluginFolderDialog.open()
                }
              }

              Text {
                Layout.fillWidth: true
                text: "列出流光内嵌 profile 中已安装的 DSH 插件；禁用只影响后续 AI 请求，不删除插件文件。"
                      + "本地导入请选择解压后的插件目录（包含 package.json 与 dsh.bundle）；"
                      + "当前版本不支持直接导入 zip/tgz。"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }

              Rectangle {
                Layout.fillWidth: true
                visible: root.ai.pluginMessage.length > 0
                Layout.preferredHeight: pluginMessageText.implicitHeight + 16
                radius: root.theme.controlRadius
                color: root.ai.pluginMessageError ? root.theme.errorSoft
                                                   : root.theme.successSoft
                border.width: 1
                border.color: root.ai.pluginMessageError ? root.theme.error
                                                          : root.theme.success
                Text {
                  id: pluginMessageText
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  anchors.leftMargin: 10
                  anchors.rightMargin: 10
                  text: root.ai.pluginMessage
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
              }

              Text {
                Layout.fillWidth: true
                visible: root.ai.dshPlugins.length === 0
                text: "尚未发现已安装插件。保存 AI 设置或发送消息后会初始化内嵌 profile。"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }

              Repeater {
                model: root.ai.dshPlugins

                Rectangle {
                  required property var modelData
                  Layout.fillWidth: true
                  Layout.preferredHeight: pluginColumn.implicitHeight + 20
                  radius: root.theme.controlRadius
                  color: root.theme.field
                  border.width: 1
                  border.color: modelData.error && String(modelData.error).length > 0
                                ? root.theme.warning : root.theme.border

                  ColumnLayout {
                    id: pluginColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    anchors.topMargin: 10
                    spacing: 4

                    RowLayout {
                      Layout.fillWidth: true
                      spacing: 10

                      ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        RowLayout {
                          Layout.fillWidth: true
                          spacing: 6
                          Text {
                            text: modelData.title
                            color: root.theme.text
                            font.pixelSize: root.theme.fontBody
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                          }
                          Text {
                            text: modelData.version && modelData.version.length > 0
                                  ? "v" + modelData.version : "—"
                            color: root.theme.textMuted
                            font.pixelSize: root.theme.fontTiny
                          }
                          Rectangle {
                            visible: modelData.required
                            implicitWidth: requiredText.implicitWidth + 10
                            implicitHeight: 17
                            radius: 8.5
                            color: root.theme.warningSoft
                            Text {
                              id: requiredText
                              anchors.centerIn: parent
                              text: "必需"
                              color: root.theme.warning
                              font.pixelSize: root.theme.fontTiny
                            }
                          }
                        }
                        Text {
                          Layout.fillWidth: true
                          text: modelData.name
                          color: root.theme.textMuted
                          font.pixelSize: root.theme.fontTiny
                          font.family: "monospace"
                          elide: Text.ElideRight
                        }
                      }

                      Rectangle {
                        readonly property bool on: modelData.enabled
                        readonly property bool locked: modelData.locked
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredWidth: 44
                        Layout.preferredHeight: 24
                        radius: 12
                        opacity: locked || root.ai.busy ? 0.5 : 1.0
                        color: on ? root.theme.primary : root.theme.field
                        border.width: 1
                        border.color: on ? root.theme.primary : root.theme.fieldBorder
                        Rectangle {
                          width: 18
                          height: 18
                          radius: 9
                          anchors.verticalCenter: parent.verticalCenter
                          x: parent.on ? 22 : 3
                          color: "#FFFFFF"
                          Behavior on x {
                            NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
                          }
                        }
                        MouseArea {
                          anchors.fill: parent
                          enabled: !parent.locked && !root.ai.busy
                          cursorShape: parent.locked ? Qt.ArrowCursor : Qt.PointingHandCursor
                          onClicked: root.ai.setPluginEnabled(
                              modelData.name, !modelData.enabled)
                        }
                      }
                    }

                    Text {
                      visible: String(modelData.description
                                      ? modelData.description : "").length > 0
                      Layout.fillWidth: true
                      text: modelData.description
                      color: root.theme.textSecondary
                      font.pixelSize: root.theme.fontTiny
                      wrapMode: Text.Wrap
                      textFormat: Text.PlainText
                    }
                    Text {
                      visible: String(modelData.error
                                      ? modelData.error : "").length > 0
                      Layout.fillWidth: true
                      text: modelData.error
                      color: root.theme.warning
                      font.pixelSize: root.theme.fontTiny
                      wrapMode: Text.Wrap
                      textFormat: Text.PlainText
                    }
                    Text {
                      visible: Boolean(modelData.locked) && String(
                                   modelData.lockReason ? modelData.lockReason : "").length > 0
                      Layout.fillWidth: true
                      text: modelData.lockReason
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      wrapMode: Text.Wrap
                      textFormat: Text.PlainText
                    }
                  }
                }
              }
            }

            ColumnLayout {
              visible: root.activeCategory === "usage"
              Layout.fillWidth: true
              spacing: 10

              RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                  text: "额度与用量"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Item { Layout.fillWidth: true }
                FtButton {
                  theme: root.theme
                  visible: root.officialSource
                  text: root.ai.officialBusy ? "同步中…" : "刷新"
                  variant: "outline"
                  iconName: "refresh"
                  enabled: !root.ai.officialBusy
                  onClicked: root.ai.refreshOfficial()
                }
              }

              Text {
                Layout.fillWidth: true
                text: root.officialSource
                      ? "官方来源的每日额度与账号用量来自 /api/me；每小时额度重置时间以服务端返回为准。"
                      : "自定义 BYOK 的 token 用量由你的 API 服务商统计；流光不在本地采集或上传用量。"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }

              Rectangle {
                visible: root.officialSource
                         && root.ai.officialQuotaSummary.length > 0
                Layout.fillWidth: true
                Layout.preferredHeight: quotaText.implicitHeight + 18
                radius: root.theme.controlRadius
                color: root.theme.field
                border.width: 1
                border.color: root.theme.border
                Text {
                  id: quotaText
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  anchors.leftMargin: 10
                  anchors.rightMargin: 10
                  text: root.ai.officialQuotaSummary
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
              }
              Rectangle {
                visible: root.ai.officialAccountSummary.length > 0
                Layout.fillWidth: true
                Layout.preferredHeight: accountUsageText.implicitHeight + 18
                radius: root.theme.controlRadius
                color: root.theme.field
                border.width: 1
                border.color: root.theme.border
                Text {
                  id: accountUsageText
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  anchors.leftMargin: 10
                  anchors.rightMargin: 10
                  text: root.ai.officialAccountSummary
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.Wrap
                  textFormat: Text.PlainText
                }
              }
              Text {
                visible: root.officialSource && root.ai.officialQuotaSummary.length === 0
                Layout.fillWidth: true
                text: "尚未读取到官方额度；请点击“刷新”或完成 GitHub 登录。"
                color: root.theme.warning
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }
              Text {
                Layout.fillWidth: true
                text: "当前模型：" + (root.ai.model.length > 0 ? root.ai.model : "—")
                      + " · API 来源："
                      + (root.officialSource ? "流光限额 API（官方）" : "自定义 BYOK")
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                wrapMode: Text.Wrap
              }
              Text {
                Layout.fillWidth: true
                text: "本地工具调用记录：" + root.ai.dataDir + "/ai/tool-calls.jsonl"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                font.family: "monospace"
                wrapMode: Text.WrapAnywhere
              }
            }

            ColumnLayout {
              visible: root.activeCategory === "runtime"
              Layout.fillWidth: true
              spacing: 12

              Text {
                Layout.fillWidth: true
                text: "AI 助手：" + (root.ai.enabled ? "已启用" : "未启用")
                      + " · API 来源："
                      + (root.officialSource ? "流光限额 API（官方）" : "自定义 BYOK")
                      + " · 模型：" + (root.ai.model.length > 0 ? root.ai.model : "—")
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                wrapMode: Text.Wrap
              }

            RowLayout {
              Layout.fillWidth: true
              spacing: 8
              Rectangle {
                Layout.preferredWidth: 7
                Layout.preferredHeight: 7
                radius: 3.5
                color: root.ai.runtimeReady ? root.theme.success : root.theme.warning
                Layout.alignment: Qt.AlignTop
              }
              ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                  text: root.ai.runtimeReady ? "AI 运行时已就绪" : "未找到流光自带的 AI 运行时"
                  color: root.ai.runtimeReady ? root.theme.text : root.theme.warning
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Text {
                  visible: !root.ai.runtimeReady
                  Layout.fillWidth: true
                  text: root.ai.runtimeMessage
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                }
                Text {
                  Layout.fillWidth: true
                  text: "运行时会读取流光数据目录，不读取用户自己的 AI 运行时配置"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  wrapMode: Text.Wrap
                }
              }
            }

            Text {
              Layout.fillWidth: true
              text: "数据目录  " + root.ai.dataDir
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              font.family: "monospace"
              wrapMode: Text.WrapAnywhere
            }

              FtButton {
                theme: root.theme
                text: "检查运行时"
                variant: "outline"
                iconName: "refresh"
                onClicked: {
                  root.ai.refreshRuntime()
                  root.localMessage = "已重新检查 AI 运行时"
                }
              }

            Text {
              Layout.fillWidth: true
              text: root.ai.accessLevel === "full"
                    ? "完全权限下 AI 还可使用本地文件与命令工具；流光工具桥的 7 个工具与每次写操作的"
                      + "确认弹窗仍然保留（普通写操作一键确认，高风险同样单击确认并保留风险说明），不能绕过"
                    : (root.ai.accessLevel === "extended"
                       ? "AI 只能使用流光工具桥上的 7 个工具，可读取任意本地文件但不能执行命令；"
                         + "写操作都要经过确认弹窗：普通写操作一键确认，高风险同样单击确认并保留风险说明"
                       : "AI 只能使用流光工具桥上的 7 个工具：设备状态、刷机包解析、最近日志，"
                         + "以及备份、刷入、擦除、重启；写操作都需经过流光确认弹窗：普通写操作一键确认，"
                         + "高风险同样单击确认并保留风险说明；AI 不能启动 shell 或任意命令")
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.Wrap
              lineHeight: 1.3
            }
            }
          }
        }
      }
    }
  }

  FolderDialog {
    id: pluginFolderDialog
    title: "选择 DSH 插件目录（包含 package.json）"
    onAccepted: root.ai.importPlugin(root.backend.localPath(selectedFolder.toString()))
  }

  Popup {
    id: accessConfirmPopup
    parent: Overlay.overlay
    width: Math.min(600, parent ? parent.width - 80 : 600)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    padding: 22
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding

    Overlay.modal: Rectangle { color: root.theme.overlay }

    background: Rectangle {
      radius: 12
      color: root.theme.dialog
      border.width: 1
      border.color: root.theme.border
    }

    contentItem: ColumnLayout {
      spacing: 12

      RowLayout {
        Layout.fillWidth: true
        spacing: 10

        Rectangle {
          Layout.preferredWidth: 36
          Layout.preferredHeight: 36
          radius: 10
          color: root.theme.errorSoft
          Layout.alignment: Qt.AlignTop

          AppIcon {
            anchors.centerIn: parent
            width: 19
            height: 19
            name: "warning"
            color: root.theme.error
          }
        }
        Text {
          text: "切换到完全权限？"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          Layout.fillWidth: true
          Layout.alignment: Qt.AlignVCenter
        }
        WindowButton {
          theme: root.theme
          iconName: "close"
          Layout.alignment: Qt.AlignTop
          onClicked: accessConfirmPopup.close()
        }
      }

      Rectangle {
        Layout.fillWidth: true
        implicitHeight: confirmWarning.implicitHeight + 20
        radius: 8
        color: root.theme.errorSoft
        border.width: 1
        border.color: root.theme.error

        Text {
          id: confirmWarning
          anchors.left: parent.left
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          anchors.leftMargin: 10
          anchors.rightMargin: 10
          text: "完全权限会允许 AI 读写任意本地文件并执行命令，风险由你承担"
          color: root.theme.error
          font.pixelSize: root.theme.fontSmall
          font.weight: Font.Medium
          wrapMode: Text.Wrap
        }
      }

      Text {
        Layout.fillWidth: true
        text: "确认后会启用 AI 运行时的文件与 shell 工具，sandbox 使用 danger-full-access，"
              + "并立即重载 AI 会话；任何等级下，流光工具的写操作仍会弹出确认弹窗，"
              + "普通写操作与高风险操作都只需单击确认，风险等级与警告会保留"
        color: root.theme.textSecondary
        font.pixelSize: root.theme.fontSmall
        wrapMode: Text.Wrap
        lineHeight: 1.25
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Item { Layout.fillWidth: true }
        FtButton {
          theme: root.theme
          variant: "ghost"
          text: "取消"
          onClicked: accessConfirmPopup.close()
        }
        FtButton {
          theme: root.theme
          variant: "danger"
          iconName: "warning"
          text: "确认切换"
          onClicked: root.confirmAccessLevel()
        }
      }
    }
  }
}
