import QtQuick

QtObject {
  id: theme

  // Dark frosted-glass theme. Surfaces are translucent deep blue over the
  // static background; text is white/light blue and hairlines use
  // rgba(255,255,255,0.15).
  readonly property color primary: "#2563EB"
  readonly property color primaryPressed: "#1D4ED8"
  readonly property color primaryHover: "#3B82F6"
  readonly property color accent: "#8AB4FF"
  readonly property color primarySoft: "#338AB4FF"
  readonly property color primarySoftHover: "#4D8AB4FF"
  readonly property color primaryLine: "#668AB4FF"
  readonly property color primaryTint: "#B38AB4FF"

  readonly property color success: "#4ADE80"
  readonly property color warning: "#FBBF24"
  readonly property color error: "#F87171"
  readonly property color successSoft: "#264ADE80"
  readonly property color warningSoft: "#26FBBF24"
  readonly property color errorSoft: "#33F87171"
  readonly property color danger: "#DC2626"
  readonly property color dangerHover: "#E5484D"
  readonly property color dangerPressed: "#B91C1C"

  readonly property color text: "#F4F8FF"
  readonly property color textSecondary: "#C2D2E8"
  readonly property color textMuted: "#91A6C6"
  readonly property color textOnPrimary: "#FFFFFF"

  readonly property color backgroundFallback: "#050B16"
  readonly property color scrim: "#59040A14"
  readonly property color titlebar: "#C7081426"
  readonly property color sidebar: "#7507182F"
  readonly property color statusbar: "#D9081426"
  readonly property color card: "#6B0A1730"
  readonly property color cardStrong: "#800D2040"
  readonly property color dialog: "#F20A1220"
  readonly property color field: "#800A1730"
  readonly property color fieldDisabled: "#400A1730"
  readonly property color fieldBorder: "#26FFFFFF"
  readonly property color border: "#26FFFFFF"
  readonly property color divider: "#1FFFFFFF"
  readonly property color hover: "#1AFFFFFF"
  readonly property color overlay: "#B3050A14"
  readonly property color shadow: "#6602070F"
  readonly property color chip: "#660A1730"
  readonly property color headerSurface: "#66061122"
  readonly property color track: "#26FFFFFF"

  readonly property int radius: 8
  readonly property int controlRadius: 6
  readonly property int titleBarHeight: 44
  readonly property int statusBarHeight: 30
  readonly property int sidebarWidth: 212
  readonly property int pagePadding: 18
  readonly property int cardSpacing: 12

  readonly property int fontTitle: 20
  readonly property int fontSection: 15
  readonly property int fontBody: 12
  readonly property int fontSmall: 11
  readonly property int fontTiny: 10

  function toneColor(tone) {
    if (tone === "normal")
      return theme.success
    if (tone === "warning")
      return theme.warning
    if (tone === "error")
      return theme.error
    if (tone === "muted")
      return theme.textMuted
    if (tone === "primary")
      return theme.accent
    return theme.text
  }
}
