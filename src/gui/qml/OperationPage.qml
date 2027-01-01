import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  property string kind: "flash"
  property string subtitleText: "预检通过后直接执行，不再弹出确认框"
  property string descriptionText: ""
  property string primaryLabel: "开始执行"
  property string partition: "boot"
  property string imagePath: ""
  property string imagePlaceholder: ""
  property string variableName: "all"
  property string validationMessage: ""
  property bool ready: false

  signal submitted(var request)
  signal cancelRequested()

  function _iconName() {
    if (root.kind === "erase")
      return "trash"
    if (root.kind === "backup")
      return "download"
    if (root.kind === "verify")
      return "verify"
    if (root.kind === "restore")
      return "restore"
    if (root.kind === "getvar")
      return "terminal"
    if (root.kind === "wait")
      return "clock"
    return "flash"
  }

  function _pageTitle() {
    if (root.kind === "flash")
      return "刷入镜像"
    if (root.kind === "erase")
      return "擦除分区"
    if (root.kind === "backup")
      return "备份分区"
    if (root.kind === "verify")
      return "校验备份"
    if (root.kind === "restore")
      return "恢复备份"
    if (root.kind === "getvar")
      return "读取 Fastboot 变量"
    if (root.kind === "wait")
      return "等待设备状态"
    return "操作"
  }

  function _requiresPartition() {
    return root.kind === "flash" || root.kind === "erase" || root.kind === "backup"
  }

  function _requiresImage() {
    return root.kind === "flash" || root.kind === "backup" || root.kind === "verify" ||
        root.kind === "restore"
  }

  function _deviceRequired() {
    return root.kind !== "verify"
  }

  function _targetText() {
    if (root.backend.hasDevice)
      return root.backend.selectedModel + " · " + root.backend.selectedSerial + " · " +
          root.backend.selectedStateLabel
    if (root.backend.deviceCount > 0)
      return "未选择设备，请先在设备选择中切换目标"
    return "未发现设备，请连接设备并刷新"
  }

  function resetForKind() {
    root.validationMessage = ""
    root.subtitleText = "预检通过后直接执行，不再弹出确认框"
    root.partition = root.kind === "erase" ? "boot_a" : "boot"
    root.imagePath = ""
    root.imagePlaceholder = ""
    root.variableName = "all"

    partitionField.text = root.partition
    imageField.text = ""
    variableField.text = "all"
    waitStateCombo.currentIndex = 1
    waitTimeoutField.text = "60"

    switch (root.kind) {
    case "flash":
      root.primaryLabel = "开始刷入"
      root.subtitleText = "预检通过后直接写入设备"
      root.descriptionText = "选择目标分区和本地镜像；提交后会先预检目标设备、分区与镜像 SHA-256，通过后直接写入设备，不再弹出确认框。若镜像在预检后被改动，流光会用橙色 Toast 提示“镜像 SHA-256 已变化”并继续重试写入，连续变化则失败且不写入。"
      root.imagePlaceholder = "/path/to/image.img"
      break
    case "erase":
      root.primaryLabel = "开始擦除"
      root.subtitleText = "预检通过后直接擦除分区"
      root.descriptionText = "擦除会清除分区内容；提交后会先预检目标设备与分区，通过后直接执行擦除，不再弹出确认框。"
      break
    case "backup":
      root.primaryLabel = "开始备份"
      root.subtitleText = "只读读取分区，结果写入本地文件"
      root.descriptionText = "只读抓取分区并生成本地镜像与清单，设备需支持 fastboot fetch；提交后直接执行，不再弹出确认框。"
      root.imagePlaceholder = "/path/to/backup.img"
      break
    case "verify":
      root.primaryLabel = "校验备份"
      root.subtitleText = "只读校验，不访问设备"
      root.descriptionText = "本地校验备份镜像与 .ftbackup 清单，不访问设备；提交后直接执行，不再弹出确认框。"
      root.imagePlaceholder = "/path/to/backup.img"
      break
    case "restore":
      root.primaryLabel = "开始恢复"
      root.subtitleText = "校验并预检后直接恢复"
      root.descriptionText = "先校验备份清单并预检目标设备，通过后直接写入恢复设备，不再弹出确认框。"
      root.imagePlaceholder = "/path/to/backup.img"
      break
    case "getvar":
      root.primaryLabel = "读取变量"
      root.subtitleText = "只读查询，不会修改设备"
      root.descriptionText = "读取 fastboot 变量并更新设备详情，只读操作；提交后直接执行。"
      break
    case "wait":
      root.primaryLabel = "开始等待"
      root.subtitleText = "只读轮询，直到设备进入目标状态"
      root.descriptionText = "轮询设备直到进入目标状态，超时后显示最后一次观测；提交后直接执行。"
      break
    }
  }

  function submit() {
    root.validationMessage = ""
    var p = root.partition.trim()
    var image = root.backend.localPath(root.imagePath)
    var variable = variableField.text.trim()

    if (root._requiresPartition() && p.length === 0) {
      root.validationMessage = "请输入目标分区"
      return
    }
    if (root._requiresImage() && image.length === 0) {
      root.validationMessage = root.kind === "backup" ? "请选择备份输出文件" : "请选择镜像或备份文件"
      return
    }
    if (root.kind === "getvar" && variable.length === 0) {
      root.validationMessage = "请输入 Fastboot 变量名，或输入 all"
      return
    }

    var request = { kind: root.kind }
    if (root.kind === "flash") {
      request.partition = p
      request.image = image
    } else if (root.kind === "erase") {
      request.partition = p
    } else if (root.kind === "backup") {
      request.partition = p
      request.image = image
    } else if (root.kind === "verify") {
      request.image = image
    } else if (root.kind === "restore") {
      request.image = image
    } else if (root.kind === "getvar") {
      request.variable = variable
    } else if (root.kind === "wait") {
      var timeoutValue = Number(waitTimeoutField.text)
      if (!isFinite(timeoutValue) || timeoutValue < 0 ||
          Math.floor(timeoutValue) !== timeoutValue || timeoutValue > 2592000) {
        root.validationMessage = "超时时间必须是 0 到 2592000 之间的整数秒"
        return
      }
      request.waitState = waitStateCombo.currentText
      request.timeoutSeconds = timeoutValue
    }

    root.submitted(request)
  }

  Component.onCompleted: {
    root.ready = true
    root.resetForKind()
  }
  onKindChanged: {
    if (root.ready)
      root.resetForKind()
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
            width: 17
            height: 17
            name: root._iconName()
            color: root.theme.accent
          }
        }
        Text {
          text: root._pageTitle()
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: root.subtitleText
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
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
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        anchors.topMargin: 18
        anchors.bottomMargin: 18
        spacing: 12

        Text {
          text: root.descriptionText
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontBody
          wrapMode: Text.WordWrap
          lineHeight: 1.2
          Layout.fillWidth: true
        }

        Rectangle {
          visible: root._deviceRequired()
          Layout.fillWidth: true
          implicitHeight: targetRow.implicitHeight + 20
          radius: 8
          color: root.theme.field
          border.width: 1
          border.color: root.theme.border

          RowLayout {
            id: targetRow
            anchors.fill: parent
            anchors.margins: 10
            spacing: 9

            Rectangle {
              Layout.preferredWidth: 28
              Layout.preferredHeight: 28
              radius: 8
              color: root.theme.primarySoft
              Layout.alignment: Qt.AlignVCenter

              AppIcon {
                anchors.centerIn: parent
                width: 15
                height: 15
                name: "phone"
                color: root.theme.accent
              }
            }
            ColumnLayout {
              spacing: 1
              Layout.fillWidth: true
              Layout.alignment: Qt.AlignVCenter
              Text {
                text: "目标设备"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontTiny
              }
              Text {
                text: root._targetText()
                color: root.backend.hasDevice ? root.theme.text : root.theme.warning
                font.pixelSize: root.theme.fontSmall
                font.weight: Font.Medium
                elide: Text.ElideRight
                Layout.fillWidth: true
              }
            }
          }
        }

        ColumnLayout {
          visible: root._requiresPartition()
          Layout.fillWidth: true
          spacing: 5

          Text {
            text: root.kind === "backup" ? "源分区" : "目标分区"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          FtTextField {
            id: partitionField
            theme: root.theme
            Layout.fillWidth: true
            placeholderText: "boot / boot_a / userdata"
            onTextEdited: {
              root.partition = text
              root.validationMessage = ""
            }
          }
        }

        ColumnLayout {
          visible: root._requiresImage()
          Layout.fillWidth: true
          spacing: 5

          Text {
            text: root.kind === "backup" ? "输出镜像文件"
                  : (root.kind === "verify" || root.kind === "restore" ? "备份镜像文件"
                                                                        : "镜像文件")
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          RowLayout {
            Layout.fillWidth: true
            spacing: 8

            FtTextField {
              id: imageField
              theme: root.theme
              Layout.fillWidth: true
              placeholderText: root.imagePlaceholder
              onTextEdited: {
                root.imagePath = text
                root.validationMessage = ""
              }
            }
            FtButton {
              theme: root.theme
              Layout.preferredHeight: 34
              variant: "outline"
              text: "浏览"
              iconName: "folder"
              iconSize: 15
              onClicked: {
                if (root.kind === "backup")
                  saveFileDialog.open()
                else
                  openFileDialog.open()
              }
            }
          }
          Text {
            visible: root.kind === "verify" || root.kind === "restore"
            text: "镜像旁需要有同名的 .ftbackup 清单文件"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
          }
        }

        ColumnLayout {
          visible: root.kind === "getvar"
          Layout.fillWidth: true
          spacing: 5

          Text {
            text: "Fastboot 变量"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          FtTextField {
            id: variableField
            theme: root.theme
            Layout.fillWidth: true
            placeholderText: "all"
            onTextEdited: {
              root.variableName = text
              root.validationMessage = ""
            }
          }
          Text {
            text: "例如 all、current-slot、is-userspace，设备需处于 Fastboot 或 FastbootD"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
          }
        }

        ColumnLayout {
          visible: root.kind === "wait"
          Layout.fillWidth: true
          spacing: 5

          Text {
            text: "目标状态"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
          }
          FtComboBox {
            id: waitStateCombo
            theme: root.theme
            Layout.fillWidth: true
            model: ["device", "fastboot", "recovery", "sideload", "unauthorized", "offline",
                    "authorizing", "host"]
            currentIndex: 1
          }
          Text {
            text: "超时（秒）"
            color: root.theme.textSecondary
            font.pixelSize: root.theme.fontSmall
            font.weight: Font.Medium
            Layout.topMargin: 3
          }
          FtTextField {
            id: waitTimeoutField
            theme: root.theme
            Layout.fillWidth: true
            placeholderText: "60"
            validator: IntValidator { bottom: 0; top: 2592000 }
            onTextEdited: {
              root.validationMessage = ""
            }
          }
          Text {
            text: "0 表示不限时，最大 30 天等待期间可以查看进度提示，但不能发起其他操作"
            color: root.theme.textMuted
            font.pixelSize: root.theme.fontTiny
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
          }
        }

        Item { Layout.fillHeight: true }

        Text {
          visible: root.validationMessage.length > 0
          text: root.validationMessage
          color: root.theme.error
          font.pixelSize: root.theme.fontSmall
          wrapMode: Text.WordWrap
          Layout.fillWidth: true
        }

        RowLayout {
          Layout.fillWidth: true
          spacing: 8
          Layout.topMargin: 2
          Item { Layout.fillWidth: true }
          FtButton {
            theme: root.theme
            variant: "ghost"
            text: "取消"
            onClicked: root.cancelRequested()
          }
          FtButton {
            theme: root.theme
            iconName: root._iconName()
            text: root.primaryLabel
            enabled: !root.backend.busy &&
                     (!root._deviceRequired() || root.backend.hasDevice)
            onClicked: root.submit()
          }
        }

        FileDialog {
          id: openFileDialog
          title: (root.kind === "verify" || root.kind === "restore")
                 ? "选择备份镜像" : "选择镜像文件"
          nameFilters: ["镜像文件 (*.img *.bin)", "所有文件 (*)"]
          onAccepted: {
            var path = root.backend.localPath(selectedFile.toString())
            root.imagePath = path
            imageField.text = path
            root.validationMessage = ""
          }
        }

        FileDialog {
          id: saveFileDialog
          title: "选择备份输出文件"
          fileMode: FileDialog.SaveFile
          defaultSuffix: "img"
          nameFilters: ["镜像文件 (*.img)", "所有文件 (*)"]
          onAccepted: {
            var path = root.backend.localPath(selectedFile.toString())
            root.imagePath = path
            imageField.text = path
            root.validationMessage = ""
          }
        }
      }
    }
  }
}
