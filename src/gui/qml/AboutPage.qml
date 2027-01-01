import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
  id: root

  required property var theme
  required property var backend
  property Item backdropItem: null

  readonly property string githubUrl: "https://github.com/WCqz2023fcc"
  readonly property var techGroups: [
    {
      title: "语言与界面",
      items: ["C++20", "Qt 6", "Qt Quick / QML", "Qt Quick Controls", "QtQuick.Effects",
              "Qt Concurrent"]
    },
    {
      title: "设备与协议",
      items: ["Android platform-tools", "adb", "fastboot"]
    },
    {
      title: "数据与安全",
      items: ["nlohmann/json", "SHA-256"]
    },
    {
      title: "构建与测试",
      items: ["CMake", "Ninja", "GoogleTest", "CLI11", "MinGW-w64"]
    }
  ]
  readonly property var licenseEntries: [
    { name: "LGPLv3", detail: "Qt 6 · 动态链接", file: "LGPL-3.0.txt" },
    { name: "MIT", detail: "nlohmann/json", file: "nlohmann-LICENSE.MIT" },
    { name: "NOTICE", detail: "第三方声明与 platform-tools 声明", file: "NOTICE.txt" }
  ]

  function openGithub() {
    Qt.openUrlExternally(root.githubUrl)
  }

  function openLicenseFile(file) {
    root.backend.openLicense(file)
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
            name: "info"
            color: root.theme.accent
          }
        }
        Text {
          text: "关于"
          color: root.theme.text
          font.pixelSize: root.theme.fontTitle
          font.weight: Font.DemiBold
        }
        Text {
          text: "版本、技术栈、致谢与许可证"
          color: root.theme.textSecondary
          font.pixelSize: root.theme.fontSmall
          elide: Text.ElideRight
          Layout.fillWidth: true
          Layout.leftMargin: 2
          Layout.alignment: Qt.AlignVCenter
        }
      }
    }

    Flickable {
      id: aboutScroll
      Layout.fillWidth: true
      Layout.fillHeight: true
      contentWidth: width
      contentHeight: contentColumn.implicitHeight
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
        background: Rectangle { color: "transparent" }
      }

      ColumnLayout {
        id: contentColumn
        width: aboutScroll.width
        spacing: root.theme.cardSpacing

        Card {
          theme: root.theme
          backdropItem: root.backdropItem
          Layout.fillWidth: true
          implicitHeight: heroColumn.implicitHeight + 40

          ColumnLayout {
            id: heroColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            anchors.topMargin: 20
            spacing: 12

            RowLayout {
              Layout.fillWidth: true
              spacing: 16

              BrandMark {
                theme: root.theme
                markSize: 64
                large: true
                Layout.alignment: Qt.AlignTop
              }
              ColumnLayout {
                spacing: 3
                Layout.fillWidth: true

                RowLayout {
                  spacing: 8
                  Text {
                    text: "流光"
                    color: root.theme.text
                    font.pixelSize: 26
                    font.weight: Font.DemiBold
                  }
                  Text {
                    text: "Liuguang"
                    color: root.theme.accent
                    font.pixelSize: 16
                    font.weight: Font.Medium
                    Layout.alignment: Qt.AlignBottom
                  }
                }
                Text {
                  text: "Flashtool · 安卓刷写与维护工具"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontBody
                }
                Text {
                  text: "版本 v" + root.backend.version
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontSmall
                }
              }
            }

            Rectangle {
              Layout.fillWidth: true
              Layout.preferredHeight: 1
              color: root.theme.divider
            }

            Text {
              text: "这项目由 袙褬开发，希望能为安卓玩机生态贡献自己的一份力量"
              color: root.theme.text
              font.pixelSize: root.theme.fontBody + 1
              wrapMode: Text.WordWrap
              lineHeight: 1.2
              Layout.fillWidth: true
            }
            Text {
              text: "特别致谢每一位贡献者和支持流光的用户"
              color: root.theme.accent
              font.pixelSize: root.theme.fontSmall
              wrapMode: Text.WordWrap
              Layout.fillWidth: true
            }

            Rectangle {
              Layout.fillWidth: true
              implicitHeight: identityColumn.implicitHeight + 24
              radius: 8
              color: root.theme.field
              border.width: 1
              border.color: root.theme.border

              ColumnLayout {
                id: identityColumn
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 10
                  Text {
                    text: "项目作者"
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontSmall
                    Layout.preferredWidth: 84
                  }
                  Text {
                    text: "袙褬"
                    color: root.theme.text
                    font.pixelSize: root.theme.fontBody
                    font.weight: Font.Medium
                  }
                }

                RowLayout {
                  Layout.fillWidth: true
                  spacing: 10
                  Text {
                    text: "GitHub"
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontSmall
                    Layout.preferredWidth: 84
                  }
                  Item {
                    id: githubLink
                    implicitWidth: githubRow.implicitWidth
                    implicitHeight: githubRow.implicitHeight
                    width: implicitWidth
                    height: implicitHeight

                    RowLayout {
                      id: githubRow
                      spacing: 3
                      Text {
                        text: "@WCqz2023fcc"
                        color: root.theme.accent
                        font.pixelSize: root.theme.fontBody
                        font.weight: Font.Medium
                      }
                      AppIcon {
                        name: "chevron-right"
                        color: root.theme.accent
                        Layout.preferredWidth: 13
                        Layout.preferredHeight: 13
                        Layout.alignment: Qt.AlignVCenter
                      }
                    }
                    MouseArea {
                      anchors.fill: parent
                      hoverEnabled: true
                      cursorShape: Qt.PointingHandCursor
                      onClicked: root.openGithub()
                    }
                  }
                }
              }
            }
          }
        }

        Card {
          theme: root.theme
          backdropItem: root.backdropItem
          Layout.fillWidth: true
          implicitHeight: techColumn.implicitHeight + 40

          ColumnLayout {
            id: techColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            anchors.topMargin: 20
            spacing: 11

            RowLayout {
              Layout.fillWidth: true
              spacing: 9

              Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: 8
                color: root.theme.primarySoft
                AppIcon {
                  anchors.centerIn: parent
                  width: 15
                  height: 15
                  name: "code"
                  color: root.theme.accent
                }
              }
              Text {
                text: "技术栈与开源致谢"
                color: root.theme.text
                font.pixelSize: root.theme.fontSection
                font.weight: Font.DemiBold
              }
              Text {
                text: "站在巨人的肩膀上，构建更好的工具体验"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                Layout.fillWidth: true
                elide: Text.ElideRight
              }
            }

            Repeater {
              model: root.techGroups
              delegate: ColumnLayout {
                id: techGroup
                required property var modelData
                Layout.fillWidth: true
                spacing: 6

                Text {
                  text: techGroup.modelData.title
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Flow {
                  Layout.fillWidth: true
                  Layout.preferredHeight: implicitHeight
                  spacing: 6

                  Repeater {
                    model: techGroup.modelData.items
                    delegate: Rectangle {
                      id: techChip
                      required property string modelData
                      implicitWidth: chipLabel.implicitWidth + 18
                      implicitHeight: 25
                      radius: 12.5
                      color: root.theme.chip
                      border.width: 1
                      border.color: root.theme.border

                      Text {
                        id: chipLabel
                        anchors.centerIn: parent
                        text: techChip.modelData
                        color: root.theme.textSecondary
                        font.pixelSize: root.theme.fontTiny
                      }
                    }
                  }
                }
              }
            }

            Text {
              text: "GoogleTest 与 CLI11 用于构建和测试，platform-tools 随发布包提供"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.WordWrap
              Layout.fillWidth: true
            }
          }
        }

        Card {
          theme: root.theme
          backdropItem: root.backdropItem
          Layout.fillWidth: true
          implicitHeight: sponsorColumn.implicitHeight + 40

          ColumnLayout {
            id: sponsorColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            anchors.topMargin: 20
            spacing: 11

            RowLayout {
              Layout.fillWidth: true
              spacing: 9

              Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: 8
                color: root.theme.primarySoft
                AppIcon {
                  anchors.centerIn: parent
                  width: 15
                  height: 15
                  name: "success"
                  color: root.theme.accent
                }
              }
              Text {
                text: "赞助与支持"
                color: root.theme.text
                font.pixelSize: root.theme.fontSection
                font.weight: Font.DemiBold
              }
              Text {
                text: "工具持续免费维护"
                color: root.theme.textSecondary
                font.pixelSize: root.theme.fontSmall
                Layout.fillWidth: true
                elide: Text.ElideRight
              }
            }

            RowLayout {
              Layout.fillWidth: true
              spacing: 18

              RowLayout {
                spacing: 12

                ColumnLayout {
                  spacing: 6

                  Rectangle {
                    Layout.preferredWidth: 160
                    Layout.preferredHeight: 160
                    radius: 10
                    color: "#FFFFFF"
                    border.width: 1
                    border.color: "#26000000"

                    Image {
                      anchors.fill: parent
                      anchors.margins: 2
                      source: "qrc:/assets/sponsor/alipay-qr.png"
                      fillMode: Image.PreserveAspectFit
                      smooth: true
                      mipmap: true
                    }
                  }
                  RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 5
                    Rectangle {
                      Layout.preferredWidth: 7
                      Layout.preferredHeight: 7
                      radius: 3.5
                      color: root.theme.primary
                    }
                    Text {
                      text: "支付宝"
                      color: root.theme.textSecondary
                      font.pixelSize: root.theme.fontSmall
                    }
                  }
                }

                ColumnLayout {
                  spacing: 6

                  Rectangle {
                    Layout.preferredWidth: 160
                    Layout.preferredHeight: 160
                    radius: 10
                    color: "#FFFFFF"
                    border.width: 1
                    border.color: "#26000000"

                    Image {
                      anchors.fill: parent
                      anchors.margins: 2
                      source: "qrc:/assets/sponsor/wechat-qr.png"
                      fillMode: Image.PreserveAspectFit
                      smooth: true
                      mipmap: true
                    }
                  }
                  RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 5
                    Rectangle {
                      Layout.preferredWidth: 7
                      Layout.preferredHeight: 7
                      radius: 3.5
                      color: root.theme.success
                    }
                    Text {
                      text: "微信"
                      color: root.theme.textSecondary
                      font.pixelSize: root.theme.fontSmall
                    }
                  }
                }
              }

              ColumnLayout {
                Layout.fillWidth: true
                spacing: 7

                Text {
                  text: "流光由作者利用业余时间免费维护，工具本身不收费，也没有广告或付费功能"
                  color: root.theme.text
                  font.pixelSize: root.theme.fontBody
                  wrapMode: Text.WordWrap
                  lineHeight: 1.2
                  Layout.fillWidth: true
                }
                Text {
                  text: "赞助完全自愿，不影响任何功能使用"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.WordWrap
                  Layout.fillWidth: true
                }
                Text {
                  text: "感谢以下用户的慷慨捐赠，你们的支持是工具持续免费维护的动力"
                  color: root.theme.textSecondary
                  font.pixelSize: root.theme.fontSmall
                  wrapMode: Text.WordWrap
                  lineHeight: 1.2
                  Layout.fillWidth: true
                }
              }
            }

            Rectangle {
              Layout.fillWidth: true
              implicitHeight: donorColumn.implicitHeight + 20
              radius: 8
              color: root.theme.field
              border.width: 1
              border.color: root.theme.border

              ColumnLayout {
                id: donorColumn
                anchors.fill: parent
                anchors.margins: 10
                spacing: 4

                Text {
                  text: "捐赠名单"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontSmall
                  font.weight: Font.Medium
                }
                Text {
                  text: "名单待补充"
                  color: root.theme.textMuted
                  font.pixelSize: root.theme.fontTiny
                }
              }
            }
          }
        }

        Card {
          theme: root.theme
          backdropItem: root.backdropItem
          Layout.fillWidth: true
          implicitHeight: licenseColumn.implicitHeight + 40

          ColumnLayout {
            id: licenseColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            anchors.topMargin: 20
            spacing: 10

            RowLayout {
              Layout.fillWidth: true
              spacing: 9

              Rectangle {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                radius: 8
                color: root.theme.primarySoft
                AppIcon {
                  anchors.centerIn: parent
                  width: 15
                  height: 15
                  name: "shield"
                  color: root.theme.accent
                }
              }
              Text {
                text: "版本与许可证"
                color: root.theme.text
                font.pixelSize: root.theme.fontSection
                font.weight: Font.DemiBold
              }
            }

            RowLayout {
              Layout.fillWidth: true
              spacing: 10
              Text {
                text: "版本"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontSmall
                Layout.preferredWidth: 84
              }
              Text {
                text: "v" + root.backend.version
                color: root.theme.text
                font.pixelSize: root.theme.fontSmall
                Layout.fillWidth: true
              }
            }
            RowLayout {
              Layout.fillWidth: true
              spacing: 10
              Text {
                text: "Qt"
                color: root.theme.textMuted
                font.pixelSize: root.theme.fontSmall
                Layout.preferredWidth: 84
              }
              Text {
                text: root.backend.qtVersion + "（LGPLv3，动态链接）"
                color: root.theme.text
                font.pixelSize: root.theme.fontSmall
                elide: Text.ElideRight
                Layout.fillWidth: true
              }
            }

            Repeater {
              model: root.licenseEntries
              delegate: Rectangle {
                id: licenseRow
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: 36
                radius: 8
                color: licenseMouse.containsMouse ? root.theme.hover : root.theme.field
                border.width: 1
                border.color: root.theme.border

                RowLayout {
                  anchors.fill: parent
                  anchors.leftMargin: 12
                  anchors.rightMargin: 8
                  spacing: 8

                  Text {
                    text: licenseRow.modelData.name
                    color: root.theme.text
                    font.pixelSize: root.theme.fontBody
                    font.weight: Font.Medium
                    Layout.preferredWidth: 82
                  }
                  Text {
                    text: licenseRow.modelData.detail
                    color: root.theme.textMuted
                    font.pixelSize: root.theme.fontSmall
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                  }
                  Text {
                    text: "打开"
                    color: root.theme.accent
                    font.pixelSize: root.theme.fontSmall
                  }
                  AppIcon {
                    name: "chevron-right"
                    color: root.theme.accent
                    Layout.preferredWidth: 13
                    Layout.preferredHeight: 13
                    Layout.alignment: Qt.AlignVCenter
                  }
                }
                MouseArea {
                  id: licenseMouse
                  anchors.fill: parent
                  hoverEnabled: true
                  cursorShape: Qt.PointingHandCursor
                  onClicked: root.openLicenseFile(licenseRow.modelData.file)
                }
              }
            }

            Text {
              text: "刷入、擦除、恢复、备份与重启在服务预检后直接执行，不再弹出确认框；仅 AI 操作与配方回放开始前弹出确认，高风险同样单击确认并保留风险提示。确认令牌仍绑定目标设备、分区与镜像指纹；界面不直接启动 adb/fastboot，也不包含 WebView / WebEngine"
              color: root.theme.textMuted
              font.pixelSize: root.theme.fontTiny
              wrapMode: Text.WordWrap
              lineHeight: 1.22
              Layout.fillWidth: true
            }
          }
        }
      }
    }
  }
}
