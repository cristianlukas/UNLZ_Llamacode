import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LlamaCode 1.0

// Sección "chatSection" de Configuración, extraída de SettingsPage.qml (antes
// 3.500 líneas en un solo archivo). La visibilidad la decide la página.
ColumnLayout {
    id: section
    Layout.fillWidth: true
    spacing: 10

    function roleDeviceIndex(device) {
        const devices = ["auto", "cpu", "gpu0", "gpu1", "split"]
        const index = devices.indexOf(String(device || "auto"))
        return index >= 0 ? index : 0
    }

    function gpuTelemetrySummary(stats) {
        const gpus = stats && stats.gpus ? stats.gpus : []
        if (!gpus.length)
            return "Sin telemetría NVIDIA reciente: se aceptan roles CPU y los roles GPU quedan en espera o se rechazan."
        const rows = []
        for (let i = 0; i < gpus.length; ++i) {
            const gpu = gpus[i]
            let row = "GPU " + gpu.index + " · " + gpu.name + " · "
                + Math.round(gpu.freeMb) + " MiB libres"
            if (Number(gpu.util) >= 0) row += " · " + Math.round(gpu.util) + "% uso"
            if (Number(gpu.tempC) >= 0) row += " · " + Math.round(gpu.tempC) + " °C"
            rows.push(row)
        }
        return rows.join("\n")
    }

    Text {
        text: (App.langV, App.l("settings.sec.chat")).toUpperCase()
        color: Theme.accent
        font.pixelSize: 11
        font.bold: true
    }

    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: Theme.borderColor
        radius: 10
        implicitHeight: mermaidInner.implicitHeight + 32

        RowLayout {
            id: mermaidInner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    text: "Diagramas Mermaid"
                    color: Theme.textPrimary
                    font.pixelSize: 14
                    font.bold: true
                }
                Text {
                    text: Mermaid.available
                        ? "Renderiza bloques ```mermaid del chat como imagen."
                        : "Requiere mermaid-cli (npm i -g @mermaid-js/mermaid-cli)."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            LcSwitch {
                checked: App.mermaidEnabled
                enabled: Mermaid.available
                onToggled: App.mermaidEnabled = checked
            }
        }
    }

    // La afinidad del rol debe coincidir con el endpoint local ya iniciado.
    // El scheduler la reserva lógicamente; no migra ni relanza modelos.
    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: Theme.borderColor
        radius: 10
        implicitHeight: modelRolesInner.implicitHeight + 32

        ColumnLayout {
            id: modelRolesInner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 10

            Text {
                text: "Distribución de inferencia local · INGI-Charla"
                color: Theme.textPrimary
                font.pixelSize: 14
                font.bold: true
            }
            Text {
                text: "Asigná cada rol a CPU, GPU 0 o GPU 1 según dónde corre su endpoint local. "
                    + "Auto reserva CPU de forma conservadora; GPU 0 + GPU 1 reserva ambas. "
                    + "Configurá el nombre del modelo y su endpoint HTTP loopback. La afinidad no inicia "
                    + "servidores ni cambia la configuración CUDA; al despachar sólo se acepta una IP loopback literal."
                color: Theme.textMuted
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Text {
                text: "La cola requiere telemetría NVIDIA reciente y respeta VRAM libre mínima, uso máximo y temperatura máxima por rol; GPU 0 + GPU 1 debe cumplirlos en ambas.\n"
                    + section.gpuTelemetrySummary(App.serverStats)
                color: Theme.textSecondary
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Text {
                text: "INGI · memoria usa un rol independiente con CPU y prioridad -100 por defecto. "
                    + "Configurá aquí su modelo y endpoint local; el scheduler sólo reserva recursos y "
                    + "el endpoint debe estar ejecutándose en CPU para cumplir esa afinidad física."
                color: Theme.textSecondary
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Repeater {
                model: App.modelRoles.roles
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 5

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Text {
                            Layout.fillWidth: true
                            text: {
                                const labels = {
                                    primary_agent: "Agente principal",
                                    proactive_analysis: "INGI · análisis proactivo",
                                    memory_consolidation: "INGI · memoria · CPU · baja prioridad",
                                    fast_agent: "Agente rápido",
                                    planner: "Planificador",
                                    verifier: "Verificador",
                                    embedding: "Embeddings",
                                    reranker: "Reordenador",
                                    stt: "Voz · transcripción",
                                    tts: "Voz · síntesis",
                                    vision: "Visión"
                                }
                                return labels[modelData.id] || modelData.id
                            }
                            color: Theme.textPrimary
                            font.pixelSize: 12
                        }
                        LcComboBox {
                            Layout.preferredWidth: 190
                            textRole: "label"
                            valueRole: "value"
                            model: [
                                { label: "Auto · CPU seguro", value: "auto" },
                                { label: "CPU", value: "cpu" },
                                { label: "GPU 0", value: "gpu0" },
                                { label: "GPU 1", value: "gpu1" },
                                { label: "GPU 0 + GPU 1", value: "split" }
                            ]
                            currentIndex: section.roleDeviceIndex(modelData.preferredDevice)
                            onActivated: function(index) {
                                const selected = model[index]
                                if (selected)
                                    App.modelRoles.setRole(modelData.id,
                                                           { preferredDevice: selected.value })
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        LcTextField {
                            Layout.fillWidth: true
                            placeholderText: "Nombre exacto del modelo local"
                            text: modelData.model
                            onEditingFinished: App.modelRoles.setRole(modelData.id, { model: text })
                        }
                        LcTextField {
                            Layout.fillWidth: true
                            placeholderText: "http://127.0.0.1:8080/v1"
                            text: modelData.endpoint
                            onEditingFinished: App.modelRoles.setRole(modelData.id, { endpoint: text })
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            Layout.fillWidth: true
                            text: "VRAM libre mínima por GPU para este rol"
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                        LcSpinBox {
                            from: 0; to: 200000; stepSize: 512
                            value: modelData.minFreeVramMb
                            onValueModified: App.modelRoles.setRole(
                                modelData.id, { minFreeVramMb: value })
                            textFromValue: function(v) { return v + " MiB" }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            Layout.fillWidth: true
                            text: "Uso máximo de GPU"
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                        LcSpinBox {
                            from: 0; to: 100; stepSize: 5
                            value: modelData.maxGpuUtilPct
                            onValueModified: App.modelRoles.setRole(
                                modelData.id, { maxGpuUtilPct: value })
                            textFromValue: function(v) { return v + "%" }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            Layout.fillWidth: true
                            text: "Temperatura máxima de GPU"
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                        LcSpinBox {
                            from: 20; to: 120; stepSize: 1
                            value: modelData.maxGpuTempC
                            onValueModified: App.modelRoles.setRole(
                                modelData.id, { maxGpuTempC: value })
                            textFromValue: function(v) { return v + " °C" }
                        }
                    }
                }
            }
        }
    }

    // ── Privacidad de herramientas del agente ────────────
    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: App.privacyModeEnabled ? Theme.accent : Theme.borderColor
        radius: 10
        implicitHeight: privacyInner.implicitHeight + 32

        ColumnLayout {
            id: privacyInner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Modo privacidad"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Bloquea búsquedas web/semánticas, browser, correo, MCP, plugins externos y delegación " +
                              "del agente; agrega una instrucción para no transmitir datos. No es un firewall: " +
                              "un modelo remoto o comandos de shell pueden abrir conexiones por su cuenta."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
                LcSwitch {
                    checked: App.privacyModeEnabled
                    onToggled: App.privacyModeEnabled = checked
                }
            }
        }
    }

    // ── Automatización de browser (MCP Playwright) ───────
    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: Theme.borderColor
        radius: 10
        implicitHeight: browserInner.implicitHeight + 32

        ColumnLayout {
            id: browserInner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Automatización de browser"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Da al agente tools de navegador vía MCP Playwright " +
                              "(navegar, click, escribir, snapshot). Requiere Node/npx. " +
                              "Override on/off por perfil en Perfiles."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
                LcSwitch {
                    checked: App.browserAutomationEnabled
                    onToggled: App.browserAutomationEnabled = checked
                }
            }

            LcTextField {
                Layout.fillWidth: true
                visible: App.browserAutomationEnabled
                placeholderText: "Comando del server MCP"
                text: App.browserMcpCommand
                onEditingFinished: App.browserMcpCommand = text
            }

        }
    }
}
