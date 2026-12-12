import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "ui" as Ui

BarWidget {
  id: root
  moduleName: "ogremagi.ogrewatch"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  property bool popupOpen: false
  property bool detailsExpanded: false
  property bool gameChecksExpanded: false
  property bool sysExpanded: false
  property string binPath: Qt.resolvedUrl("bin/ogrewatch").toString().replace(/^file:\/\//, "")
  readonly property string homeDir: Quickshell.env("HOME") || ""

  // Live default Omarchy coding agent & its official SVG mark (zero hardcoding!)
  property string defaultAgent: ""
  property string agentLogoSource: ""

  property string healthStatus: "loading"
  property int passCount: 0
  property int warnCount: 0
  property int failCount: 0
  property int sysPassCount: 0
  property int sysWarnCount: 0
  property int sysFailCount: 0

  property var statusData: null
  property var gameData: null
  property var doctorData: null
  property var probeData: null
  property bool copiedFlash: false
  property bool rewarming: false

  readonly property color fg: root.bar ? root.bar.foreground : Commons.Color.popups.text
  readonly property string uiFont: root.bar ? root.bar.fontFamily : Style.font.family
  property bool hasRunningGame: !!(gameData && gameData.running) || !!(statusData && statusData.game && statusData.game.running)
  readonly property bool gameFocused: (gameData && gameData.running)
    ? !!gameData.focused
    : !!(statusData && statusData.game && statusData.game.running && statusData.game.focused)
  readonly property bool activeSpillover: !!(probeData && probeData.spillover_detected && hasRunningGame && gameFocused)

  function close() {
    popupOpen = false
  }

  function sanitizeSingleLine(s) {
    if (!s) return ""
    return String(s).replace(/[<>]/g, "").replace(/[\r\n]+/g, " ").trim()
  }

  function formatGiB(mib) {
    return Commons.I18n.formatNumber((Number(mib) || 0) / 1024.0, 1)
  }

  function formatMemAuto(mib) {
    var n = Number(mib) || 0
    if (n >= 1024)
      return strings.t("game.val.gib").arg(Commons.I18n.formatNumber(n / 1024.0, 1))
    return strings.t("game.val.mib").arg(Commons.I18n.formatNumber(Math.round(n)))
  }

  function formatUptime(sec) {
    var s = Math.max(0, Math.floor(Number(sec) || 0))
    var h = Math.floor(s / 3600)
    var m = Math.floor((s % 3600) / 60)
    if (h > 0) return h + "h " + m + "m"
    if (m > 0) return m + "m"
    return s + "s"
  }

  function formatLoadLine(raw) {
    var s = sanitizeSingleLine(raw)
    if (!s) return ""
    var m = s.match(/\(([^)]+)\).*?Duration\s*=\s*([0-9.]+)/i)
    if (m) {
      return m[1].trim() + " · " + Commons.I18n.formatNumber(Number(m[2]), 1) + "s"
    }
    return s.replace(/^\[[^\]]+\]\s*/, "")
  }

  function troubleshootTooltip(gameName) {
    var gn = sanitizeSingleLine(gameName)
    var ag = sanitizeSingleLine(root.defaultAgent)
    if (gn !== "") {
      return ag !== ""
        ? strings.t("action.troubleshootGame").arg(gn).arg(ag)
        : strings.t("action.troubleshootGameDefault").arg(gn)
    }
    return ag !== ""
      ? strings.t("action.troubleshootSys").arg(ag)
      : strings.t("action.troubleshootSysDefault")
  }

  function dgpuInfo() {
    if (!statusData || !statusData.gpus) return null
    for (var i = 0; i < statusData.gpus.length; i++) {
      if (statusData.gpus[i].role === "dgpu") return statusData.gpus[i]
    }
    return statusData.gpus.length > 0 ? statusData.gpus[0] : null
  }

  function igpuInfo() {
    if (!statusData || !statusData.gpus) return null
    for (var i = 0; i < statusData.gpus.length; i++) {
      if (statusData.gpus[i].role === "igpu") return statusData.gpus[i]
    }
    return null
  }

  function resolveAgentLogo() {
    if (root.defaultAgent === "") {
      root.agentLogoSource = ""
      return
    }
    agentLogoProc.command = ["omarchy-agent-logo", root.defaultAgent]
    if (!agentLogoProc.running)
      agentLogoProc.running = true
  }

  function refreshFast() {
    if (!fastDoctorProc.running) fastDoctorProc.running = true
    if (!statusProc.running) statusProc.running = true
  }

  function refreshAll() {
    if (!statusProc.running) statusProc.running = true
    if (!gameProc.running) gameProc.running = true
    if (!probeProc.running) probeProc.running = true
    if (!doctorProc.running) doctorProc.running = true
  }

  function triggerCleanShm() {
    if (!cleanShmProc.running) cleanShmProc.running = true
  }

  function triggerRewarm() {
    if (rewarmProc.running || root.rewarming) return
    var bin = (root.statusData && root.statusData.shader_rewarm && root.statusData.shader_rewarm.bin)
              ? String(root.statusData.shader_rewarm.bin)
              : "shader-rewarm"
    rewarmProc.command = [bin, "rewarm", "--all", "--prune-old"]
    root.rewarming = true
    rewarmProc.running = true
  }

  function triggerTroubleshoot(gameId) {
    if (gameId && gameId.length > 0)
      troubleshootProc.command = [root.binPath, "troubleshoot", "--game", String(gameId)]
    else
      troubleshootProc.command = [root.binPath, "troubleshoot"]
    if (!troubleshootProc.running) {
      troubleshootProc.running = true
      root.popupOpen = false
    }
  }

  function copyAgentSnapshot() {
    if (!copyProc.running) copyProc.running = true
  }

  Component.onCompleted: refreshFast()

  onPopupOpenChanged: {
    if (popupOpen) {
      defaultAgentFile.reload()
      refreshAll()
    }
  }

  // Watch ~/.config/omarchy/defaults/agent just like omarchy.agents does
  FileView {
    id: defaultAgentFile
    path: root.homeDir !== "" ? (root.homeDir + "/.config/omarchy/defaults/agent") : ""
    watchChanges: true
    printErrors: false
    onLoaded: {
      root.defaultAgent = text().trim()
      root.resolveAgentLogo()
    }
    onLoadFailed: {
      root.defaultAgent = ""
      root.agentLogoSource = ""
    }
    onFileChanged: reload()
  }

  Process {
    id: agentLogoProc
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        var p = String(text || "").trim()
        root.agentLogoSource = p !== "" ? ("file://" + p) : ""
      }
    }
  }

  // Only polls while the popup is open — zero idle wakeups!
  Timer {
    id: popupRefreshTimer
    interval: 2500
    repeat: true
    running: root.popupOpen
    onTriggered: root.refreshAll()
  }

  Timer {
    id: copiedTimer
    interval: 1400
    repeat: false
    onTriggered: root.copiedFlash = false
  }

  Process {
    id: fastDoctorProc
    command: [root.binPath, "doctor", "--json", "--fast"]
    stdout: StdioCollector {
      onStreamFinished: {
        try {
          var d = JSON.parse(text)
          root.doctorData = d
          if (d && d.summary) {
            root.healthStatus = d.summary.status || "pass"
            root.passCount = d.summary.pass || 0
            root.warnCount = d.summary.warn || 0
            root.failCount = d.summary.fail || 0
          }
          if (d && d.system_summary) {
            root.sysPassCount = d.system_summary.pass || 0
            root.sysWarnCount = d.system_summary.warn || 0
            root.sysFailCount = d.system_summary.fail || 0
          }
        } catch (e) {}
      }
    }
  }

  Process {
    id: statusProc
    command: [root.binPath, "status", "--json"]
    stdout: StdioCollector {
      onStreamFinished: {
        try { root.statusData = JSON.parse(text) } catch (e) {}
      }
    }
  }

  Process {
    id: gameProc
    command: [root.binPath, "game", "--json"]
    stdout: StdioCollector {
      onStreamFinished: {
        try { root.gameData = JSON.parse(text) } catch (e) {}
      }
    }
  }

  Process {
    id: probeProc
    command: [root.binPath, "gpu-probe", "--json"]
    stdout: StdioCollector {
      onStreamFinished: {
        try { root.probeData = JSON.parse(text) } catch (e) {}
      }
    }
  }

  Process {
    id: doctorProc
    command: [root.binPath, "doctor", "--json"]
    stdout: StdioCollector {
      onStreamFinished: {
        try {
          var d = JSON.parse(text)
          root.doctorData = d
          if (d && d.summary) {
            root.healthStatus = d.summary.status || "pass"
            root.passCount = d.summary.pass || 0
            root.warnCount = d.summary.warn || 0
            root.failCount = d.summary.fail || 0
          }
          if (d && d.system_summary) {
            root.sysPassCount = d.system_summary.pass || 0
            root.sysWarnCount = d.system_summary.warn || 0
            root.sysFailCount = d.system_summary.fail || 0
          }
        } catch (e) {}
      }
    }
  }

  Process {
    id: cleanShmProc
    command: [root.binPath, "clean-shm", "--json"]
    onExited: root.refreshAll()
  }

  Process {
    id: rewarmProc
    command: ["shader-rewarm", "rewarm", "--all", "--prune-old"]
    onExited: {
      root.rewarming = false
      root.refreshAll()
    }
  }

  Process {
    id: troubleshootProc
    command: [root.binPath, "troubleshoot"]
  }

  Process {
    id: copyProc
    command: [
      "/bin/sh", "-c",
      "printf '{\"status\":%s,\"game\":%s,\"gpu_probe\":%s,\"doctor\":%s}\\n' \"$($1 status --json)\" \"$($1 game --json)\" \"$($1 gpu-probe --json 2>/dev/null || echo '{\"available\":false}')\" \"$($1 doctor --json)\" | wl-copy",
      "--", root.binPath
    ]
    onExited: function(code) {
      if (code === 0) {
        root.copiedFlash = true
        copiedTimer.restart()
      }
    }
  }

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: {
      if (root.healthStatus === "fail" || root.activeSpillover)
        return "\u{F0026}"
      if (root.hasRunningGame)
        return "\u{F0297}"
      if (root.healthStatus === "warn")
        return "\u{F0208}"
      return "\u{F0297}"
    }
    active: root.healthStatus === "fail" || root.activeSpillover
    tooltipText: {
      if (root.hasRunningGame) {
        var g = (root.gameData && root.gameData.running) ? root.gameData : root.statusData.game
        var vramM = (g.vram && g.vram.dgpu_mib !== undefined) ? g.vram.dgpu_mib : (g.dgpu_mib || 0)
        return strings.t("tooltip.game")
          .arg(root.sanitizeSingleLine(g.name || g.class || "Game"))
          .arg(Commons.I18n.formatNumber(vramM))
      }
      if (root.healthStatus === "fail")
        return strings.tn("tooltip.fail", root.failCount).arg(Commons.I18n.formatNumber(root.failCount))
      if (root.healthStatus === "warn")
        return strings.tn("tooltip.warn", root.warnCount).arg(Commons.I18n.formatNumber(root.warnCount))
      return strings.t("tooltip.ok")
    }
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.refreshFast()
      } else {
        root.popupOpen = !root.popupOpen
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(372))
    contentHeight: popup.fittedContentHeight(contentCol.implicitHeight)

    ColumnLayout {
      id: contentCol
      width: parent.width
      spacing: Style.space(12)

      // ================= HEADER =================
      RowLayout {
        Layout.fillWidth: true
        spacing: Style.space(8)

        Ui.PlainText {
          text: "\u{F0208} " + strings.t("title")
          font.pixelSize: Style.font.subtitle
          font.bold: true
          Layout.fillWidth: true
        }

        Rectangle {
          radius: Style.space(6)
          color: (root.healthStatus === "fail" || root.activeSpillover)
                 ? Commons.Color.urgent
                 : (root.healthStatus === "warn" ? Qt.rgba(0.95, 0.72, 0.25, 0.22)
                 : (root.hasRunningGame ? Qt.rgba(0.35, 0.72, 1.0, 0.20)
                 : Qt.rgba(0.35, 0.85, 0.55, 0.18)))
          implicitWidth: badgeText.implicitWidth + Style.space(12)
          implicitHeight: badgeText.implicitHeight + Style.space(4)

          Ui.PlainText {
            id: badgeText
            anchors.centerIn: parent
            font.pixelSize: Style.font.caption
            font.bold: true
            text: (root.healthStatus === "fail" || root.activeSpillover)
                  ? strings.t("status.fail")
                  : (root.healthStatus === "warn" ? strings.t("status.warn")
                  : (root.hasRunningGame ? strings.t("status.playing")
                  : (root.healthStatus === "pass" ? strings.t("status.pass")
                  : strings.t("status.loading"))))
          }
        }
      }

      // ================= CLEAN RUNNING GAME CARD =================
      Rectangle {
        id: liveGameCard
        property var g: (root.gameData && root.gameData.running) ? root.gameData : null
        property int gameVram: (g && g.vram) ? (g.vram.dgpu_mib || 0) : 0
        property int peakVram: (g && g.vram) ? (g.vram.peak_dgpu_mib || 0) : 0
        property int totalVram: (root.probeData && root.probeData.available)
                                ? Math.max(1, root.probeData.fb_total_mib || 1)
                                : (root.dgpuInfo() ? Math.max(1, root.dgpuInfo().vram_total_mib || 1) : 1)
        property int usedTotalVram: (root.probeData && root.probeData.available)
                                    ? (root.probeData.fb_used_mib || 0)
                                    : (root.dgpuInfo() ? (root.dgpuInfo().vram_used_mib || 0) : 0)
        property int gameVramPct: Math.round((gameVram * 100) / totalVram)
        property int vramPct: Math.round((usedTotalVram * 100) / totalVram)
        property bool spillover: root.activeSpillover
        property int gameSwapMib: (g && g.memory) ? (g.memory.swap_mib || 0) : 0
        property bool swapPressure: gameSwapMib >= 4096 || (gameSwapMib >= 512 && root.statusData && ((root.statusData.psi && root.statusData.psi.mem_avg10 >= 1.0) || (root.statusData.memory && root.statusData.memory.avail_mib < 1536)))

        visible: g !== null
        Layout.fillWidth: true
        radius: Style.space(8)
        color: spillover ? Qt.rgba(0.95, 0.25, 0.25, 0.16) : Qt.rgba(1, 1, 1, 0.05)
        border.width: 1
        border.color: spillover ? Commons.Color.urgent : Qt.rgba(1, 1, 1, 0.10)
        implicitHeight: liveGameCol.implicitHeight + Style.space(20)

        ColumnLayout {
          id: liveGameCol
          anchors.fill: parent
          anchors.margins: Style.space(10)
          spacing: Style.space(8)

          // Row 1: Game title + subtitle on left, native Omarchy Agent PanelActionButton on right
          RowLayout {
            Layout.fillWidth: true
            spacing: Style.space(8)

            ColumnLayout {
              Layout.fillWidth: true
              spacing: Style.space(2)

              Ui.PlainText {
                font.bold: true
                font.pixelSize: Style.font.body
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: liveGameCard.g ? root.sanitizeSingleLine(liveGameCard.g.name) : ""
              }

              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.65
                elide: Text.ElideRight
                Layout.fillWidth: true
                text: liveGameCard.g && liveGameCard.g.stack
                  ? strings.t("game.subtitle")
                      .arg(root.sanitizeSingleLine(liveGameCard.g.stack.runtime))
                      .arg(root.sanitizeSingleLine(liveGameCard.g.stack.display))
                      .arg(root.sanitizeSingleLine(liveGameCard.g.stack.api))
                      .arg(root.formatUptime(liveGameCard.g.uptime_sec))
                  : ""
              }
            }

            // Native Omarchy AI Agent icon button (matches omarchy.agents PanelActionButton!)
            PanelActionButton {
              outlined: true
              size: Style.space(28)
              fontSize: Style.font.icon
              iconSource: root.agentLogoSource
              iconText: "\u{F16A3}"
              foreground: root.fg
              fontFamily: root.uiFont
              tooltipText: root.troubleshootTooltip(liveGameCard.g ? liveGameCard.g.name : "")
              onClicked: root.triggerTroubleshoot(liveGameCard.g && liveGameCard.g.profile ? liveGameCard.g.profile.id : "")
            }
          }

          // Row 2: Clean VRAM progress bar
          ColumnLayout {
            Layout.fillWidth: true
            spacing: Style.space(4)

            RowLayout {
              Layout.fillWidth: true
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.7
                text: strings.t("game.vramLabel")
                Layout.fillWidth: true
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                font.bold: true
                color: liveGameCard.spillover || liveGameCard.vramPct >= 84
                       ? Commons.Color.urgent : Commons.Color.popups.text
                text: strings.t("game.vramValue")
                  .arg(root.formatGiB(liveGameCard.gameVram))
                  .arg(root.formatGiB(liveGameCard.totalVram))
                  .arg(Commons.I18n.formatNumber(liveGameCard.gameVramPct))
              }
            }

            Rectangle {
              Layout.fillWidth: true
              height: Style.space(6)
              radius: Style.space(3)
              color: Qt.rgba(1, 1, 1, 0.12)

              Rectangle {
                height: parent.height
                radius: parent.radius
                width: Math.max(Style.space(4), parent.width * Math.min(1, liveGameCard.gameVram / liveGameCard.totalVram))
                color: liveGameCard.spillover || liveGameCard.vramPct >= 84
                       ? Commons.Color.urgent
                       : Commons.Color.accent
                Behavior on width {
                  NumberAnimation { duration: Style.duration(180); easing.type: Easing.OutCubic }
                }
              }
            }
          }

          // Row 3: Calm 3-column live vital strip (GPU | RAM | PCIe)
          RowLayout {
            Layout.fillWidth: true
            spacing: Style.space(10)

            ColumnLayout {
              visible: !!(root.probeData && root.probeData.available)
              Layout.fillWidth: true
              spacing: Style.space(1)
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.55
                text: strings.t("game.stat.gpu")
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                font.bold: true
                elide: Text.ElideRight
                Layout.fillWidth: true
                text: root.probeData && root.probeData.available
                  ? strings.t("game.stat.gpuVal")
                      .arg(Commons.I18n.formatNumber(root.probeData.pclk_mhz))
                      .arg(Commons.I18n.formatNumber(root.probeData.temp_c))
                  : ""
              }
            }

            ColumnLayout {
              visible: !!(liveGameCard.g && liveGameCard.g.memory)
              Layout.fillWidth: true
              spacing: Style.space(1)
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.55
                text: strings.t("game.stat.ram")
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                font.bold: true
                elide: Text.ElideRight
                Layout.fillWidth: true
                color: liveGameCard.swapPressure ? "#f2b84b" : Commons.Color.popups.text
                text: liveGameCard.g && liveGameCard.g.memory
                  ? strings.t("game.stat.ramVal").arg(root.formatGiB(liveGameCard.g.memory.rss_mib || 0))
                  : ""
              }
            }

            ColumnLayout {
              visible: !!(root.probeData && root.probeData.available)
              spacing: Style.space(1)
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.55
                text: strings.t("game.stat.pcie")
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                font.bold: true
                color: liveGameCard.spillover ? Commons.Color.urgent : "#5cd68d"
                text: root.probeData && root.probeData.available
                  ? (liveGameCard.spillover
                     ? strings.t("game.stat.spillover").arg(Commons.I18n.formatNumber(root.probeData.rxpci_mb_s))
                     : strings.t("game.stat.pcieVal").arg(Commons.I18n.formatNumber(root.probeData.rxpci_mb_s)))
                  : ""
              }
            }
          }

          // Optional progressive disclosure for deep live telemetry (collapsed by default)
          Ui.PlainText {
            font.pixelSize: Style.font.caption
            opacity: 0.6
            Layout.topMargin: Style.space(2)
            text: (root.detailsExpanded ? "\u{F0140} " : "\u{F0142} ") + strings.t("game.details")
            MouseArea {
              anchors.fill: parent
              cursorShape: Qt.PointingHandCursor
              onClicked: root.detailsExpanded = !root.detailsExpanded
            }
          }

          ColumnLayout {
            visible: root.detailsExpanded
            Layout.fillWidth: true
            spacing: Style.space(8)

            Rectangle {
              Layout.fillWidth: true
              height: 1
              color: Qt.rgba(1, 1, 1, 0.08)
            }

            GridLayout {
              Layout.fillWidth: true
              columns: 2
              columnSpacing: Style.space(16)
              rowSpacing: Style.space(6)

              // Game VRAM | Peak VRAM
              RowLayout {
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.gameVram")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: strings.t("game.val.gib").arg(root.formatGiB(liveGameCard.gameVram))
                }
              }

              RowLayout {
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.peakVram")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: strings.t("game.val.gib").arg(root.formatGiB(liveGameCard.peakVram))
                }
              }

              // Power | GPU Load
              RowLayout {
                visible: !!(root.probeData && root.probeData.available)
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.power")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: root.probeData && root.probeData.available
                    ? strings.t("game.val.watts").arg(Commons.I18n.formatNumber(root.probeData.power_w || 0, 0))
                    : ""
                }
              }

              RowLayout {
                visible: !!(root.probeData && root.probeData.available)
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.gpuLoad")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: root.probeData && root.probeData.available
                    ? strings.t("game.val.pct").arg(Commons.I18n.formatNumber(root.probeData.sm_pct || 0))
                    : ""
                }
              }

              // BAR1 | Swap
              RowLayout {
                visible: !!(root.probeData && root.probeData.available)
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.bar1")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: root.probeData && root.probeData.available
                    ? strings.t("game.val.mib").arg(Commons.I18n.formatNumber(root.probeData.bar1_mib || 0))
                    : ""
                }
              }

              RowLayout {
                visible: !!(liveGameCard.g && liveGameCard.g.memory)
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.swap")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  color: liveGameCard.swapPressure ? "#f2b84b" : Commons.Color.popups.text
                  text: strings.t("game.val.mib").arg(Commons.I18n.formatNumber(liveGameCard.gameSwapMib))
                }
              }

              // Disk Read | PID
              RowLayout {
                visible: !!(liveGameCard.g && liveGameCard.g.memory)
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.diskRead")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: liveGameCard.g && liveGameCard.g.memory
                    ? strings.t("game.val.gib").arg(root.formatGiB(liveGameCard.g.memory.read_mib || 0))
                    : ""
                }
              }

              RowLayout {
                Layout.fillWidth: true
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.58
                  text: strings.t("game.detail.pid")
                  Layout.fillWidth: true
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  text: liveGameCard.g ? String(liveGameCard.g.pid || 0) : ""
                }
              }
            }

            // Clean Last Load row
            RowLayout {
              visible: !!(liveGameCard.g && liveGameCard.g.log && liveGameCard.g.log.last_load)
              Layout.fillWidth: true
              spacing: Style.space(8)

              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.58
                text: strings.t("game.detail.lastLoad")
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
                text: liveGameCard.g && liveGameCard.g.log
                  ? root.formatLoadLine(liveGameCard.g.log.last_load)
                  : ""
              }
              Ui.PlainText {
                visible: !!(liveGameCard.g && liveGameCard.g.log && (liveGameCard.g.log.error_count || 0) > 0)
                font.pixelSize: Style.font.caption
                font.bold: true
                color: Commons.Color.urgent
                text: liveGameCard.g && liveGameCard.g.log
                  ? strings.t("game.val.errBadge").arg(Commons.I18n.formatNumber(liveGameCard.g.log.error_count || 0))
                  : ""
              }
            }
          }

          // Per-game checklist unified inside the game card (collapsible, warns/fails auto-shown)
          ColumnLayout {
            id: gameChecksSection
            property var cl: (liveGameCard.g && liveGameCard.g.checklist) ? liveGameCard.g.checklist : null
            property int gPass: (cl && cl.summary) ? (cl.summary.pass || 0) : 0
            property int gWarn: (cl && cl.summary) ? (cl.summary.warn || 0) : 0
            property int gFail: (cl && cl.summary) ? (cl.summary.fail || 0) : 0
            property int gTotal: gPass + gWarn + gFail

            visible: cl !== null && gTotal > 0
            Layout.fillWidth: true
            Layout.topMargin: Style.space(2)
            spacing: Style.space(6)

            Rectangle {
              Layout.fillWidth: true
              height: 1
              color: Qt.rgba(1, 1, 1, 0.08)
            }

            RowLayout {
              Layout.fillWidth: true
              spacing: Style.space(6)

              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.72
                Layout.fillWidth: true
                text: (root.gameChecksExpanded ? "\u{F0140} " : "\u{F0142} ") + strings.t("game.checks")
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: root.gameChecksExpanded = !root.gameChecksExpanded
                }
              }

              Ui.PlainText {
                font.pixelSize: Style.font.caption
                color: gameChecksSection.gFail > 0 ? Commons.Color.urgent
                     : (gameChecksSection.gWarn > 0 ? "#f2b84b" : "#5cd68d")
                text: (gameChecksSection.gWarn === 0 && gameChecksSection.gFail === 0)
                  ? strings.t("checks.allPass")
                      .arg(Commons.I18n.formatNumber(gameChecksSection.gPass))
                      .arg(Commons.I18n.formatNumber(gameChecksSection.gTotal))
                  : strings.t("checks.issues")
                      .arg(Commons.I18n.formatNumber(gameChecksSection.gPass))
                      .arg(Commons.I18n.formatNumber(gameChecksSection.gWarn))
                      .arg(Commons.I18n.formatNumber(gameChecksSection.gFail))
              }
            }

            Repeater {
              model: (gameChecksSection.cl && gameChecksSection.cl.checks) ? gameChecksSection.cl.checks : []
              delegate: ColumnLayout {
                required property var modelData
                visible: root.gameChecksExpanded || modelData.status !== "pass"
                Layout.fillWidth: true
                spacing: Style.space(1)

                RowLayout {
                  Layout.fillWidth: true
                  spacing: Style.space(6)
                  Ui.PlainText {
                    font.pixelSize: Style.font.caption
                    color: modelData.status === "fail" ? Commons.Color.urgent
                         : (modelData.status === "warn" ? "#f2b84b" : "#5cd68d")
                    text: modelData.status === "pass" ? "\u{F05E0}" : "\u{F0026}"
                  }
                  Ui.PlainText {
                    font.pixelSize: Style.font.caption
                    font.bold: modelData.status !== "pass"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: root.sanitizeSingleLine(modelData.title)
                  }
                }
                Ui.PlainText {
                  visible: modelData.status !== "pass" && !!modelData.detail
                  Layout.fillWidth: true
                  Layout.leftMargin: Style.space(16)
                  font.pixelSize: Style.font.caption
                  opacity: 0.78
                  wrapMode: Text.Wrap
                  text: root.sanitizeSingleLine(modelData.detail)
                }
              }
            }
          }

          Ui.PlainText {
            visible: !!(liveGameCard.g && (!liveGameCard.g.profile || !liveGameCard.g.profile.registered))
            font.pixelSize: Style.font.caption
            opacity: 0.6
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            text: liveGameCard.g
              ? strings.t("game.noProfile").arg(root.sanitizeSingleLine(liveGameCard.g.appid || liveGameCard.g.class || "game"))
              : ""
          }
        }
      }

      // ================= IDLE REGISTERED GAMES (PRE-FLIGHT) =================
      ColumnLayout {
        visible: !root.hasRunningGame && !!(root.statusData && root.statusData.profiles && root.statusData.profiles.length > 0)
        Layout.fillWidth: true
        spacing: Style.space(5)

        Ui.PlainText {
          text: strings.t("section.registeredGames")
          font.pixelSize: Style.font.caption
          font.bold: true
          opacity: 0.7
        }

        Repeater {
          model: (root.statusData && root.statusData.profiles) ? root.statusData.profiles : []
          delegate: Rectangle {
            required property var modelData
            Layout.fillWidth: true
            radius: Style.space(6)
            color: Qt.rgba(1, 1, 1, 0.05)
            implicitHeight: profRow.implicitHeight + Style.space(12)

            RowLayout {
              id: profRow
              anchors.fill: parent
              anchors.margins: Style.space(6)
              spacing: Style.space(8)

              Ui.PlainText {
                font.pixelSize: Style.font.caption
                color: modelData.fail > 0 ? Commons.Color.urgent
                     : (modelData.warn > 0 ? "#f2b84b" : "#5cd68d")
                text: (modelData.fail > 0 || modelData.warn > 0) ? "\u{F0026}" : "\u{F05E0}"
              }

              ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Ui.PlainText {
                  font.bold: true
                  font.pixelSize: Style.font.caption
                  elide: Text.ElideRight
                  Layout.fillWidth: true
                  text: root.sanitizeSingleLine(modelData.name)
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.7
                  text: (modelData.warn === 0 && modelData.fail === 0)
                    ? strings.t("profile.ready").arg(Commons.I18n.formatNumber(modelData.pass))
                    : strings.t("profile.issues")
                        .arg(Commons.I18n.formatNumber(modelData.pass))
                        .arg(Commons.I18n.formatNumber(modelData.warn))
                        .arg(Commons.I18n.formatNumber(modelData.fail))
                }
              }

              PanelActionButton {
                outlined: true
                size: Style.space(24)
                fontSize: Style.font.icon
                iconSource: root.agentLogoSource
                iconText: "\u{F16A3}"
                foreground: root.fg
                fontFamily: root.uiFont
                tooltipText: root.troubleshootTooltip(modelData.name)
                onClicked: root.triggerTroubleshoot(modelData.id)
              }
            }
          }
        }
      }

      // ================= TWO-HEADED GPU CARDS (dGPU + iGPU) =================
      ColumnLayout {
        Layout.fillWidth: true
        spacing: Style.space(5)

        // dGPU Card (always visible alongside iGPU)
        Rectangle {
          id: dgpuCard
          property var gpu: root.dgpuInfo()
          property int usedMib: (root.probeData && root.probeData.available)
                                ? (root.probeData.fb_used_mib || 0)
                                : (gpu ? (gpu.vram_used_mib || 0) : 0)
          property int totalMib: (root.probeData && root.probeData.available)
                                 ? Math.max(1, root.probeData.fb_total_mib || 1)
                                 : (gpu ? Math.max(1, gpu.vram_total_mib || 1) : 1)
          property real ratio: Math.max(0, Math.min(1, usedMib / totalMib))
          property bool spillover: root.activeSpillover

          visible: gpu !== null
          Layout.fillWidth: true
          radius: Style.space(6)
          color: Qt.rgba(1, 1, 1, 0.04)
          implicitHeight: dgpuCol.implicitHeight + Style.space(10)

          ColumnLayout {
            id: dgpuCol
            anchors.fill: parent
            anchors.margins: Style.space(5)
            spacing: Style.space(3)

            RowLayout {
              Layout.fillWidth: true
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.75
                text: dgpuCard.gpu ? strings.t("gpu.dgpu").arg(dgpuCard.gpu.vendor.toUpperCase()) : ""
                Layout.fillWidth: true
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.8
                color: dgpuCard.spillover || dgpuCard.ratio >= 0.84 ? Commons.Color.urgent : Commons.Color.popups.text
                text: strings.t("gpu.vram")
                  .arg(Commons.I18n.formatNumber(dgpuCard.usedMib))
                  .arg(Commons.I18n.formatNumber(dgpuCard.totalMib))
              }
            }
            Rectangle {
              Layout.fillWidth: true
              height: Style.space(4)
              radius: Style.space(2)
              color: Qt.rgba(1, 1, 1, 0.10)
              Rectangle {
                height: parent.height
                radius: parent.radius
                width: Math.max(Style.space(4), parent.width * dgpuCard.ratio)
                color: dgpuCard.spillover || dgpuCard.ratio >= 0.84 ? Commons.Color.urgent : Commons.Color.accent
                Behavior on width { NumberAnimation { duration: Style.duration(180); easing.type: Easing.OutCubic } }
              }
            }
          }
        }

        // Compact iGPU desktop offload row
        Rectangle {
          id: igpuCard
          property var gpu: root.igpuInfo()
          property int usedMib: gpu ? (gpu.vram_used_mib || 0) : 0
          property int totalMib: gpu ? Math.max(1, gpu.vram_total_mib || 1) : 1
          property real ratio: Math.max(0, Math.min(1, usedMib / totalMib))

          visible: gpu !== null
          Layout.fillWidth: true
          radius: Style.space(6)
          color: Qt.rgba(1, 1, 1, 0.04)
          implicitHeight: igpuCol.implicitHeight + Style.space(10)

          ColumnLayout {
            id: igpuCol
            anchors.fill: parent
            anchors.margins: Style.space(5)
            spacing: Style.space(3)

            RowLayout {
              Layout.fillWidth: true
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.75
                text: igpuCard.gpu ? strings.t("gpu.igpu").arg(igpuCard.gpu.vendor.toUpperCase()) : ""
                Layout.fillWidth: true
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                opacity: 0.8
                text: igpuCard.gpu
                  ? strings.t("gpu.vram")
                      .arg(Commons.I18n.formatNumber(igpuCard.usedMib))
                      .arg(Commons.I18n.formatNumber(igpuCard.totalMib))
                    + " · " + strings.t("gpu.gtt").arg(Commons.I18n.formatNumber(igpuCard.gpu.gtt_used_mib || 0))
                  : ""
              }
            }
            Rectangle {
              Layout.fillWidth: true
              height: Style.space(4)
              radius: Style.space(2)
              color: Qt.rgba(1, 1, 1, 0.10)
              Rectangle {
                height: parent.height
                radius: parent.radius
                width: Math.max(Style.space(4), parent.width * igpuCard.ratio)
                color: "#5cd68d"
                Behavior on width { NumberAnimation { duration: Style.duration(180); easing.type: Easing.OutCubic } }
              }
            }
          }
        }
      }

      // ================= SYSTEM HEALTH (COLLAPSIBLE, WARNS/FAILS AUTO-SHOWN) =================
      ColumnLayout {
        visible: root.statusData !== null
        Layout.fillWidth: true
        spacing: Style.space(4)

        RowLayout {
          Layout.fillWidth: true
          spacing: Style.space(6)

          Ui.PlainText {
            font.pixelSize: Style.font.caption
            font.bold: true
            opacity: 0.8
            text: (root.sysExpanded ? "\u{F0140} " : "\u{F0142} ") + strings.t("section.system")
            Layout.fillWidth: true
            MouseArea {
              anchors.fill: parent
              cursorShape: Qt.PointingHandCursor
              onClicked: root.sysExpanded = !root.sysExpanded
            }
          }

          Ui.PlainText {
            font.pixelSize: Style.font.caption
            color: root.sysFailCount > 0 ? Commons.Color.urgent
                 : (root.sysWarnCount > 0 ? "#f2b84b" : "#5cd68d")
            text: (root.sysWarnCount === 0 && root.sysFailCount === 0)
              ? strings.t("checks.allPass")
                  .arg(Commons.I18n.formatNumber(root.sysPassCount))
                  .arg(Commons.I18n.formatNumber(root.sysPassCount))
              : strings.t("checks.issues")
                  .arg(Commons.I18n.formatNumber(root.sysPassCount))
                  .arg(Commons.I18n.formatNumber(root.sysWarnCount))
                  .arg(Commons.I18n.formatNumber(root.sysFailCount))
          }
        }

        // Clean breathable system metrics card (2 rows x 3 columns, zero cramping/truncation)
        Rectangle {
          id: sysStatsCard
          visible: (root.sysExpanded || !root.hasRunningGame) && !!(root.statusData && root.statusData.memory && root.statusData.psi)
          Layout.fillWidth: true
          Layout.topMargin: Style.space(2)
          Layout.bottomMargin: Style.space(2)
          radius: Style.space(6)
          color: Qt.rgba(1, 1, 1, 0.04)
          implicitHeight: sysStatsCol.implicitHeight + Style.space(16)

          ColumnLayout {
            id: sysStatsCol
            anchors.fill: parent
            anchors.margins: Style.space(8)
            spacing: Style.space(8)

            // Row 1: RAM Free | Swap Used | Thermals
            RowLayout {
              Layout.fillWidth: true
              spacing: Style.space(10)

              ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.ramFree")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.memory && root.statusData.memory.avail_mib < 1536)
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.memory
                    ? strings.t("sys.val.ramFree")
                        .arg(root.formatGiB(root.statusData.memory.avail_mib))
                        .arg(root.formatGiB(root.statusData.memory.total_mib))
                    : ""
                }
              }

              ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.swap")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.memory && (root.statusData.memory.swap_used_mib || 0) >= 2048)
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.memory
                    ? root.formatMemAuto(root.statusData.memory.swap_used_mib || 0)
                    : ""
                }
              }

              ColumnLayout {
                visible: !!(root.statusData && root.statusData.thermal && (root.statusData.thermal.cpu_c > 0 || root.statusData.thermal.acpi_c > 0))
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.temp")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.thermal && (root.statusData.thermal.cpu_c >= 90 || root.statusData.thermal.acpi_c >= 80))
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.thermal
                    ? strings.t("sys.val.temp")
                        .arg(Commons.I18n.formatNumber(root.statusData.thermal.cpu_c || 0))
                        .arg(Commons.I18n.formatNumber(root.statusData.thermal.acpi_c || 0))
                    : ""
                }
              }
            }

            Rectangle {
              Layout.fillWidth: true
              height: 1
              color: Qt.rgba(1, 1, 1, 0.06)
            }

            // Row 2: PSI Stalls (CPU | Memory | IO)
            RowLayout {
              Layout.fillWidth: true
              spacing: Style.space(10)

              ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.psiCpu")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.psi && (root.statusData.psi.cpu_avg10 || 0) >= 10.0)
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.psi
                    ? strings.t("game.val.pct").arg(Commons.I18n.formatNumber(root.statusData.psi.cpu_avg10 || 0, 1))
                    : ""
                }
              }

              ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.psiMem")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.psi && (root.statusData.psi.mem_avg10 || 0) >= 5.0)
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.psi
                    ? strings.t("game.val.pct").arg(Commons.I18n.formatNumber(root.statusData.psi.mem_avg10 || 0, 1))
                    : ""
                }
              }

              ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Style.space(2)
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  opacity: 0.55
                  text: strings.t("sys.label.psiIo")
                }
                Ui.PlainText {
                  font.pixelSize: Style.font.caption
                  font.bold: true
                  color: (root.statusData && root.statusData.psi && (root.statusData.psi.io_avg10 || 0) >= 10.0)
                         ? "#f2b84b" : Commons.Color.popups.text
                  text: root.statusData && root.statusData.psi
                    ? strings.t("game.val.pct").arg(Commons.I18n.formatNumber(root.statusData.psi.io_avg10 || 0, 1))
                    : ""
                }
              }
            }
          }
        }

        Repeater {
          model: (root.doctorData && root.doctorData.checks) ? root.doctorData.checks : []
          delegate: ColumnLayout {
            required property var modelData
            visible: root.sysExpanded || modelData.status !== "pass"
            Layout.fillWidth: true
            spacing: Style.space(1)

            RowLayout {
              Layout.fillWidth: true
              spacing: Style.space(6)
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                color: modelData.status === "fail" ? Commons.Color.urgent
                     : (modelData.status === "warn" ? "#f2b84b" : "#5cd68d")
                text: modelData.status === "pass" ? "\u{F05E0}" : "\u{F0026}"
              }
              Ui.PlainText {
                font.pixelSize: Style.font.caption
                font.bold: modelData.status !== "pass"
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: root.sanitizeSingleLine(modelData.title)
              }
            }
            Ui.PlainText {
              visible: modelData.status !== "pass" && !!modelData.detail
              Layout.fillWidth: true
              Layout.leftMargin: Style.space(16)
              font.pixelSize: Style.font.caption
              opacity: 0.78
              wrapMode: Text.Wrap
              text: root.sanitizeSingleLine(modelData.detail)
            }
          }
        }
      }

      // ================= CLEAN FOOTER ACTIONS =================
      RowLayout {
        Layout.fillWidth: true
        spacing: Style.space(6)

        PanelActionButton {
          outlined: true
          iconText: "\u{F0450}"
          foreground: root.fg
          fontFamily: root.uiFont
          tooltipText: strings.t("action.refresh")
          onClicked: root.refreshAll()
        }

        Rectangle {
          visible: !!(root.statusData && root.statusData.shm_orphans && root.statusData.shm_orphans.count > 0)
          radius: Style.space(6)
          color: shmArea.containsMouse ? Qt.rgba(0.95, 0.72, 0.25, 0.32) : Qt.rgba(0.95, 0.72, 0.25, 0.20)
          implicitWidth: shmLbl.implicitWidth + Style.space(10)
          implicitHeight: shmLbl.implicitHeight + Style.space(6)
          Ui.PlainText {
            id: shmLbl
            anchors.centerIn: parent
            font.pixelSize: Style.font.caption
            font.bold: true
            text: "\u{F00E2} " + strings.t("action.cleanShm").arg(
              Commons.I18n.formatNumber(root.statusData && root.statusData.shm_orphans ? root.statusData.shm_orphans.mib : 0)
            )
          }
          MouseArea {
            id: shmArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.triggerCleanShm()
          }
        }

        Rectangle {
          property int needRewarm: (root.statusData && root.statusData.shader_rewarm && root.statusData.shader_rewarm.available)
                                   ? ((root.statusData.shader_rewarm.stale || 0) + (root.statusData.shader_rewarm.unwarmed || 0))
                                   : 0
          visible: root.rewarming || (needRewarm > 0 && !root.hasRunningGame)
          radius: Style.space(6)
          color: root.rewarming
                 ? Qt.rgba(0.35, 0.72, 1.0, 0.22)
                 : (rewarmArea.containsMouse ? Qt.rgba(0.95, 0.72, 0.25, 0.32) : Qt.rgba(0.95, 0.72, 0.25, 0.20))
          implicitWidth: rewarmLbl.implicitWidth + Style.space(10)
          implicitHeight: rewarmLbl.implicitHeight + Style.space(6)
          Ui.PlainText {
            id: rewarmLbl
            anchors.centerIn: parent
            font.pixelSize: Style.font.caption
            font.bold: true
            text: root.rewarming
                  ? ("\u{F0238} " + strings.t("action.rewarming"))
                  : ("\u{F0238} " + strings.t("action.rewarm").arg(Commons.I18n.formatNumber(parent.needRewarm)))
          }
          MouseArea {
            id: rewarmArea
            anchors.fill: parent
            hoverEnabled: true
            enabled: !root.rewarming
            cursorShape: root.rewarming ? Qt.BusyCursor : Qt.PointingHandCursor
            onClicked: root.triggerRewarm()
          }
        }

        Item { Layout.fillWidth: true }

        PanelActionButton {
          visible: !root.hasRunningGame
          outlined: true
          iconSource: root.agentLogoSource
          iconText: "\u{F16A3}"
          foreground: root.fg
          fontFamily: root.uiFont
          tooltipText: root.troubleshootTooltip("")
          onClicked: root.triggerTroubleshoot("")
        }

        PanelActionButton {
          outlined: true
          iconText: root.copiedFlash ? "\u{F05E0}" : "\u{F018F}"
          foreground: root.copiedFlash ? "#5cd68d" : root.fg
          fontFamily: root.uiFont
          tooltipText: root.copiedFlash ? strings.t("action.copied") : strings.t("action.copyJson")
          onClicked: root.copyAgentSnapshot()
        }
      }
    }
  }
}
