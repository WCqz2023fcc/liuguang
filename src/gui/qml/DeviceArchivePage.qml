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
  property string selectedSerial: ""
  property string actionFilter: "all"
  property string resultFilter: "all"
  property string notice: ""
  readonly property var actionOptions: [
    "全部动作", "备份", "刷入", "擦除", "重启", "恢复", "校验"
  ]
  readonly property var actionValues: [
    "all", "backup", "flash", "erase", "reboot", "restore", "verify"
  ]
  readonly property var resultOptions: ["全部结果", "成功", "失败"]
  readonly property var resultValues: ["all", "success", "failed"]

  readonly property var filteredRecords: {
    var list = []
    var source = root.backend.deviceBookRecords
    for (var index = 0; index < source.length; ++index) {
      var row = source[index]
      if (row.serial !== root.selectedSerial)
        continue
      if (root.actionFilter !== "all" && row.action !== root.actionFilter)
        continue
      if (root.resultFilter !== "all" && row.result !== root.resultFilter)
        continue
      list.push(row)
    }
    list.reverse()
    return list
  }

  function ensureSelection() {
    var devices = root.backend.deviceBookDevices
    if (devices.length === 0) {
      root.selectedSerial = ""
      return
    }
    for (var index = 0; index < devices.length; ++index) {
      if (devices[index].serial === root.selectedSerial)
        return
    }
    root.selectedSerial = devices[0].serial
  }

  function deviceTitle(device) {
    var model = device.model ? device.model : "未知设备"
    return device.codename ? model + " · " + device.codename : model
  }

  function showNotice(message) {
    root.notice = message
    noticeTimer.restart()
  }

  function copyText(value) {
    if (root.ai.copyToClipboard(value)) {
      root.showNotice("已复制到剪贴板")
    }
  }

  Component.onCompleted: {
    root.backend.refreshDeviceBook()
    root.backend.clearCloudMessage()
    root.ensureSelection()
  }

  Connections {
    target: root.backend
    function onDeviceBookChanged() { root.ensureSelection() }
    function onDiagnosticsChanged() {
      if (root.backend.lastDiagnosticsPath.length > 0)
        root.showNotice("诊断包已生成")
    }
  }

  Timer {
    id: noticeTimer
    interval: 2200
    onTriggered: root.notice = ""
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
            name: "list"
            color: root.theme.accent
          }
        }
        Text {
          text: "设备档案"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: "本机设备病历本、操作时间线与失败现场诊断包"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }
        FtButton {
          theme: root.theme
          text: "生成诊断包"
          iconName: "info"
          variant: "outline"
          onClicked: root.backend.generateDiagnostics("manual", "", "", "")
        }
        FtButton {
          theme: root.theme
          text: "上传诊断包"
          iconName: "upload"
          variant: "outline"
          enabled: root.backend.lastDiagnosticsPath.length > 0
                   && !root.backend.cloudBusy
          onClicked: uploadDiagnosticDialog.open()
        }
        FtButton {
          theme: root.theme
          text: "按回执码下载"
          iconName: "download"
          variant: "ghost"
          enabled: !root.backend.cloudBusy
          onClicked: {
            downloadDiagnosticDialog.open()
          }
        }
        FtButton {
          theme: root.theme
          text: "刷新"
          iconName: "refresh"
          variant: "ghost"
          onClicked: root.backend.refreshDeviceBook()
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      visible: root.notice.length > 0 || root.backend.lastDiagnosticsPath.length > 0
      Layout.preferredHeight: diagnosticsRow.implicitHeight + 18
      radius: root.theme.controlRadius
      color: root.notice.length > 0 ? root.theme.successSoft : root.theme.primarySoft
      border.width: 1
      border.color: root.notice.length > 0 ? root.theme.success : root.theme.primaryLine

      RowLayout {
        id: diagnosticsRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 8

        Text {
          Layout.fillWidth: true
          visible: root.notice.length > 0
          text: root.notice
          color: root.theme.text
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
        }
        Text {
          Layout.fillWidth: true
          visible: root.notice.length === 0 && root.backend.lastDiagnosticsPath.length > 0
          text: "最近诊断包：" + root.backend.lastDiagnosticsPath
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontTiny
          font.family: "monospace"
          elide: Text.ElideMiddle
        }
        FtButton {
          visible: root.backend.lastDiagnosticsPath.length > 0
          theme: root.theme
          text: "复制路径"
          iconName: "copy"
          variant: "ghost"
          onClicked: root.copyText(root.backend.lastDiagnosticsPath)
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      visible: root.backend.cloudMessage.length > 0
               || (root.backend.diagnosticReceipt.receiptCode !== undefined
                   && String(root.backend.diagnosticReceipt.receiptCode).length > 0)
      Layout.preferredHeight: cloudNoticeColumn.implicitHeight + 18
      radius: root.theme.controlRadius
      color: root.backend.cloudMessageError ? root.theme.errorSoft : root.theme.primarySoft
      border.width: 1
      border.color: root.backend.cloudMessageError ? root.theme.error : root.theme.primaryLine

      ColumnLayout {
        id: cloudNoticeColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 4

        Text {
          Layout.fillWidth: true
          visible: root.backend.cloudMessage.length > 0
          text: root.backend.cloudMessage
          color: root.backend.cloudMessageError ? root.theme.error : root.theme.text
          font.pixelSize: root.theme.fontSmall
          wrapMode: Text.Wrap
          textFormat: Text.PlainText
        }
        RowLayout {
          Layout.fillWidth: true
          visible: root.backend.diagnosticReceipt.receiptCode !== undefined
                   && String(root.backend.diagnosticReceipt.receiptCode).length > 0
          spacing: 8
          Text {
            Layout.fillWidth: true
            text: "回执码 " + root.backend.diagnosticReceipt.receiptCode
                  + " · 上传于 " + (root.backend.diagnosticReceipt.createdAt || "")
                  + " · 到期 " + (root.backend.diagnosticReceipt.expiresAt || "")
            color: root.theme.text
            font.pixelSize: root.theme.fontSmall
            font.family: "monospace"
            elide: Text.ElideMiddle
            textFormat: Text.PlainText
          }
          FtButton {
            theme: root.theme
            text: "复制回执码"
            iconName: "copy"
            variant: "outline"
            onClicked: root.copyText(root.backend.diagnosticReceipt.receiptCode)
          }
        }
      }
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.fillHeight: true
      spacing: root.theme.cardSpacing

      Card {
        theme: root.theme
        backdropItem: root.backdropItem
        Layout.preferredWidth: 300
        Layout.fillHeight: true

        ColumnLayout {
          anchors.fill: parent
          anchors.margins: 12
          spacing: 8

          RowLayout {
            Layout.fillWidth: true
            Text {
              text: "设备"
              color: root.theme.textSecondary
              font.pixelSize: root.theme.fontSmall
              font.weight: Font.Medium
            }
            Item { Layout.fillWidth: true }
            Text {
              text: root.backend.deviceBookDevices.length + " 台"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
            }
          }

          ListView {
            id: deviceList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: root.backend.deviceBookDevices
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
              id: deviceRow
              required property var modelData
              readonly property bool selected: modelData.serial === root.selectedSerial
              width: deviceList.width
              height: deviceColumn.implicitHeight + 18
              radius: 8
              color: selected ? root.theme.primarySoft
                              : (deviceMouse.containsMouse ? root.theme.hover : "transparent")
              border.width: selected ? 1 : 0
              border.color: root.theme.primaryLine

              ColumnLayout {
                id: deviceColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 9
                anchors.rightMargin: 9
                spacing: 3

                Text {
                  Layout.fillWidth: true
                  text: root.deviceTitle(deviceRow.modelData)
                  color: root.theme.text
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                  elide: Text.ElideRight
                }
                Text {
                  Layout.fillWidth: true
                  text: deviceRow.modelData.serial
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  font.family: "monospace"
                  elide: Text.ElideMiddle
                }
                RowLayout {
                  Layout.fillWidth: true
                  spacing: 6
                  Rectangle {
                    Layout.preferredWidth: 6
                    Layout.preferredHeight: 6
                    radius: 3
                    color: deviceRow.modelData.lastFailed ? root.theme.error
                                                          : root.theme.success
                    Layout.alignment: Qt.AlignVCenter
                  }
                  Text {
                    Layout.fillWidth: true
                    text: deviceRow.modelData.count + " 条记录 · 最近 "
                          + (deviceRow.modelData.lastActionLabel || "—") + " "
                          + (deviceRow.modelData.lastResultLabel || "")
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    elide: Text.ElideRight
                  }
                }
                Text {
                  Layout.fillWidth: true
                  text: deviceRow.modelData.lastTime
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                  elide: Text.ElideRight
                }
              }
              MouseArea {
                id: deviceMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.selectedSerial = deviceRow.modelData.serial
              }
            }
          }

          Text {
            Layout.fillWidth: true
            visible: root.backend.deviceBookDevices.length === 0
            text: "还没有设备记录，执行备份、刷入、擦除或重启后会自动写入本机病历本"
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

        ColumnLayout {
          anchors.fill: parent
          anchors.margins: 12
          spacing: 8

          RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ColumnLayout {
              Layout.fillWidth: true
              spacing: 2
              Text {
                Layout.fillWidth: true
                text: {
                  for (var index = 0; index < root.backend.deviceBookDevices.length; ++index) {
                    if (root.backend.deviceBookDevices[index].serial === root.selectedSerial)
                      return root.deviceTitle(root.backend.deviceBookDevices[index])
                  }
                  return "未选择设备"
                }
                color: root.theme.text
                font.pixelSize: root.theme.fontSection
                font.weight: Font.DemiBold
                elide: Text.ElideRight
              }
              Text {
                Layout.fillWidth: true
                text: root.backend.deviceBookRecords.length + " 条本机记录 · 序列号仅在分享卡片中打码"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
                elide: Text.ElideRight
              }
            }
            FtButton {
              theme: root.theme
              text: "导入 JSON"
              iconName: "upload"
              variant: "ghost"
              onClicked: importBookDialog.open()
            }
            FtButton {
              theme: root.theme
              text: "导出 JSON"
              iconName: "download"
              variant: "ghost"
              onClicked: exportBookDialog.open()
            }
          }

          RowLayout {
            Layout.fillWidth: true
            spacing: 8
            FtComboBox {
              id: actionCombo
              theme: root.theme
              Layout.preferredWidth: 180
              model: root.actionOptions
              currentIndex: 0
              onActivated: function(index) {
                root.actionFilter = root.actionValues[index]
              }
            }
            FtComboBox {
              id: resultCombo
              theme: root.theme
              Layout.preferredWidth: 150
              model: root.resultOptions
              currentIndex: 0
              onActivated: function(index) {
                root.resultFilter = root.resultValues[index]
              }
            }
            Item { Layout.fillWidth: true }
            Text {
              text: root.filteredRecords.length + " 条"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
            }
          }

          Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: 8
            color: root.theme.field
            border.width: 1
            border.color: root.theme.border
            clip: true

            ListView {
              id: timeline
              anchors.fill: parent
              anchors.margins: 8
              clip: true
              spacing: 8
              model: root.filteredRecords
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
                id: recordRow
                required property var modelData
                width: timeline.width
                height: recordColumn.implicitHeight + 20
                radius: 8
                color: root.theme.cardStrong
                border.width: 1
                border.color: recordRow.modelData.failed ? root.theme.error
                                                         : root.theme.border

                ColumnLayout {
                  id: recordColumn
                  anchors.left: parent.left
                  anchors.right: parent.right
                  anchors.top: parent.top
                  anchors.leftMargin: 12
                  anchors.rightMargin: 12
                  anchors.topMargin: 10
                  spacing: 5

                  RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                      Layout.preferredWidth: 8
                      Layout.preferredHeight: 8
                      radius: 4
                      color: recordRow.modelData.failed ? root.theme.error
                                                        : root.theme.success
                      Layout.alignment: Qt.AlignVCenter
                    }
                    Text {
                      text: recordRow.modelData.actionLabel
                      color: root.theme.text
                      font.pixelSize: root.theme.fontBody
                      font.weight: Font.DemiBold
                    }
                    Text {
                      text: recordRow.modelData.resultLabel
                      color: recordRow.modelData.failed ? root.theme.error
                                                        : root.theme.success
                      font.pixelSize: root.theme.fontTiny
                      font.weight: Font.Medium
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                      text: recordRow.modelData.time
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                    }
                  }

                  Text {
                    Layout.fillWidth: true
                    visible: recordRow.modelData.parametersText.length > 0
                    text: recordRow.modelData.parametersText
                    color: root.theme.textSecondary
                    font.pixelSize: root.theme.fontSmall
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                  }
                  Text {
                    Layout.fillWidth: true
                    visible: recordRow.modelData.error.length > 0
                    text: "原因：" + recordRow.modelData.error
                    color: root.theme.error
                    font.pixelSize: root.theme.fontSmall
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }
                  Text {
                    Layout.fillWidth: true
                    visible: recordRow.modelData.file.length > 0
                    text: "文件：" + recordRow.modelData.file
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    font.family: "monospace"
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                  }
                  Text {
                    Layout.fillWidth: true
                    visible: recordRow.modelData.sha256.length > 0
                    text: "SHA-256：" + recordRow.modelData.sha256
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    font.family: "monospace"
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                  }
                  Text {
                    Layout.fillWidth: true
                    visible: recordRow.modelData.note.length > 0
                    text: "备注：" + recordRow.modelData.note
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontTiny
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                  }

                  RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                      Layout.fillWidth: true
                      text: "构建 " + (recordRow.modelData.build || "—")
                            + " · 槽位 " + (recordRow.modelData.slot || "—")
                      color: root.theme.textMuted
                      font.pixelSize: root.theme.fontTiny
                      elide: Text.ElideRight
                    }
                    FtButton {
                      theme: root.theme
                      text: "复制分享卡片"
                      iconName: "copy"
                      variant: "ghost"
                      onClicked: root.copyText(recordRow.modelData.shareText)
                    }
                  }
                }
              }
            }

            Text {
              anchors.centerIn: parent
              width: Math.min(parent.width - 60, 420)
              visible: root.filteredRecords.length === 0
              horizontalAlignment: Text.AlignHCenter
              text: root.selectedSerial.length === 0
                    ? "尚无设备档案记录"
                    : "当前筛选条件下没有记录"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontSmall
              wrapMode: Text.Wrap
            }
          }
        }
      }
    }
  }

  FileDialog {
    id: exportBookDialog
    title: "导出设备档案"
    fileMode: FileDialog.SaveFile
    defaultSuffix: "json"
    nameFilters: ["JSON 文件 (*.json)"]
    onAccepted: {
      root.backend.exportDeviceBook(root.backend.localPath(selectedFile.toString()))
    }
  }

  FileDialog {
    id: importBookDialog
    title: "导入设备档案"
    fileMode: FileDialog.OpenFile
    nameFilters: ["JSON 文件 (*.json)"]
    onAccepted: {
      root.backend.importDeviceBook(root.backend.localPath(selectedFile.toString()))
    }
  }

  FileDialog {
    id: saveDiagnosticDialog
    title: "保存诊断包"
    fileMode: FileDialog.SaveFile
    defaultSuffix: "zip"
    nameFilters: ["ZIP 诊断包 (*.zip)"]
    onAccepted: {
      root.backend.cloudDownloadDiagnostics(receiptCodeField.text,
                                            root.backend.localPath(selectedFile.toString()))
      downloadDiagnosticDialog.close()
    }
  }

  Popup {
    id: uploadDiagnosticDialog
    parent: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(600, parent ? parent.width - 80 : 600)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    padding: 22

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
        Text {
          text: "上传诊断包到云端"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          Layout.fillWidth: true
        }
        WindowButton {
          theme: root.theme
          iconName: "close"
          onClicked: uploadDiagnosticDialog.close()
        }
      }

      Text {
        Layout.fillWidth: true
        text: "诊断包生成时已脱敏（API Key、token、GitHub 信息、cookie、密码与设备序列号），但仍是尽力而为，请确认内容可分享"
              + "上传后服务器保留 7 天并返回一次回执码；上传与删除需要 AI 助手设置面板“账号与额度”中已绑定 GitHub 的设备"
        color: root.theme.textSecondary
        font.pixelSize: root.theme.fontSmall
        wrapMode: Text.Wrap
        lineHeight: 1.25
      }
      Text {
        Layout.fillWidth: true
        text: "待上传：" + root.backend.lastDiagnosticsPath
        color: root.theme.textMuted
        font.pixelSize: root.theme.fontTiny
        font.family: "monospace"
        wrapMode: Text.WrapAnywhere
        textFormat: Text.PlainText
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Item { Layout.fillWidth: true }
        FtButton {
          theme: root.theme
          text: "取消"
          onClicked: uploadDiagnosticDialog.close()
        }
        FtButton {
          theme: root.theme
          text: "确认上传"
          iconName: "upload"
          variant: "primary"
          enabled: root.backend.lastDiagnosticsPath.length > 0
                   && !root.backend.cloudBusy
          onClicked: {
            root.backend.cloudUploadDiagnostics()
            uploadDiagnosticDialog.close()
          }
        }
      }
    }
  }

  Popup {
    id: downloadDiagnosticDialog
    parent: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(560, parent ? parent.width - 80 : 560)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    padding: 22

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
        Text {
          text: "按回执码下载诊断包"
          color: root.theme.text
          font.pixelSize: 16
          font.weight: Font.DemiBold
          Layout.fillWidth: true
        }
        WindowButton {
          theme: root.theme
          iconName: "close"
          onClicked: downloadDiagnosticDialog.close()
        }
      }

      Text {
        Layout.fillWidth: true
        text: "输入对方提供的 dg_ 开头回执码，选择保存位置；按回执码读取无需登录，服务器保留 7 天"
        color: root.theme.textSecondary
        font.pixelSize: root.theme.fontSmall
        wrapMode: Text.Wrap
      }

      FtTextField {
        id: receiptCodeField
        theme: root.theme
        Layout.fillWidth: true
        placeholderText: "dg_ 开头的回执码"
      }

      RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Item { Layout.fillWidth: true }
        FtButton {
          theme: root.theme
          text: "取消"
          onClicked: downloadDiagnosticDialog.close()
        }
        FtButton {
          theme: root.theme
          text: "选择保存位置并下载"
          iconName: "download"
          variant: "primary"
          enabled: receiptCodeField.text.trim().length > 0 && !root.backend.cloudBusy
          onClicked: saveDiagnosticDialog.open()
        }
      }
    }
  }
}
