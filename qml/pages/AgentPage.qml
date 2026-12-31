import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import LlamaCode 1.0

Item {
    id: root
    // Los botones de ventana flotan arriba a la derecha (Main.qml, sin barra de
    // título): esta página no usa PageHeader, así que les reserva el ancho ella.
    readonly property int windowControlsReserve: {
        const w = root.Window.window
        return (w && w.windowControlsWidth !== undefined) ? w.windowControlsWidth : 0
    }

    property string selectedLaunchId: ""
    property string responsibilityLocalWatchPath: ""
    property string resolvedAdapter: ""
    property string resolvedAdapterLabel: ""
    property int currentView: 0   // 0 = Vista Agente, 1 = Vista terminal
    // Carga del modelo (local o del anfitrion LAN) y conexion LAN en curso.
    readonly property bool modelLoading: App.modelLoadStatus.active === true
    readonly property int modelLoadPercent: App.modelLoadStatus.progress ?? -1

    // Lo usan el botón del header y el del estado vacío (centro de la página).
    function startSelectedAgent() {
        if (selectedLaunchId.length === 0) return
        App.writeSetting("lastAgentLaunchId", selectedLaunchId)
        App.writeSetting("lastLaunchId", selectedLaunchId)
        App.startAgent(selectedLaunchId)
    }
    property double lastAgentActivityMs: Date.now()
    property int idleSeconds: 0
    property var agentAttachments: []
    property string lastProfileSuggestionKind: ""
    property var portableSkillRows: []
    property var selectedPortableSkill: ({})
    property bool restoringSessionModes: false
    property string restoredSessionModesId: ""
    property string nativeSaveRunId: ""
    property string nativeSaveRelativePath: ""
    property string responsibilityContextGraphId: ""
    property int responsibilityContextGraphVersion: 0

    function parseResponsibilityContextGraphLines(raw) {
        const relations = []
        const lines = String(raw ?? "").split(/\r?\n/)
        for (let i = 0; i < lines.length; ++i) {
            const line = lines[i].trim()
            if (line.length === 0) continue
            const fields = line.split("|").map(function(field) { return field.trim() })
            if (fields.length !== 5 || fields.some(function(field) { return field.length === 0 }))
                return {ok: false, error: "Cada relación necesita cinco campos separados por |."}
            relations.push({
                subjectScope: fields[0],
                subject: fields[1],
                predicate: fields[2],
                objectScope: fields[3],
                object: fields[4]
            })
            if (relations.length > 12)
                return {ok: false, error: "Podés guardar hasta 12 relaciones por responsabilidad."}
        }
        return {ok: true, graph: {relations: relations}}
    }

    function formatResponsibilityContextGraph(graph) {
        const relations = graph && Array.isArray(graph.relations) ? graph.relations : []
        return relations.map(function(relation) {
            return [relation.subjectScope, relation.subject, relation.predicate,
                    relation.objectScope, relation.object].join(" | ")
        }).join("\n")
    }

    function sessionModeKey(sessionId, field) {
        return "agent/sessionModes/" + sessionId + "/" + field
    }

    function persistCurrentSessionModes() {
        const sessionId = App.opencodeSessionId
        if (restoringSessionModes || !sessionId || sessionId.length === 0) return
        App.writeSetting(sessionModeKey(sessionId, "approvalMode"), App.agentApprovalMode)
        App.writeSetting(sessionModeKey(sessionId, "agentProfileId"), App.activeAgentProfileId)
    }

    function restoreCurrentSessionModes() {
        const sessionId = App.opencodeSessionId
        if (!sessionId || sessionId.length === 0 || sessionId === restoredSessionModesId) return
        restoringSessionModes = true

        // Aplicar primero el nivel: un perfil puede definir su aprobación por
        // defecto. La política guardada se restaura después y tiene la última palabra.
        const savedProfile = String(App.readSetting(
            sessionModeKey(sessionId, "agentProfileId"), ""))
        if (savedProfile.length > 0)
            App.activeAgentProfileId = savedProfile

        const savedApproval = String(App.readSetting(
            sessionModeKey(sessionId, "approvalMode"), ""))
        if (savedApproval.length > 0)
            App.agentApprovalMode = savedApproval

        restoredSessionModesId = sessionId
        restoringSessionModes = false
        // Una sesión nueva o legacy hereda el modo visible actual y desde este
        // momento ya cuenta con una preferencia propia.
        persistCurrentSessionModes()
    }

    // App.agentMessages es QVariantList y cada NOTIFY crea una instancia nueva.
    // Mantener un ListModel estable evita que ListView se vacíe durante un frame
    // y fuerce contentY al inicio al enviar o actualizar un mensaje.
    ListModel {
        id: agentMessageUiModel
        dynamicRoles: true
    }

    ListModel {
        id: responsibilityCronScheduleModel
        ListElement { expression: "0 8 * * 1-5" }
    }

    function sameAgentMessage(a, b) {
        if (!a || !b) return false
        const fields = ["role", "content", "typing", "status", "createdAt",
                        "completedAt", "tokens", "elapsedMs", "tps", "reverted",
                        "diff", "absPath", "path", "ok", "name", "command",
                        "output", "title"]
        for (let i = 0; i < fields.length; ++i) {
            const key = fields[i]
            if ((a[key] ?? null) !== (b[key] ?? null))
                return false
        }
        return true
    }

    function syncAgentMessageModel() {
        const source = App.agentMessages
        const shared = Math.min(agentMessageUiModel.count, source.length)
        for (let i = 0; i < shared; ++i) {
            if (!sameAgentMessage(agentMessageUiModel.get(i).entry, source[i]))
                agentMessageUiModel.setProperty(i, "entry", source[i])
        }
        while (agentMessageUiModel.count > source.length)
            agentMessageUiModel.remove(agentMessageUiModel.count - 1)
        for (let i = shared; i < source.length; ++i)
            agentMessageUiModel.append({entry: source[i]})
    }

    // ── Ancho del panel de sesiones (redimensionable + persistente) ──────
    property int sessionsPanelWidth: 220
    property int sessionsPanelMin: 160
    property int sessionsPanelMax: Math.max(sessionsPanelMin, Math.min(520, width - 480))
    function clampSessionsWidth(w) {
        return Math.max(sessionsPanelMin, Math.min(sessionsPanelMax, Math.round(w)))
    }
    property int _savedSessionsWidth: parseInt(App.readSetting("agentSessionsPanelWidth", "0")) || 0
    property bool _spRestored: false
    function tryRestoreSessionsPanel() {
        if (_spRestored) return
        if (_savedSessionsWidth > 0 && sessionsPanelMax > sessionsPanelMin) {
            sessionsPanelWidth = clampSessionsWidth(_savedSessionsWidth)
            _spRestored = true
        }
    }
    onSessionsPanelMaxChanged: {
        if (!_spRestored) tryRestoreSessionsPanel()
        else sessionsPanelWidth = clampSessionsWidth(sessionsPanelWidth)
    }

    // @-mentions: estado del autocompletar de archivos.
    property var mentionSuggestions: []
    property int mentionStart: -1      // índice del '@' en el texto
    property int mentionActive: 0      // sugerencia resaltada

    function fileName(p) { return p.split(/[\\/]/).pop() }

    // Recalcula el popup de @-mentions según el token bajo el cursor.
    function updateMention() {
        const txt = agentInput.text
        const pos = agentInput.cursorPosition
        let i = pos - 1
        while (i >= 0 && !/\s/.test(txt.charAt(i))) i--
        const tokenStart = i + 1
        const token = txt.substring(tokenStart, pos)
        if (token.length >= 1 && token.charAt(0) === "@") {
            root.mentionStart = tokenStart
            root.mentionSuggestions = App.agentProjectFiles(token.substring(1))
            root.mentionActive = 0
            if (root.mentionSuggestions.length > 0) mentionPopup.open()
            else mentionPopup.close()
        } else {
            root.mentionStart = -1
            mentionPopup.close()
        }
    }

    // Acepta una sugerencia: saca el @token del texto y adjunta el archivo.
    function acceptMention(path) {
        if (root.mentionStart < 0) { mentionPopup.close(); return }
        const txt = agentInput.text
        const before = txt.substring(0, root.mentionStart)
        const after = txt.substring(agentInput.cursorPosition)
        agentInput.text = before + after
        agentInput.cursorPosition = before.length
        if (root.agentAttachments.indexOf(path) < 0)
            root.agentAttachments = root.agentAttachments.concat([path])
        root.mentionStart = -1
        mentionPopup.close()
    }
    // Respuesta local a "no me avises más de X"; no gasta un turno del agente.
    property string alertMuteReply: ""
    Timer { id: alertMuteReplyTimer; interval: 12000; onTriggered: root.alertMuteReply = "" }
    function takeAlertMuteCommand(text, attachments) {
        const reply = attachments.length === 0 ? App.handleAlertMuteCommand(text) : ""
        if (reply.length === 0) return false
        root.alertMuteReply = reply
        alertMuteReplyTimer.restart()
        agentInput.text = ""
        return true
    }
    function sendAgentNow(text, attachments) {
        if (takeAlertMuteCommand(text, attachments)) return
        if (attachments.length > 0)
            App.sendToAgentWithAttachments(text, attachments)
        else
            App.sendToAgent(text)
        agentInput.text = ""
        root.agentAttachments = []
    }

    // Envío normal (idle): antes ofrece una copia optimizada cuando la consigna
    // difiere materialmente del perfil activo. Nunca cambia el original solo.
    function agentSend() {
        const t = agentInput.text.trim()
        if (t.length === 0 && root.agentAttachments.length === 0) return
        if (takeAlertMuteCommand(t, root.agentAttachments)) return
        const recommendation = App.profileManager.recommendAgentProfile(t, App.activeAgentProfileId)
        if (recommendation && recommendation.kind
                && recommendation.kind !== root.lastProfileSuggestionKind) {
            root.lastProfileSuggestionKind = recommendation.kind
            profileSuggestionDialog.recommendation = recommendation
            profileSuggestionDialog.pendingText = t
            profileSuggestionDialog.pendingAttachments = root.agentAttachments.slice()
            profileSuggestionDialog.open()
            return
        }
        sendAgentNow(t, root.agentAttachments.slice())
    }

    readonly property bool waitingApproval: (App.agentPendingTool.id ?? "").length > 0
    readonly property bool hasTypingMessage: {
        for (let i = 0; i < App.agentMessages.length; i++) {
            if ((App.agentMessages[i].typing ?? false) === true) return true
        }
        return false
    }
    readonly property string activityLabel: {
        if (App.agentStarting) return "Iniciando"
        if (!App.agentRunning) return "Detenido"
        if (waitingApproval) return "Esperando aprobación"
        if (hasTypingMessage) {
            if (idleSeconds < 12) return "Procesando"
            return "Sin actividad (" + idleSeconds + "s)"
        }
        return "Listo"
    }
    readonly property color activityColor: {
        if (App.agentStarting) return Theme.warnText
        if (!App.agentRunning) return Theme.textMuted
        if (waitingApproval) return Theme.warnText
        if (hasTypingMessage && idleSeconds >= 12) return Theme.errorText
        if (hasTypingMessage) return Theme.successText
        return Theme.textSecondary
    }

    // Confirmación para activar el modo "Super Agente" (acceso total al disco).
    // Perfil cloud sin API key resoluble → pedirla y reintentar el arranque.
    property string _pendingCloudProfile: ""
    property string _pendingAssistantRetryId: ""
    Connections {
        target: App
        function onCloudSecretRequired(launchProfileId, keyRef) {
            root._pendingCloudProfile = launchProfileId
            cloudKeyPrompt.keyRef = keyRef
            cloudKeyInput.text = ""
            cloudKeyPrompt.open()
        }
    }
    Dialog {
        id: assistantActivityDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(760, parent.width - 32)
        height: Math.min(640, parent.height - 48)
        leftPadding: 18
        rightPadding: 18
        topPadding: 14
        bottomPadding: 14
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg
            height: 48
            radius: 12
            border.color: Theme.popupBorderColor
            Text {
                anchors { left: parent.left; leftMargin: 18; verticalCenter: parent.verticalCenter }
                text: "Actividad de Ingi"
                color: Theme.textPrimary
                font.pixelSize: 14
                font.bold: true
            }
            LcButton {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Responsabilidades"
                secondary: true
                onClicked: responsibilitiesDialog.open()
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: "Trabajos"
                color: Theme.textPrimary
                font.pixelSize: 12
                font.bold: true
            }
            ListView {
                id: assistantMessageList
                Layout.fillWidth: true
                Layout.preferredHeight: 260
                clip: true
                spacing: 8
                model: App.assistantRuntime.messages
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    width: assistantMessageList.width
                    height: assistantMessageContent.implicitHeight + 20
                    radius: 8
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    ColumnLayout {
                        id: assistantMessageContent
                        anchors { fill: parent; margins: 10 }
                        spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: "Trabajo " + String(modelData.id ?? "").slice(0, 12)
                                color: Theme.textPrimary
                                font.pixelSize: 12
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Text {
                                text: String(modelData.status ?? "")
                                color: modelData.status === "uncertain" || modelData.status === "failed"
                                    ? Theme.warnText : Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: String(modelData.text ?? "")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            visible: String(modelData.response ?? "").length > 0
                            Layout.fillWidth: true
                            text: String(modelData.response ?? "")
                            color: Theme.textPrimary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            visible: String(modelData.detail ?? "").length > 0
                            Layout.fillWidth: true
                            text: String(modelData.detail ?? "")
                            color: Theme.textMuted
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            LcButton {
                                visible: modelData.status === "queued"
                                secondary: true
                                text: "Cancelar"
                                onClicked: App.assistantRuntime.cancelQueuedMessage(String(modelData.id))
                            }
                            LcButton {
                                visible: modelData.status === "uncertain" || modelData.status === "failed"
                                secondary: true
                                text: "Revisar y reintentar"
                                onClicked: {
                                    root._pendingAssistantRetryId = String(modelData.id)
                                    assistantRetryConfirm.open()
                                }
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: assistantMessageList.count === 0
                    text: "Todavía no hay trabajos del agente."
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
            }
            Text {
                Layout.fillWidth: true
                text: "Avisos"
                color: Theme.textPrimary
                font.pixelSize: 12
                font.bold: true
            }
            ListView {
                id: assistantNotificationList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: App.assistantRuntime.notifications
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    width: assistantNotificationList.width
                    height: notificationContent.implicitHeight + 20
                    radius: 8
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    ColumnLayout {
                        id: notificationContent
                        anchors { fill: parent; margins: 10 }
                        spacing: 5
                        Text {
                            Layout.fillWidth: true
                            text: String(modelData.title ?? modelData.type ?? "Aviso")
                            color: Theme.textPrimary
                            font.pixelSize: 12
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            text: String(modelData.text ?? "")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: assistantNotificationList.count === 0
                    text: "No hay avisos guardados."
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg
            height: 48
            radius: 12
            border.color: Theme.popupBorderColor
            LcButton {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Cerrar"
                secondary: true
                onClicked: assistantActivityDialog.close()
            }
        }
    }
    Dialog {
        id: responsibilitiesDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(820, parent.width - 32)
        height: Math.min(680, parent.height - 48)
        leftPadding: 18
        rightPadding: 18
        topPadding: 14
        bottomPadding: 14
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg
            height: 50
            radius: 12
            border.color: Theme.popupBorderColor
            Text {
                anchors { left: parent.left; leftMargin: 18; verticalCenter: parent.verticalCenter }
                text: "Responsabilidades persistentes"
                color: Theme.textPrimary
                font.pixelSize: 14
                font.bold: true
            }
            LcButton {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Nueva"
                Accessible.name: "Crear una responsabilidad proactiva"
                onClicked: responsibilityCreateDialog.open()
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: "Objetivos y alcance quedan guardados localmente. Las fuentes requieren autorización explícita; las escrituras siguen pidiendo la aprobación existente."
                color: Theme.textSecondary
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            LcButton {
                text: "Catálogo de fuentes autorizadas"
                secondary: true
                Accessible.name: "Abrir catálogo de fuentes, cuentas y recursos autorizados"
                onClicked: sourceGrantCatalogDialog.open()
            }
            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: "Activar seguimiento proactivo"
                    color: Theme.textPrimary
                    font.pixelSize: 12
                    font.bold: true
                }
                Switch {
                    id: proactiveGlobalSwitch
                    Accessible.name: "Activar o pausar el seguimiento proactivo global"
                    checked: App.proactiveCoordinator.globallyEnabled
                    enabled: App.proactiveCoordinator.ready
                    onToggled: {
                        if (!App.proactiveCoordinator.setGloballyEnabled(checked))
                            checked = App.proactiveCoordinator.globallyEnabled
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                text: App.proactiveCoordinator.ready
                      ? "Apagado por defecto. La pausa global bloquea responsabilidades, resúmenes diarios y el digest automático de Charla. Modo privacidad también cancela trabajo proactivo en curso y lo marca para revisión."
                      : "El ledger local no está disponible: " + App.proactiveCoordinator.storageError
                color: App.proactiveCoordinator.ready ? Theme.textMuted : Theme.warnText
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: App.commitmentSuggestions.length > 0
                spacing: 6
                Text {
                    text: "¿Lo guardo como compromiso?"
                    color: Theme.textPrimary
                    font.pixelSize: 12
                    font.bold: true
                }
                Repeater {
                    model: App.commitmentSuggestions.slice(0, 3)
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4
                        Text {
                            Layout.fillWidth: true
                            text: modelData.title + (modelData.dueText.length > 0
                                  ? " · " + modelData.dueText : " · sin fecha")
                            textFormat: Text.PlainText
                            color: Theme.textPrimary
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "Dijiste: «" + modelData.quote + "»"
                            textFormat: Text.PlainText
                            color: Theme.textMuted
                            font.pixelSize: 10
                            wrapMode: Text.WordWrap
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            LcButton {
                                text: "Guardar…"
                                Accessible.name: "Revisar y guardar el compromiso " + modelData.title
                                onClicked: proactiveActionDialog.openFor(
                                    "", "", modelData.dueLocal, modelData.title, modelData.id)
                            }
                            LcButton {
                                text: "Descartar"
                                secondary: true
                                Accessible.name: "Descartar el compromiso " + modelData.title
                                onClicked: App.dismissCommitment(modelData.id)
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: App.proactiveActivity.length > 0
                Layout.preferredHeight: visible ? 194 : 0
                spacing: 6
                Text {
                    text: "Actividad proactiva reciente"
                    color: Theme.textPrimary
                    font.pixelSize: 12
                    font.bold: true
                }
                ListView {
                    id: proactiveActivityList
                    Accessible.name: "Actividad proactiva reciente"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 5
                    model: App.proactiveActivity
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        required property var modelData
                        Accessible.name: "Análisis proactivo: "
                            + String(modelData.responsibilityTitle ?? modelData.evidenceTitle ?? "Evento")
                            + ". Estado: " + String(modelData.state ?? "desconocido")
                        Accessible.description: "Alcance: "
                            + String(modelData.scopeSummary ?? "Fuente autorizada")
                            + ". Riesgo: " + String(modelData.riskSummary ?? "no clasificado")
                            + ". Prioridad: " + String(modelData.priorityExplanation ?? "sin explicación")
                            + ". " + String(modelData.tokenBudgetSummary ?? "")
                        width: proactiveActivityList.width
                        height: activityCardContent.implicitHeight + 12
                        radius: 6
                        color: Theme.surfaceBg
                        border.color: Theme.borderColor
                        ColumnLayout {
                            id: activityCardContent
                            anchors { fill: parent; margins: 7 }
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    text: String(modelData.responsibilityTitle ?? "") + " · "
                                          + String(modelData.evidenceTitle ?? modelData.eventKind ?? "Evento")
                                    color: Theme.textPrimary
                                    font.pixelSize: 10
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Text {
                                    text: String(modelData.state ?? "") === "quarantined"
                                          ? "En cuarentena" : String(modelData.state ?? "")
                                    color: modelData.state === "uncertain"
                                           || modelData.state === "awaiting_approval"
                                           || modelData.state === "quarantined"
                                        ? Theme.warnText : Theme.textMuted
                                    font.pixelSize: 9
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.evidenceSummary ?? "").length > 0
                                text: "Alcance: " + String(modelData.scopeSummary ?? "Fuente autorizada")
                                      + " · " + String(modelData.riskSummary ?? "Acción no clasificada")
                                      + " · " + String(modelData.evidenceReference ?? "E1")
                                      + ": " + String(modelData.evidenceSummary ?? "")
                                color: Theme.textSecondary
                                font.pixelSize: 9
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.evidenceSummary ?? "").length > 0
                                    && String(modelData.provenanceSummary ?? "").length > 0
                                text: "Procedencia registrada: "
                                      + String(modelData.provenanceSummary)
                                color: Theme.textMuted
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.contentTrustSummary ?? "").length > 0
                                text: "Advertencia de contenido externo: "
                                      + String(modelData.contentTrustSummary)
                                color: Theme.warnText
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.computeRouteSummary ?? "").length > 0
                                text: String(modelData.computeRouteSummary)
                                color: Theme.textMuted
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.tokenBudgetSummary ?? "").length > 0
                                text: String(modelData.tokenBudgetSummary)
                                color: Theme.textMuted
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.dateEvidenceState ?? "") === "explicit_source_date"
                                    && String(modelData.explicitDateUtc ?? "").length > 0
                                text: "Fecha explícita de origen: " + String(modelData.explicitDateUtc)
                                      + " · " + String(modelData.dateProvenance ?? "Fuente autorizada")
                                color: Theme.textSecondary
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.actionSummary ?? "").length > 0
                                text: String(modelData.actionSummary ?? "")
                                color: Theme.textSecondary
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: (modelData.suggestedSlots ?? []).length > 0
                                text: "Opciones tentativas (sin aplicar): "
                                      + (modelData.suggestedSlots ?? []).join(" · ")
                                color: Theme.textMuted
                                font.pixelSize: 9
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: Number(modelData.priorityScore ?? 0) > 0
                                text: String(modelData.priorityExplanation ?? "")
                                color: Theme.textMuted
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.sourceHealthState ?? "").length > 0
                                readonly property string healthState: String(modelData.sourceHealthState ?? "unknown")
                                readonly property double successAgeMs: Number(modelData.lastSuccessAgeMs ?? -1)
                                readonly property double freshnessThresholdMs: Number(modelData.freshnessThresholdMs ?? 0)
                                text: {
                                    if (healthState === "fresh")
                                        return "Fuente actualizada hace " + Math.max(0, Math.floor(successAgeMs / 60000)) + " min."
                                    if (healthState === "stale")
                                        return "Fuente desactualizada (límite " + Math.floor(freshnessThresholdMs / 60000)
                                            + " min); última consulta exitosa hace " + Math.max(0, Math.floor(successAgeMs / 60000)) + " min."
                                    if (healthState === "error")
                                        return "Falló la última consulta de la fuente; los datos pueden estar desactualizados."
                                    if (healthState === "expired")
                                        return "La autorización de la fuente venció."
                                    if (healthState === "revoked")
                                        return "La autorización de la fuente fue revocada."
                                    if (healthState === "never_checked")
                                        return "La fuente todavía no tiene una consulta exitosa."
                                    if (healthState === "not_monitored")
                                        return "Fuente local sin sondeo automático."
                                    return "No se pudo determinar la frescura de la fuente."
                                }
                                color: healthState === "fresh" || healthState === "not_monitored"
                                    ? Theme.textMuted : Theme.warnText
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            Button {
                                visible: String(modelData.eventUri ?? "").indexOf("https://") === 0
                                text: "Abrir fuente"
                                Accessible.name: "Abrir fuente de evidencia"
                                onClicked: {
                                    const sourceUrl = String(modelData.eventUri ?? "")
                                    if (sourceUrl.indexOf("https://") === 0)
                                        Qt.openUrlExternally(sourceUrl)
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.response ?? "").length > 0
                                text: String(modelData.response ?? "")
                                color: Theme.textMuted
                                font.pixelSize: 9
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                wrapMode: Text.WordWrap
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.assistantDetail ?? "")
                                    .indexOf("proactive_evidence_citations_unverified:") === 0
                                text: "Citas no verificadas; el resultado queda en Actividad y se suprimen los avisos externos."
                                color: Theme.warnText
                                font.pixelSize: 10
                                wrapMode: Text.WordWrap
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "running"
                                Button {
                                    text: "Detener análisis"
                                    Accessible.name: "Detener este análisis proactivo en curso"
                                    onClicked: App.cancelProactiveAnalysis(String(modelData.id ?? ""))
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: "Se cancelará la inferencia y quedará para revisión manual."
                                    color: Theme.warnText
                                    font.pixelSize: 9
                                    wrapMode: Text.WordWrap
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "quarantined"
                                text: "La cola rechazó este análisis antes de ejecutarlo en tres intentos. "
                                      + "Revisá la disponibilidad de Charla; no se reintentará solo."
                                color: Theme.warnText
                                font.pixelSize: 10
                                wrapMode: Text.WordWrap
                            }
                            Button {
                                visible: String(modelData.state ?? "") === "quarantined"
                                text: "Reintentar análisis de lectura"
                                Accessible.name: "Reintentar manualmente análisis proactivo en cuarentena"
                                onClicked: App.proactiveCoordinator.retryQuarantinedJob(
                                    String(modelData.id ?? ""))
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "completed"
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.feedbackRating === "helpful"
                                          ? "Marcado como útil"
                                          : modelData.feedbackRating === "not_helpful"
                                            ? "Marcado como no útil" : "¿Te resultó útil?"
                                    color: Theme.textMuted
                                    font.pixelSize: 9
                                }
                                Button {
                                    text: modelData.feedbackRating === "helpful" ? "✓ Útil" : "Útil"
                                    Accessible.name: "Marcar análisis proactivo como útil"
                                    onClicked: App.proactiveCoordinator.recordJobFeedback(
                                        String(modelData.id ?? ""), "helpful")
                                }
                                Button {
                                    text: modelData.feedbackRating === "not_helpful"
                                          ? "✓ No útil" : "No útil"
                                    Accessible.name: "Marcar análisis proactivo como no útil"
                                    onClicked: App.proactiveCoordinator.recordJobFeedback(
                                        String(modelData.id ?? ""), "not_helpful")
                                }
                            }
                            ColumnLayout {
                                id: draftBox
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "completed"
                                readonly property var draft: modelData.draft ?? ({})
                                readonly property string draftState: String(draft.state ?? "")
                                property string message: ""
                                Text {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: draftBox.message.length > 0 ? draftBox.message
                                        : draftBox.draftState === "running" ? "Preparando un borrador…"
                                        : draftBox.draftState === "ready" ? "Borrador listo. " + String(draftBox.draft.verdict ?? "")
                                        : String(draftBox.draft.detail ?? "")
                                    textFormat: Text.PlainText
                                    color: Theme.textMuted
                                    font.pixelSize: 10
                                    wrapMode: Text.WordWrap
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    LcButton {
                                        visible: draftBox.draftState === "ready"
                                        text: "Abrir borrador"
                                        Accessible.name: "Abrir el borrador preparado"
                                        onClicked: Qt.openUrlExternally(draftBox.draft.url)
                                    }
                                    LcButton {
                                        secondary: true
                                        text: draftBox.draftState === "running" ? "Detener"
                                            : draftBox.draftState === "ready" ? "Rehacer" : "Preparar borrador"
                                        Accessible.name: text + " para " + String(modelData.evidenceTitle ?? "este aviso")
                                        onClicked: {
                                            if (draftBox.draftState === "running") { App.cancelProactiveDraft(); return }
                                            const result = App.prepareProactiveDraft(String(modelData.id ?? ""))
                                            draftBox.message = result.ok ? "" : result.message
                                        }
                                    }
                                }
                            }
                            ProactiveActionCard {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "completed"
                                jobId: String(modelData.id ?? "")
                                suggestedTitle: String(modelData.evidenceTitle ?? "")
                                action: modelData.action ?? null
                                onEditRequested: (jobId, actionId, dueLocal, title) =>
                                    proactiveActionDialog.openFor(jobId, actionId, dueLocal, title)
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "completed"
                                    && String(modelData.evidenceSummary ?? "").length > 0
                                Button {
                                    enabled: App.proactiveCoordinator.globallyEnabled
                                        && !App.privacyModeEnabled
                                    text: "Guardar evidencia en memoria personal"
                                    Accessible.name: "Guardar evidencia original con retención de responsabilidad"
                                    onClicked: {
                                        const result = App.saveProactiveEvidenceToPersonalMemory(
                                            String(modelData.id ?? ""))
                                        activityMemorySaveStatus.text = result.ok
                                            ? result.message : "No se pudo guardar: " + result.error
                                    }
                                }
                                Text {
                                    id: activityMemorySaveStatus
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: ""
                                    color: Theme.textMuted
                                    font.pixelSize: 9
                                    wrapMode: Text.WordWrap
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: String(modelData.state ?? "") === "completed"
                                    && String(modelData.evidenceSummary ?? "").length > 0
                                text: "La acción es manual: sólo se guarda evidencia original, nunca la respuesta del modelo, y se aplica la retención de la responsabilidad."
                                color: Theme.textMuted
                                font.pixelSize: 9
                                wrapMode: Text.WordWrap
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: ["queued", "proposed", "deferred", "awaiting_approval"]
                                    .indexOf(String(modelData.state ?? "")) >= 0
                                Button {
                                    text: "Posponer 1 h"
                                    Accessible.name: "Posponer una hora el análisis proactivo de "
                                        + String(modelData.evidenceTitle ?? "este evento")
                                    onClicked: App.proactiveCoordinator.deferPendingJob(
                                        String(modelData.id ?? ""), 3600)
                                }
                                Button {
                                    text: "Cancelar"
                                    Accessible.name: "Cancelar el análisis proactivo pendiente de "
                                        + String(modelData.evidenceTitle ?? "este evento")
                                    onClicked: App.proactiveCoordinator.cancelPendingJob(
                                        String(modelData.id ?? ""))
                                }
                                Item { Layout.fillWidth: true }
                            }
                        }
                    }
                }
            }
            ListView {
                id: responsibilityList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: App.proactiveCoordinator.responsibilities
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: responsibilityCard
                    required property var modelData
                    readonly property var responsePreferences: modelData.responsePreferences
                        ?? ({language: "app", detailLevel: "standard", includeNextSteps: true})
                    width: responsibilityList.width
                    height: responsibilityContent.implicitHeight + 20
                    radius: 8
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    ColumnLayout {
                        id: responsibilityContent
                        anchors { fill: parent; margins: 10 }
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: String(modelData.title ?? "")
                                color: Theme.textPrimary
                                font.pixelSize: 13
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Text {
                                text: String(modelData.state ?? "")
                                color: modelData.state === "revoked" ? Theme.textMuted : Theme.accent
                                font.pixelSize: 11
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: String(modelData.objective ?? "")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            visible: Number(modelData.budgets?.memoryTokens ?? 0) > 0
                            Layout.fillWidth: true
                            text: visible ? "Memoria previa aislada por responsabilidad: "
                                  + String(modelData.budgets.memoryTokens)
                                  + " tokens por análisis" : ""
                            color: Theme.textMuted
                            font.pixelSize: 10
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            visible: (modelData.triggers ?? []).length > 0
                            Layout.fillWidth: true
                            text: visible ? "Revisión diaria: "
                                  + String(modelData.triggers[0].time ?? "")
                                  + " · " + String(modelData.timeZone ?? "") : ""
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                        Text {
                            visible: String(modelData.progress ?? "").length > 0
                            Layout.fillWidth: true
                            text: "Avance: " + String(modelData.progress ?? "")
                            color: Theme.textMuted
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            visible: (modelData.planStages ?? []).length > 0
                            Layout.fillWidth: true
                            text: {
                                var stages = modelData.planStages ?? []
                                var completed = 0
                                for (var i = 0; i < stages.length; ++i)
                                    if (String(stages[i].state ?? "") === "completed") completed++
                                return "Plan: " + completed + " de " + stages.length + " etapas completas"
                            }
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                        Text {
                            visible: (modelData.contextGraph?.relations ?? []).length > 0
                            Layout.fillWidth: true
                            text: "Contexto declarado: "
                                  + String((modelData.contextGraph?.relations ?? []).length)
                                  + " relaciones · contexto del usuario, no evidencia"
                            color: Theme.textMuted
                            font.pixelSize: 10
                            wrapMode: Text.WordWrap
                        }
                        LcButton {
                            visible: modelData.state !== "revoked"
                            Layout.fillWidth: true
                            secondary: true
                            text: "Editar entidades y relaciones"
                            Accessible.name: "Editar entidades y relaciones de "
                                + String(modelData.title ?? "esta responsabilidad")
                            onClicked: {
                                root.responsibilityContextGraphId = String(modelData.id ?? "")
                                root.responsibilityContextGraphVersion = Number(modelData.version ?? 0)
                                responsibilityContextGraphSaveStatus.text = ""
                                responsibilityContextGraphEditor.text =
                                    root.formatResponsibilityContextGraph(modelData.contextGraph ?? ({}))
                                responsibilityContextGraphDialog.open()
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "Preferencias de respuesta (no cambian permisos ni herramientas)"
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ComboBox {
                                id: responsibilityResponseLanguageEditor
                                Layout.fillWidth: true
                                enabled: responsibilityCard.modelData.state !== "revoked"
                                Accessible.name: "Idioma de la respuesta de esta responsabilidad"
                                model: ["Idioma de INGI", "Español", "English"]
                                currentIndex: Math.max(0, ["app", "es", "en"].indexOf(
                                    String(responsibilityCard.responsePreferences.language ?? "app")))
                            }
                            ComboBox {
                                id: responsibilityResponseDetailEditor
                                Layout.fillWidth: true
                                enabled: responsibilityCard.modelData.state !== "revoked"
                                Accessible.name: "Nivel de detalle de esta responsabilidad"
                                model: ["Conciso", "Equilibrado", "Detallado"]
                                currentIndex: Math.max(0, ["concise", "standard", "detailed"].indexOf(
                                    String(responsibilityCard.responsePreferences.detailLevel ?? "standard")))
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            CheckBox {
                                id: responsibilityIncludeNextStepsEditor
                                Layout.fillWidth: true
                                enabled: responsibilityCard.modelData.state !== "revoked"
                                Accessible.name: "Incluir próximos pasos sustentados para esta responsabilidad"
                                text: "Incluir próximos pasos sustentados"
                                checked: Boolean(responsibilityCard.responsePreferences.includeNextSteps ?? true)
                            }
                            LcButton {
                                secondary: true
                                enabled: responsibilityCard.modelData.state !== "revoked"
                                text: "Guardar preferencias"
                                Accessible.name: "Guardar preferencias de respuesta de "
                                    + String(responsibilityCard.modelData.title ?? "esta responsabilidad")
                                onClicked: {
                                    preferenceSaveStatus.text = ""
                                    const preferences = {
                                        language: ["app", "es", "en"][responsibilityResponseLanguageEditor.currentIndex],
                                        detailLevel: ["concise", "standard", "detailed"][responsibilityResponseDetailEditor.currentIndex],
                                        includeNextSteps: responsibilityIncludeNextStepsEditor.checked
                                    }
                                    if (!App.proactiveCoordinator.setResponsibilityResponsePreferences(
                                            String(responsibilityCard.modelData.id), preferences,
                                            Number(responsibilityCard.modelData.version)))
                                        preferenceSaveStatus.text = "No se guardó: la responsabilidad cambió; revisá y guardá de nuevo."
                                }
                            }
                        }
                        Text {
                            id: preferenceSaveStatus
                            Layout.fillWidth: true
                            visible: text.length > 0
                            color: Theme.warnText
                            font.pixelSize: 10
                            wrapMode: Text.WordWrap
                        }
                        Repeater {
                            model: modelData.sources ?? []
                            delegate: RowLayout {
                                required property var modelData
                                readonly property string sourceId: String(modelData.sourceId ?? "")
                                readonly property string sourceError: String(modelData.lastError ?? "")
                                readonly property string lastSuccess: String(modelData.lastSuccessUtc ?? "")
                                readonly property string healthState: String(modelData.sourceHealthState ?? "unknown")
                                visible: sourceId.indexOf("google-") === 0
                                    || sourceId.indexOf("github-release:") === 0
                                Layout.fillWidth: true
                                readonly property string statusText: {
                                    var label = sourceId === "google-gmail-inbox"
                                            ? "Gmail · bandeja de entrada"
                                            : sourceId === "google-calendar-events"
                                              ? "Google Calendar · " + String(modelData.resourceId ?? "")
                                              : sourceId === "google-tasks-default"
                                                ? "Google Tasks · tareas pendientes"
                                                : "GitHub Releases · " + String(modelData.resourceId ?? "")
                                    if (healthState === "expired")
                                        return label + " · autorización vencida"
                                    if (!Boolean(modelData.enabled) || !Boolean(modelData.authorized))
                                        return label + " · autorización revocada"
                                    var errorLabels = {
                                        scope_missing: "falta autorizar lectura",
                                        authorization_expired: "hay que reconectar la cuenta",
                                        permission_denied: "Google denegó el acceso",
                                        resource_not_found: "no se encontró el recurso",
                                        service_unavailable: "servicio temporalmente no disponible",
                                        rate_limited: "límite de consultas de GitHub alcanzado",
                                        resource_not_found: "repositorio público no disponible",
                                        request_timeout: "la consulta venció por tiempo",
                                        network_unavailable: "sin conexión con Google",
                                        invalid_response: "respuesta inválida de Google",
                                        source_unavailable: "fuente no disponible",
                                        request_failed: "falló la consulta"
                                    }
                                    if (sourceError.length > 0)
                                        return label + " · Error: " + String(errorLabels[sourceError] ?? "falló la consulta")
                                    if (healthState === "stale")
                                        return label + " · datos desactualizados"
                                    if (lastSuccess.length === 0)
                                        return label + " · todavía sin una consulta exitosa"
                                    var date = new Date(lastSuccess)
                                    return label + " · última consulta exitosa: " + date.toLocaleString()
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: parent.statusText
                                    color: parent.sourceError.length > 0 || parent.healthState === "stale"
                                        || parent.healthState === "expired" || parent.healthState === "revoked"
                                        || parent.healthState === "never_checked"
                                        ? Theme.warnText : Theme.textMuted
                                    font.pixelSize: 10
                                    wrapMode: Text.WordWrap
                                }
                                LcButton {
                                    visible: Boolean(modelData.enabled) && Boolean(modelData.authorized)
                                    secondary: true
                                    text: "Revocar"
                                    onClicked: App.proactiveCoordinator.revokeSourceGrant(
                                        String(responsibilityCard.modelData.id), parent.sourceId,
                                        String(parent.modelData.accountId ?? ""),
                                        String(parent.modelData.resourceId ?? ""))
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "Canales autorizados para esta responsabilidad"
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            CheckBox {
                                text: "Actividad"
                                Accessible.name: "Permitir avisos en Actividad para esta responsabilidad"
                                checked: Boolean(responsibilityCard.modelData.deliveryChannels?.inApp ?? true)
                                onClicked: {
                                    var channels = Object.assign({inApp: true, push: false, voice: false},
                                        responsibilityCard.modelData.deliveryChannels ?? {})
                                    channels.inApp = checked
                                    if (!App.proactiveCoordinator.setResponsibilityDeliveryChannels(
                                            String(responsibilityCard.modelData.id), channels))
                                        checked = !checked
                                }
                            }
                            CheckBox {
                                text: "Push Bark"
                                Accessible.name: "Permitir push Bark para esta responsabilidad"
                                checked: Boolean(responsibilityCard.modelData.deliveryChannels?.push ?? false)
                                onClicked: {
                                    var channels = Object.assign({inApp: true, push: false, voice: false},
                                        responsibilityCard.modelData.deliveryChannels ?? {})
                                    channels.push = checked
                                    if (!App.proactiveCoordinator.setResponsibilityDeliveryChannels(
                                            String(responsibilityCard.modelData.id), channels))
                                        checked = !checked
                                }
                            }
                            CheckBox {
                                text: "Voz"
                                Accessible.name: "Permitir voz proactiva para esta responsabilidad"
                                checked: Boolean(responsibilityCard.modelData.deliveryChannels?.voice ?? false)
                                onClicked: {
                                    var channels = Object.assign({inApp: true, push: false, voice: false},
                                        responsibilityCard.modelData.deliveryChannels ?? {})
                                    channels.voice = checked
                                    if (!App.proactiveCoordinator.setResponsibilityDeliveryChannels(
                                            String(responsibilityCard.modelData.id), channels))
                                        checked = !checked
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Text { text: "Modo"; color: Theme.textMuted; font.pixelSize: 11 }
                            ComboBox {
                                id: responsibilityMode
                                Layout.preferredWidth: 190
                                Accessible.name: "Modo de autonomía de " + String(modelData.title ?? "esta responsabilidad")
                                model: ["off", "observe", "propose", "bounded"]
                                currentIndex: Math.max(0, model.indexOf(String(modelData.mode ?? "observe")))
                                onActivated: App.proactiveCoordinator.setResponsibilityMode(
                                    String(modelData.id), model[currentIndex])
                            }
                            LcButton {
                                visible: modelData.state !== "revoked"
                                secondary: true
                                text: modelData.state === "paused" ? "Reanudar" : "Pausar"
                                Accessible.name: (modelData.state === "paused" ? "Reanudar " : "Pausar ")
                                    + String(modelData.title ?? "esta responsabilidad")
                                onClicked: App.proactiveCoordinator.setResponsibilityPaused(
                                    String(modelData.id), modelData.state !== "paused")
                            }
                            LcButton {
                                visible: modelData.state !== "revoked"
                                secondary: true
                                text: "Revocar"
                                Accessible.name: "Revocar la responsabilidad " + String(modelData.title ?? "")
                                onClicked: {
                                    responsibilityRevokeDialog.responsibilityRevokeId = String(modelData.id)
                                    responsibilityRevokeDialog.open()
                                }
                            }
                        }
                        LcButton {
                            visible: modelData.state === "active"
                            secondary: true
                            text: "Actualizar avance"
                            Accessible.name: "Actualizar el avance de " + String(modelData.title ?? "esta responsabilidad")
                            onClicked: {
                                responsibilityProgressDialog.responsibilityProgressId = String(modelData.id)
                                responsibilityProgress.text = String(modelData.progress ?? "")
                                responsibilityNextAction.text = String(modelData.nextAction ?? "")
                                responsibilityProgressDialog.open()
                            }
                        }
                        LcButton {
                            visible: modelData.state !== "revoked"
                            secondary: true
                            text: "Editar plan por etapas"
                            Accessible.name: "Editar plan por etapas de "
                                + String(modelData.title ?? "esta responsabilidad")
                            onClicked: {
                                responsibilityPlanDialog.responsibilityPlanId = String(modelData.id ?? "")
                                responsibilityPlanDialog.responsibilityPlanVersion = Number(modelData.version ?? 0)
                                responsibilityPlanSaveStatus.text = ""
                                responsibilityPlanDraftModel.clear()
                                var stages = modelData.planStages ?? []
                                for (var i = 0; i < stages.length; ++i) {
                                    responsibilityPlanDraftModel.append({
                                        stageId: String(stages[i].id ?? ""),
                                        title: String(stages[i].title ?? ""),
                                        state: String(stages[i].state ?? "pending"),
                                        preconditions: String(stages[i].preconditions ?? ""),
                                        verificationCriteria: String(stages[i].verificationCriteria ?? ""),
                                        preconditionEvidence: String(stages[i].preconditionEvidence ?? ""),
                                        verificationEvidence: String(stages[i].verificationEvidence ?? ""),
                                        checkpointNote: String(stages[i].checkpointNote ?? ""),
                                        checkpointAtUtc: String(stages[i].checkpointAtUtc ?? ""),
                                        verifiedAtUtc: String(stages[i].verifiedAtUtc ?? "")
                                    })
                                }
                                responsibilityPlanDialog.open()
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: responsibilityList.count === 0
                    text: "Todavía no hay responsabilidades guardadas."
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
            }
            Text {
                Layout.fillWidth: true
                text: "`bounded` sólo puede encolar lectura y análisis local; no envía mensajes ni modifica fuentes sin pasar por sus approvals."
                color: Theme.textMuted
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg
            height: 48
            radius: 12
            LcButton {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Cerrar"
                secondary: true
                onClicked: responsibilitiesDialog.close()
            }
        }
    }
    Dialog {
        id: sourceGrantCatalogDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(760, parent.width - 32)
        height: Math.min(580, parent.height - 48)
        title: "Catálogo de fuentes autorizadas"
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        onOpened: sourceGrantCatalogList.model = App.proactiveCoordinator.sourceGrantCatalog()
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: "Cada entrada identifica responsabilidad, fuente, cuenta y recurso. Revocar cancela trabajos pendientes de ese grant y marca los que ya corren para revisión. Estos identificadores sólo aparecen en este catálogo local."
                color: Theme.textSecondary
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
            ListView {
                id: sourceGrantCatalogList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: []
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    width: sourceGrantCatalogList.width
                    height: grantEntryContent.implicitHeight + 16
                    radius: 7
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    ColumnLayout {
                        id: grantEntryContent
                        anchors { fill: parent; margins: 8 }
                        spacing: 3
                        Text {
                            Layout.fillWidth: true
                            text: String(modelData.responsibilityTitle ?? "Responsabilidad")
                                  + " · " + String(modelData.sourceId ?? "Fuente")
                            color: Theme.textPrimary
                            font.pixelSize: 11
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "Cuenta: " + String(modelData.accountId ?? "")
                                  + " · Recurso: " + String(modelData.resourceId ?? "(predeterminado)")
                            color: Theme.textSecondary
                            font.pixelSize: 10
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                readonly property string expiry: String(modelData.expiresAtUtc ?? "")
                                readonly property string health: String(modelData.sourceHealthState ?? "unknown")
                                text: modelData.responsibilityState !== "active"
                                      ? "Responsabilidad revocada"
                                      : !Boolean(modelData.enabled) || !Boolean(modelData.authorized)
                                        ? "Grant revocado"
                                        : expiry.length > 0 && Date.parse(expiry) <= Date.now()
                                          ? "Autorización vencida"
                                          : "Autorizado · estado de fuente: " + health
                                color: text.indexOf("Autorizado") === 0 ? Theme.textMuted : Theme.warnText
                                font.pixelSize: 10
                                wrapMode: Text.WordWrap
                            }
                            Button {
                                visible: modelData.responsibilityState === "active"
                                    && Boolean(modelData.enabled) && Boolean(modelData.authorized)
                                text: "Revocar"
                                Accessible.name: "Revocar grant de " + String(modelData.sourceId ?? "fuente")
                                    + " para " + String(modelData.resourceId ?? "recurso predeterminado")
                                onClicked: {
                                    App.proactiveCoordinator.revokeSourceGrant(
                                        String(modelData.responsibilityId ?? ""),
                                        String(modelData.sourceId ?? ""),
                                        String(modelData.accountId ?? ""),
                                        String(modelData.resourceId ?? ""))
                                    sourceGrantCatalogList.model = App.proactiveCoordinator.sourceGrantCatalog()
                                }
                            }
                        }
                    }
                }
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg
            height: 48
            radius: 12
            LcButton {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                text: "Cerrar"
                secondary: true
                onClicked: sourceGrantCatalogDialog.close()
            }
        }
    }
    FolderDialog {
        id: responsibilityLocalFolderDialog
        title: "Elegir carpeta local para observar"
        onAccepted: {
            var result = App.proactiveCoordinator.localFileGrantForPath(selectedFolder.toLocalFile())
            if (result.ok) {
                root.responsibilityLocalWatchPath = String(result.grant.resourceId ?? "")
                responsibilityCreateError.text = ""
            } else {
                root.responsibilityLocalWatchPath = ""
                responsibilityCreateError.text = "Elegí una carpeta local legible que no sea la raíz."
            }
        }
    }
    Dialog {
        id: responsibilityCreateDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(540, parent.width - 32)
        height: Math.min(760, parent.height - 48)
        title: "Nueva responsabilidad"
        standardButtons: Dialog.NoButton
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        contentItem: ScrollView {
            id: responsibilityCreateScroll
            clip: true
            ScrollBar.vertical.policy: ScrollBar.AsNeeded
            ColumnLayout {
                width: responsibilityCreateScroll.availableWidth
                spacing: 10
                TextField {
                    id: responsibilityTitle
                    Layout.fillWidth: true
                    placeholderText: "Título"
                    color: Theme.textPrimary
                    selectByMouse: true
                }
                TextArea {
                    id: responsibilityObjective
                    Layout.fillWidth: true
                    Layout.preferredHeight: 130
                    placeholderText: "Qué objetivo querés que Ingi siga"
                    color: Theme.textPrimary
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                }
                TextField {
                    id: responsibilityCriteria
                    Layout.fillWidth: true
                    placeholderText: "Criterio de éxito (opcional)"
                    color: Theme.textPrimary
                    selectByMouse: true
                }
                Text {
                    Layout.fillWidth: true
                    text: "Entidades y relaciones declaradas por vos (opcional)"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                Text {
                    Layout.fillWidth: true
                    text: "Una relación por línea: alcance | entidad | relación | alcance | entidad. Alcances: personal o project. Máximo 12; el contexto no es evidencia verificada."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                TextArea {
                    id: responsibilityContextGraphCreateEditor
                    Layout.fillWidth: true
                    Layout.preferredHeight: 90
                    Accessible.name: "Entidades y relaciones declaradas para la responsabilidad"
                    placeholderText: "personal | Cristian | representa | project | Expediente 2026-123"
                    color: Theme.textPrimary
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                }
                Text {
                    Layout.fillWidth: true
                    text: "Preferencias de respuesta para esta responsabilidad"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Idioma"; color: Theme.textMuted; font.pixelSize: 10 }
                    LcComboBox {
                        id: responsibilityResponseLanguage
                        Layout.fillWidth: true
                        model: ["Idioma de INGI", "Español", "English"]
                        currentIndex: 0
                    }
                    Text { text: "Detalle"; color: Theme.textMuted; font.pixelSize: 10 }
                    LcComboBox {
                        id: responsibilityResponseDetail
                        Layout.fillWidth: true
                        model: ["Conciso", "Equilibrado", "Detallado"]
                        currentIndex: 1
                    }
                }
                LcCheckBox {
                    id: responsibilityIncludeNextSteps
                    Layout.fillWidth: true
                    text: "Incluir próximos pasos cuando la evidencia los sustente"
                    checked: true
                }
                Text {
                    Layout.fillWidth: true
                    text: "Estas preferencias sólo ajustan el formato de respuesta; no conceden permisos ni habilitan herramientas."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                LcCheckBox {
                    id: responsibilityLocalReminders
                    Layout.fillWidth: true
                    text: "Autorizar títulos y fechas de recordatorios locales"
                    checked: false
                }
                LcCheckBox {
                    id: responsibilityLocalFiles
                    Layout.fillWidth: true
                    text: "Detectar cambios en metadatos de una carpeta local"
                    checked: false
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: responsibilityLocalFiles.checked
                    LcButton {
                        secondary: true
                        text: "Elegir carpeta"
                        onClicked: responsibilityLocalFolderDialog.open()
                    }
                    Text {
                        Layout.fillWidth: true
                        text: root.responsibilityLocalWatchPath.length > 0
                              ? root.responsibilityLocalWatchPath : "Sin carpeta seleccionada"
                        color: Theme.textMuted
                        font.pixelSize: 10
                        elide: Text.ElideMiddle
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: responsibilityLocalFiles.checked
                    text: "Revisa cada 5 minutos hasta 5.000 archivos, omite enlaces simbólicos y carpetas generadas, y compara sólo nombre/tamaño/fecha. No lee ni envía el contenido. El primer sondeo fija una línea base sin avisos retrospectivos."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                LcCheckBox {
                    id: responsibilityGmailInbox
                    Layout.fillWidth: true
                    visible: App.googleWorkspaceConnected && App.googleWorkspaceCanReadGmail
                    text: "Autorizar novedades de correos no leídos de la bandeja de entrada"
                    checked: false
                }
                LcCheckBox {
                    id: responsibilityCalendarPrimary
                    Layout.fillWidth: true
                    visible: App.googleWorkspaceConnected && App.googleWorkspaceCanReadCalendar
                    text: "Autorizar cambios, próximos eventos y conflictos de Calendar principal"
                    checked: false
                }
                LcCheckBox {
                    id: responsibilityTasksDefault
                    Layout.fillWidth: true
                    visible: App.googleWorkspaceConnected && App.googleWorkspaceCanReadTasks
                    text: "Autorizar tareas pendientes con vencimiento de la lista predeterminada"
                    checked: false
                }
                LcCheckBox {
                    id: responsibilityGithubReleases
                    Layout.fillWidth: true
                    text: "Vigilar nuevas versiones públicas de modelos y software (GitHub)"
                    checked: false
                }
                TextField {
                    id: responsibilityGithubRepositories
                    Layout.fillWidth: true
                    visible: responsibilityGithubReleases.checked
                    placeholderText: "owner/repo, owner/repo · máximo 10 repositorios"
                    color: Theme.textPrimary
                    selectByMouse: true
                }
                Text {
                    Layout.fillWidth: true
                    visible: responsibilityGithubReleases.checked
                    text: "Consulta GitHub cada 6 horas. Sólo registra nuevas releases; no descarga ni ejecuta código. Las notas de release son contenido externo no confiable."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                LcCheckBox {
                    id: responsibilityDailySchedule
                    Layout.fillWidth: true
                    text: "Programar revisión diaria"
                    checked: false
                }
                TextField {
                    id: responsibilityDailyTime
                    Layout.fillWidth: true
                    visible: responsibilityDailySchedule.checked
                    text: "08:00"
                    placeholderText: "Hora local HH:mm"
                    color: Theme.textPrimary
                    horizontalAlignment: TextInput.AlignHCenter
                    selectByMouse: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: responsibilityDailySchedule.checked
                    Text {
                        Layout.fillWidth: true
                        text: "Recuperar revisión diaria atrasada durante"
                        color: Theme.textSecondary
                        font.pixelSize: 11
                    }
                    LcComboBox {
                        id: responsibilityDailyCatchUp
                        model: ["1 min", "5 min", "15 min", "1 hora", "6 horas", "24 horas"]
                        currentIndex: 5
                    }
                }
                LcCheckBox {
                    id: responsibilityCronSchedule
                    Layout.fillWidth: true
                    text: "Programar revisión cron personalizada"
                    checked: false
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: responsibilityCronSchedule.checked
                    Text {
                        Layout.fillWidth: true
                        text: "Horarios cron"
                        color: Theme.textSecondary
                        font.pixelSize: 11
                    }
                    LcButton {
                        secondary: true
                        text: "Agregar horario"
                        enabled: responsibilityCronScheduleModel.count < 8
                        onClicked: responsibilityCronScheduleModel.append({expression: "0 8 * * 1-5"})
                    }
                }
                Repeater {
                    model: responsibilityCronScheduleModel
                    visible: responsibilityCronSchedule.checked
                    delegate: RowLayout {
                        Layout.fillWidth: true
                        visible: responsibilityCronSchedule.checked
                        required property int index
                        required property string expression
                        TextField {
                            Layout.fillWidth: true
                            text: parent.expression
                            placeholderText: "min hora díaMes mes díaSemana"
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityCronScheduleModel.setProperty(
                                parent.index, "expression", text)
                        }
                        LcButton {
                            secondary: true
                            text: "−"
                            enabled: responsibilityCronScheduleModel.count > 1
                            onClicked: responsibilityCronScheduleModel.remove(parent.index)
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: responsibilityCronSchedule.checked
                    text: "Cron de cinco campos; ejemplo 0 8 * * 1-5 = 08:00 de lunes a viernes."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: responsibilityCronSchedule.checked
                    Text {
                        Layout.fillWidth: true
                        text: "Recuperar cron atrasado durante"
                        color: Theme.textSecondary
                        font.pixelSize: 11
                    }
                    LcComboBox {
                        id: responsibilityCronCatchUp
                        model: ["1 min", "5 min", "15 min", "1 hora", "6 horas", "24 horas"]
                        currentIndex: 1
                    }
                }
                TextField {
                    id: responsibilityTimeZone
                    Layout.fillWidth: true
                    visible: responsibilityDailySchedule.checked || responsibilityCronSchedule.checked
                    placeholderText: "Zona IANA (vacío: zona del sistema), p. ej. America/Argentina/Buenos_Aires"
                    color: Theme.textPrimary
                    selectByMouse: true
                }
                Text {
                    Layout.fillWidth: true
                    text: "Vencimiento de las autorizaciones de fuentes"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityGrantExpiry
                    Layout.fillWidth: true
                    model: ["Sin vencimiento", "1 día", "7 días", "30 días"]
                    currentIndex: 0
                }
                Text {
                    Layout.fillWidth: true
                    text: "Ubicación para el análisis local"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityComputePlacement
                    Layout.fillWidth: true
                    model: ["Automática", "CPU", "GPU 0", "GPU 1", "GPU 0 + GPU 1"]
                    currentIndex: 0
                }
                Text {
                    Layout.fillWidth: true
                    text: "Un destino explícito espera a que haya un servidor local compatible activo. Guardar esta preferencia no cambia perfiles ni mueve el modelo entre GPU."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Tiempo máximo de cada análisis"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityWallBudget
                    Layout.fillWidth: true
                    model: ["1 minuto", "5 minutos", "15 minutos", "60 minutos"]
                    currentIndex: 1
                }
                Text {
                    Layout.fillWidth: true
                    text: "Límite de tokens de salida por análisis"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityTokenBudget
                    Layout.fillWidth: true
                    model: ["512 tokens", "1.024 tokens", "2.048 tokens", "4.096 tokens"]
                    currentIndex: 1
                }
                Text {
                    Layout.fillWidth: true
                    text: "Tope total estimado por análisis (entrada + salida)"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityTotalTokenBudget
                    Layout.fillWidth: true
                    model: ["4.096 tokens", "8.192 tokens", "16.384 tokens", "32.768 tokens", "65.536 tokens"]
                    currentIndex: 4
                }
                Text {
                    Layout.fillWidth: true
                    text: "Estimación conservadora de UTF-8; la salida se reduce para caber en el total. No sustituye el contador del servidor."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "El análisis proactivo no ofrece herramientas al modelo; su presupuesto de tools queda en cero hasta conectar acciones con aprobación."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Recuperación de episodios guardados para esta responsabilidad"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityMemoryTokenBudget
                    Layout.fillWidth: true
                    model: ["Desactivada", "128 tokens", "256 tokens", "512 tokens", "1.024 tokens"]
                    currentIndex: 0
                }
                Text {
                    Layout.fillWidth: true
                    text: "Sólo busca hechos personales que guardaste desde esta misma responsabilidad. El límite es aproximado; esos episodios sirven como contexto histórico, nunca como evidencia del evento actual."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Límite de evidencia y estado del ledger"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityStorageBudget
                    Layout.fillWidth: true
                    model: ["Sin límite", "1 MB", "10 MB", "50 MB"]
                    currentIndex: 0
                }
                Text {
                    Layout.fillWidth: true
                    text: "Conservar el detalle de eventos"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityRetention
                    Layout.fillWidth: true
                    model: ["30 días", "90 días", "1 año"]
                    currentIndex: 1
                }
                Text {
                    Layout.fillWidth: true
                    text: "Al vencer el plazo se descartan trabajos en espera y se redactan evidencias de trabajos cerrados o inciertos; los trabajos en ejecución conservan sus datos hasta finalizar. Se retienen estados mínimos y claves hash para deduplicar."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Descartar eventos con más de"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                LcComboBox {
                    id: responsibilityEventMaxAge
                    Layout.fillWidth: true
                    model: ["1 día", "7 días", "30 días", "90 días"]
                    currentIndex: 2
                }
                Text {
                    Layout.fillWidth: true
                    text: "Los eventos anteriores se guardan como descartados y no inician un análisis. Los horarios diarios y cron conservan además su ventana de recuperación propia."
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }
                Text {
                    id: responsibilityCreateError
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: ""
                    color: Theme.warnText
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Se guarda en modo observación. La autorización es opcional; analizar recordatorios requiere activar también el agente en segundo plano y seguimiento proactivo."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    LcButton {
                        secondary: true
                        text: "Cancelar"
                        onClicked: responsibilityCreateDialog.close()
                    }
                    LcButton {
                        text: "Guardar"
                        enabled: responsibilityTitle.text.trim().length > 0
                        onClicked: {
                            var parsedContextGraph = root.parseResponsibilityContextGraphLines(
                                responsibilityContextGraphCreateEditor.text)
                            if (!parsedContextGraph.ok) {
                                responsibilityCreateError.text = parsedContextGraph.error
                                return
                            }
                            var sources = []
                            if (responsibilityLocalReminders.checked) {
                                sources.push({
                                    sourceId: "local-reminders",
                                    type: "local",
                                    accountId: "local",
                                    resourceId: "",
                                    enabled: true,
                                    authorized: true
                                })
                            }
                            if (responsibilityLocalFiles.checked) {
                                if (root.responsibilityLocalWatchPath.length === 0) {
                                    responsibilityCreateError.text = "Elegí la carpeta local que querés observar."
                                    return
                                }
                                var localFilesGrant = App.proactiveCoordinator.localFileGrantForPath(
                                    root.responsibilityLocalWatchPath)
                                if (!localFilesGrant.ok) {
                                    responsibilityCreateError.text = "La carpeta ya no está disponible o no es legible."
                                    return
                                }
                                sources.push(localFilesGrant.grant)
                            }
                            if (responsibilityGmailInbox.checked) {
                                sources.push({
                                    sourceId: "google-gmail-inbox",
                                    type: "gmail",
                                    accountId: App.googleWorkspaceAccountId,
                                    resourceId: "inbox",
                                    enabled: true,
                                    authorized: true
                                })
                            }
                            if (responsibilityCalendarPrimary.checked) {
                                sources.push({
                                    sourceId: "google-calendar-events",
                                    type: "calendar",
                                    accountId: App.googleWorkspaceAccountId,
                                    resourceId: "primary",
                                    enabled: true,
                                    authorized: true
                                })
                            }
                            if (responsibilityTasksDefault.checked) {
                                sources.push({
                                    sourceId: "google-tasks-default",
                                    type: "google_tasks",
                                    accountId: App.googleWorkspaceAccountId,
                                    resourceId: "@default",
                                    enabled: true,
                                    authorized: true
                                })
                            }
                            if (responsibilityGithubReleases.checked) {
                                var repositories = responsibilityGithubRepositories.text.trim().split(/[\s,;]+/)
                                var seenRepositories = ({})
                                var repositoryPattern = /^[A-Za-z0-9_.-]{1,39}\/[A-Za-z0-9_.-]{1,100}$/
                                if (repositories.length < 1 || repositories.length > 10
                                    || repositories.some(function(repo) { return !repositoryPattern.test(repo) })) {
                                    responsibilityCreateError.text = "Ingresá entre 1 y 10 repositorios owner/repo válidos."
                                    return
                                }
                                for (var repoIndex = 0; repoIndex < repositories.length; ++repoIndex) {
                                    var repository = repositories[repoIndex].toLowerCase()
                                    if (seenRepositories[repository]) {
                                        responsibilityCreateError.text = "No repitas un repositorio en la lista."
                                        return
                                    }
                                    seenRepositories[repository] = true
                                    sources.push({
                                        sourceId: "github-release:" + repository,
                                        type: "public_readonly",
                                        accountId: "public-github",
                                        resourceId: repository,
                                        enabled: true,
                                        authorized: true
                                    })
                                }
                            }
                            var triggers = []
                            if (responsibilityDailySchedule.checked) {
                                sources.push({
                                    sourceId: "local-schedule",
                                    type: "local",
                                    accountId: "local",
                                    resourceId: "daily-review",
                                    enabled: true,
                                    authorized: true
                                })
                                triggers.push({
                                    triggerId: "daily-review",
                                    type: "daily",
                                    time: responsibilityDailyTime.text,
                                    maxCatchUpMinutes: [1, 5, 15, 60, 360, 1440][responsibilityDailyCatchUp.currentIndex],
                                    enabled: true
                                })
                            }
                            if (responsibilityCronSchedule.checked) {
                                for (var cronIndex = 0;
                                     cronIndex < responsibilityCronScheduleModel.count; ++cronIndex) {
                                    var cronId = "cron-review-" + cronIndex
                                    sources.push({
                                        sourceId: "local-schedule",
                                        type: "local",
                                        accountId: "local",
                                        resourceId: cronId,
                                        enabled: true,
                                        authorized: true
                                    })
                                    triggers.push({
                                        triggerId: cronId,
                                        type: "cron",
                                        expression: String(responsibilityCronScheduleModel.get(cronIndex).expression),
                                        maxCatchUpMinutes: [1, 5, 15, 60, 360, 1440][responsibilityCronCatchUp.currentIndex],
                                        enabled: true
                                    })
                                }
                            }
                            var grantExpiryDays = [0, 1, 7, 30][responsibilityGrantExpiry.currentIndex] ?? 0
                            if (grantExpiryDays > 0) {
                                var grantExpiresAtUtc = new Date(Date.now()
                                    + grantExpiryDays * 24 * 60 * 60 * 1000).toISOString()
                                for (var sourceIndex = 0; sourceIndex < sources.length; ++sourceIndex)
                                    sources[sourceIndex].expiresAtUtc = grantExpiresAtUtc
                            }
                            var responsibilitySpec = {
                                title: responsibilityTitle.text,
                                objective: responsibilityObjective.text,
                                successCriteria: responsibilityCriteria.text,
                                mode: "observe",
                                contextGraph: parsedContextGraph.graph,
                                responsePreferences: {
                                    language: ["app", "es", "en"][responsibilityResponseLanguage.currentIndex],
                                    detailLevel: ["concise", "standard", "detailed"][responsibilityResponseDetail.currentIndex],
                                    includeNextSteps: responsibilityIncludeNextSteps.checked
                                },
                                computePolicy: { preferred: ["auto", "cpu", "gpu0", "gpu1", "split"][responsibilityComputePlacement.currentIndex] },
                                budgets: {
                                    wallSeconds: [60, 300, 900, 3600][responsibilityWallBudget.currentIndex],
                                    tokens: [512, 1024, 2048, 4096][responsibilityTokenBudget.currentIndex],
                                    totalTokens: [4096, 8192, 16384, 32768, 65536][responsibilityTotalTokenBudget.currentIndex],
                                    tools: 0,
                                    storageMb: [0, 1, 10, 50][responsibilityStorageBudget.currentIndex],
                                    memoryTokens: [0, 128, 256, 512, 1024][responsibilityMemoryTokenBudget.currentIndex]
                                },
                                retentionDays: [30, 90, 365][responsibilityRetention.currentIndex],
                                maxEventAgeDays: [1, 7, 30, 90][responsibilityEventMaxAge.currentIndex],
                                sources: sources,
                                triggers: triggers
                            }
                            if ((responsibilityDailySchedule.checked || responsibilityCronSchedule.checked)
                                && responsibilityTimeZone.text.trim().length > 0)
                                responsibilitySpec.timeZone = responsibilityTimeZone.text.trim()
                            var result = App.proactiveCoordinator.createResponsibility(responsibilitySpec)
                            if (result.ok) {
                                responsibilityTitle.text = ""
                                responsibilityObjective.text = ""
                                responsibilityCriteria.text = ""
                                responsibilityContextGraphCreateEditor.text = ""
                                responsibilityResponseLanguage.currentIndex = 0
                                responsibilityResponseDetail.currentIndex = 1
                                responsibilityIncludeNextSteps.checked = true
                                responsibilityLocalReminders.checked = false
                                responsibilityLocalFiles.checked = false
                                root.responsibilityLocalWatchPath = ""
                                responsibilityGmailInbox.checked = false
                                responsibilityCalendarPrimary.checked = false
                                responsibilityTasksDefault.checked = false
                                responsibilityGithubReleases.checked = false
                                responsibilityGithubRepositories.text = ""
                                responsibilityDailySchedule.checked = false
                                responsibilityCronSchedule.checked = false
                                responsibilityDailyTime.text = "08:00"
                                responsibilityDailyCatchUp.currentIndex = 5
                                responsibilityCronCatchUp.currentIndex = 1
                                responsibilityCronScheduleModel.clear()
                                responsibilityCronScheduleModel.append({expression: "0 8 * * 1-5"})
                                responsibilityTimeZone.text = ""
                                responsibilityGrantExpiry.currentIndex = 0
                                responsibilityComputePlacement.currentIndex = 0
                                responsibilityWallBudget.currentIndex = 1
                                responsibilityTokenBudget.currentIndex = 0
                                responsibilityTotalTokenBudget.currentIndex = 4
                                responsibilityMemoryTokenBudget.currentIndex = 0
                                responsibilityStorageBudget.currentIndex = 0
                                responsibilityRetention.currentIndex = 1
                                responsibilityEventMaxAge.currentIndex = 2
                                responsibilityCreateError.text = ""
                                responsibilityCreateDialog.close()
                            } else {
                                responsibilityCreateError.text = result.error === "context_graph_invalid"
                                    ? "Revisá el contexto: usá alcances personal/project, evitá relaciones repetidas y respetá los límites indicados."
                                    : String(result.error ?? "No se pudo guardar.")
                            }
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: responsibilityContextGraphDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(560, parent.width - 32)
        height: Math.min(440, parent.height - 48)
        title: "Entidades y relaciones declaradas"
        standardButtons: Dialog.NoButton
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true
                text: "Una relación por línea: alcance | entidad | relación | alcance | entidad. Usá personal o project. Se guarda como contexto declarado por vos y no cuenta como evidencia."
                color: Theme.textMuted
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
            TextArea {
                id: responsibilityContextGraphEditor
                Layout.fillWidth: true
                Layout.fillHeight: true
                Accessible.name: "Relaciones declaradas por el usuario"
                placeholderText: "personal | Cristian | representa | project | Expediente 2026-123"
                color: Theme.textPrimary
                wrapMode: TextEdit.Wrap
                selectByMouse: true
            }
            Text {
                id: responsibilityContextGraphSaveStatus
                Layout.fillWidth: true
                visible: text.length > 0
                text: ""
                color: Theme.warnText
                font.pixelSize: 10
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                LcButton {
                    secondary: true
                    text: "Cancelar"
                    onClicked: responsibilityContextGraphDialog.close()
                }
                LcButton {
                    text: "Guardar relaciones"
                    onClicked: {
                        const parsed = root.parseResponsibilityContextGraphLines(
                            responsibilityContextGraphEditor.text)
                        if (!parsed.ok) {
                            responsibilityContextGraphSaveStatus.text = parsed.error
                            return
                        }
                        if (App.proactiveCoordinator.setResponsibilityContextGraph(
                                root.responsibilityContextGraphId, parsed.graph,
                                root.responsibilityContextGraphVersion)) {
                            responsibilityContextGraphDialog.close()
                        } else {
                            responsibilityContextGraphSaveStatus.text =
                                "No se guardó: revisá los alcances y límites; la responsabilidad puede haber cambiado."
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: proactiveActionDialog
        property string jobId: ""
        property string actionId: ""
        property string commitmentId: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(420, parent.width - 40)
        title: "Recordatorio"
        function openFor(job, action, dueLocal, title, commitment) {
            commitmentId = commitment ?? ""
            jobId = job
            actionId = action
            proactiveActionDue.text = dueLocal
            proactiveActionTitle.text = title
            proactiveActionError.text = ""
            open()
        }
        function save() {
            const result = commitmentId.length > 0
                ? App.confirmCommitment(commitmentId, proactiveActionDue.text, proactiveActionTitle.text)
                : actionId.length > 0
                ? App.editProactiveAction(actionId, proactiveActionDue.text, proactiveActionTitle.text)
                : App.proposeProactiveReminder(jobId, proactiveActionDue.text, proactiveActionTitle.text)
            if (result.ok) close()
            else proactiveActionError.text = String(result.message ?? "No se pudo guardar.")
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text { text: "Qué recordar"; color: Theme.textMuted; font.pixelSize: 11 }
            LcTextField {
                id: proactiveActionTitle
                Layout.fillWidth: true
                maximumLength: 160
                Accessible.name: "Texto del recordatorio"
            }
            Text { text: "Fecha y hora"; color: Theme.textMuted; font.pixelSize: 11 }
            LcTextField {
                id: proactiveActionDue
                Layout.fillWidth: true
                placeholderText: "2027-01-15 09:30"
                Accessible.name: "Fecha y hora local del recordatorio"
            }
            Text {
                id: proactiveActionError
                Layout.fillWidth: true
                visible: text.length > 0
                color: Theme.warnText
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                text: proactiveActionDialog.commitmentId.length > 0
                      ? "Al guardar se crea el recordatorio con esta fecha."
                      : "Queda como propuesta: después tenés que aprobarla en la tarjeta."
                color: Theme.textMuted
                font.pixelSize: 10
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                LcButton { text: "Cancelar"; secondary: true; onClicked: proactiveActionDialog.close() }
                LcButton { text: "Guardar"; onClicked: proactiveActionDialog.save() }
            }
        }
    }
    Dialog {
        id: responsibilityRevokeDialog
        property string responsibilityRevokeId: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 430
        title: "Revocar responsabilidad"
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: App.proactiveCoordinator.revokeResponsibility(
            responsibilityRevokeDialog.responsibilityRevokeId, "Revocada por el usuario.")
        contentItem: Text {
            padding: 16
            text: "Se detendrán nuevos trabajos. Una ejecución en curso quedará incierta para revisión y no se reintentará automáticamente."
            color: Theme.textSecondary
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }
    }
    Dialog {
        id: responsibilityProgressDialog
        property string responsibilityProgressId: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(500, parent.width - 32)
        title: "Actualizar avance"
        standardButtons: Dialog.NoButton
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        contentItem: ColumnLayout {
            spacing: 8
            TextArea {
                id: responsibilityProgress
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                placeholderText: "Avance confirmado"
                color: Theme.textPrimary
                wrapMode: TextEdit.Wrap
            }
            TextField {
                id: responsibilityNextAction
                Layout.fillWidth: true
                placeholderText: "Próximo paso"
                color: Theme.textPrimary
                selectByMouse: true
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                LcButton {
                    secondary: true
                    text: "Cancelar"
                    onClicked: responsibilityProgressDialog.close()
                }
                LcButton {
                    text: "Guardar avance"
                    onClicked: {
                        if (App.proactiveCoordinator.updateProgress(
                                responsibilityProgressDialog.responsibilityProgressId,
                                responsibilityProgress.text, responsibilityNextAction.text))
                            responsibilityProgressDialog.close()
                    }
                }
            }
        }
    }
    ListModel { id: responsibilityPlanDraftModel }
    Dialog {
        id: responsibilityPlanDialog
        property string responsibilityPlanId: ""
        property int responsibilityPlanVersion: 0
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(620, parent.width - 32)
        height: Math.min(650, parent.height - 40)
        title: "Plan por etapas"
        standardButtons: Dialog.NoButton
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: "Definí etapas y marcá su avance. El plan se guarda localmente y sus estados no ejecutan herramientas."
                color: Theme.textSecondary
                font.pixelSize: 11
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: "Etapas"; color: Theme.textPrimary; font.bold: true }
                LcButton {
                    text: "Agregar etapa"
                    secondary: true
                    enabled: responsibilityPlanDraftModel.count < 32
                    Accessible.name: "Agregar etapa al plan"
                    onClicked: responsibilityPlanDraftModel.append({
                        stageId: "", title: "", state: "pending", preconditions: "",
                        verificationCriteria: "", preconditionEvidence: "", verificationEvidence: "",
                        checkpointNote: "", checkpointAtUtc: "", verifiedAtUtc: ""})
                }
            }
            ListView {
                id: responsibilityPlanStageList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: responsibilityPlanDraftModel
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: planStageCard
                    required property int index
                    required property string stageId
                    required property string title
                    required property string state
                    required property string preconditions
                    required property string verificationCriteria
                    required property string preconditionEvidence
                    required property string verificationEvidence
                    required property string checkpointNote
                    required property string checkpointAtUtc
                    required property string verifiedAtUtc
                    readonly property bool legacyCompletion: state === "completed"
                        && verifiedAtUtc.length === 0 && preconditions.length === 0
                        && preconditionEvidence.length === 0 && verificationCriteria.length === 0
                        && verificationEvidence.length === 0
                    width: responsibilityPlanStageList.width
                    height: stageFields.implicitHeight + 16
                    radius: 7
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    ColumnLayout {
                        id: stageFields
                        anchors { fill: parent; margins: 8 }
                        spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: "Etapa " + (planStageCard.index + 1)
                                color: Theme.textMuted
                                font.pixelSize: 10
                            }
                            ComboBox {
                                Layout.preferredWidth: 155
                                Accessible.name: "Estado de la etapa " + (planStageCard.index + 1)
                                model: ["Pendiente", "En curso", "Completa", "Bloqueada"]
                                currentIndex: Math.max(0, ["pending", "in_progress", "completed", "blocked"]
                                    .indexOf(planStageCard.state))
                                enabled: planStageCard.state !== "completed" || planStageCard.legacyCompletion
                                onActivated: {
                                    var states = ["pending", "in_progress", "completed", "blocked"]
                                    responsibilityPlanDraftModel.setProperty(
                                        planStageCard.index, "state", states[currentIndex])
                                    if (states[currentIndex] === "pending") {
                                        responsibilityPlanDraftModel.setProperty(
                                            planStageCard.index, "preconditionEvidence", "")
                                        responsibilityPlanDraftModel.setProperty(
                                            planStageCard.index, "verificationEvidence", "")
                                    }
                                }
                            }
                            Button {
                                text: "Quitar"
                                Accessible.name: "Quitar etapa " + (planStageCard.index + 1)
                                enabled: planStageCard.state === "pending"
                                onClicked: responsibilityPlanDraftModel.remove(planStageCard.index)
                            }
                        }
                        TextField {
                            Layout.fillWidth: true
                            Accessible.name: "Título de la etapa " + (planStageCard.index + 1)
                            placeholderText: "Título de la etapa (obligatorio)"
                            maximumLength: 160
                            text: planStageCard.title
                            enabled: planStageCard.state !== "completed" || planStageCard.legacyCompletion
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "title", text)
                        }
                        TextField {
                            Layout.fillWidth: true
                            Accessible.name: "Precondiciones de la etapa " + (planStageCard.index + 1)
                            placeholderText: "Precondiciones que deben cumplirse antes de iniciar"
                            maximumLength: 1000
                            text: planStageCard.preconditions
                            enabled: planStageCard.state !== "completed" || planStageCard.legacyCompletion
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "preconditions", text)
                        }
                        TextField {
                            Layout.fillWidth: true
                            Accessible.name: "Criterio de verificación de la etapa " + (planStageCard.index + 1)
                            placeholderText: "Qué se comprobará para darla por completa"
                            maximumLength: 1000
                            text: planStageCard.verificationCriteria
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "verificationCriteria", text)
                        }
                        TextField {
                            Layout.fillWidth: true
                            visible: planStageCard.state !== "pending"
                            Accessible.name: "Evidencia de revisión de precondiciones para etapa "
                                + (planStageCard.index + 1)
                            placeholderText: "Revisión de precondiciones: evidencia o motivo del bloqueo"
                            maximumLength: 2048
                            text: planStageCard.preconditionEvidence
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "preconditionEvidence", text)
                        }
                        TextField {
                            Layout.fillWidth: true
                            visible: planStageCard.state === "completed"
                            Accessible.name: "Evidencia de verificación para etapa "
                                + (planStageCard.index + 1)
                            placeholderText: "Resultado comprobado (obligatorio para completar)"
                            maximumLength: 2048
                            text: planStageCard.verificationEvidence
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "verificationEvidence", text)
                        }
                        TextField {
                            Layout.fillWidth: true
                            visible: planStageCard.state !== "pending"
                            Accessible.name: "Checkpoint o traspaso de la etapa "
                                + (planStageCard.index + 1)
                            placeholderText: "Checkpoint para retomar el trabajo (opcional)"
                            maximumLength: 2048
                            text: planStageCard.checkpointNote
                            color: Theme.textPrimary
                            selectByMouse: true
                            onTextEdited: responsibilityPlanDraftModel.setProperty(
                                planStageCard.index, "checkpointNote", text)
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: planStageCard.checkpointAtUtc.length > 0
                            text: "Checkpoint guardado: "
                                + new Date(planStageCard.checkpointAtUtc).toLocaleString()
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                    }
                }
            }
            Text {
                id: responsibilityPlanSaveStatus
                Layout.fillWidth: true
                visible: text.length > 0
                text: ""
                color: Theme.warnText
                font.pixelSize: 10
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                LcButton {
                    secondary: true
                    text: "Cancelar"
                    onClicked: responsibilityPlanDialog.close()
                }
                LcButton {
                    text: "Guardar plan"
                    onClicked: {
                        var stages = []
                        for (var i = 0; i < responsibilityPlanDraftModel.count; ++i) {
                            var stage = responsibilityPlanDraftModel.get(i)
                            stages.push({id: String(stage.stageId),
                                         title: String(stage.title),
                                         state: String(stage.state),
                                         preconditions: String(stage.preconditions),
                                         verificationCriteria: String(stage.verificationCriteria),
                                         preconditionEvidence: String(stage.preconditionEvidence),
                                         verificationEvidence: String(stage.verificationEvidence),
                                         checkpointNote: String(stage.checkpointNote),
                                         verifiedAtUtc: String(stage.verifiedAtUtc)})
                        }
                        if (App.proactiveCoordinator.setResponsibilityPlanStages(
                                responsibilityPlanDialog.responsibilityPlanId, stages,
                                responsibilityPlanDialog.responsibilityPlanVersion)) {
                            responsibilityPlanDialog.close()
                        } else {
                            responsibilityPlanSaveStatus.text =
                                "No se guardó: revisá títulos, precondiciones y evidencia de revisión/verificación. Para completar, iniciá antes la etapa y reabrí el plan si cambió su versión."
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: assistantRetryConfirm
        title: "Confirmar reintento"
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 430
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            App.assistantRuntime.requeueMessage(root._pendingAssistantRetryId, true)
            root._pendingAssistantRetryId = ""
        }
        onRejected: root._pendingAssistantRetryId = ""
        contentItem: Text {
            padding: 16
            text: "El intento anterior pudo haber completado parte de la tarea. Revisá su estado antes de continuar; el reintento puede repetir cambios."
            color: Theme.textSecondary
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }
    }
    Dialog {
        id: cloudKeyPrompt
        property string keyRef: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 460
        height: 230
        leftPadding: 20
        rightPadding: 20
        topPadding: 16
        bottomPadding: 16
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor; border.width: 1 }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "🔑  API key requerida"
                font.pixelSize: 14
                font.bold: true
                color: Theme.textPrimary
            }
        }
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.textSecondary; font.pixelSize: 12
                text: "Este perfil cloud necesita la key «" + cloudKeyPrompt.keyRef + "». "
                      + "Se guarda fuera del repo (no se commitea). Tip: también podés exportarla como variable de entorno con ese nombre."
            }
            LcTextField {
                id: cloudKeyInput; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: "sk-…"
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton { text: "Cancelar"; secondary: true; onClicked: cloudKeyPrompt.close() }
                LcButton {
                    text: "Guardar y arrancar"
                    enabled: cloudKeyInput.text.length > 0 && cloudKeyPrompt.keyRef.length > 0
                    onClicked: {
                        App.setSecret(cloudKeyPrompt.keyRef, cloudKeyInput.text)
                        cloudKeyPrompt.close()
                        App.startAgent(root._pendingCloudProfile)
                    }
                }
            }
        }
    }

    Dialog {
        id: profileSuggestionDialog
        property var recommendation: ({})
        property string pendingText: ""
        property var pendingAttachments: []
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 500
        height: 210
        leftPadding: 20
        rightPadding: 20
        topPadding: 16
        bottomPadding: 16
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            color: Theme.popupBg
            radius: 12
            border.color: Theme.popupBorderColor
            border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.popupHeaderBorder
            }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "Perfil recomendado: " + (profileSuggestionDialog.recommendation.label || "optimizado")
                color: Theme.textPrimary; font { pixelSize: 14; bold: true }
            }
        }
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap
                color: Theme.textSecondary; font.pixelSize: 12
                text: profileSuggestionDialog.recommendation.reason || ""
            }
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap
                color: Theme.textMuted; font.pixelSize: 11
                text: "Se creará una copia editable del perfil actual: temperatura "
                      + profileSuggestionDialog.recommendation.temperature
                      + " · " + profileSuggestionDialog.recommendation.toolCount + " tools · razonamiento "
                      + (profileSuggestionDialog.recommendation.thinking ? "activo" : "desactivado")
                      + ". El perfil original no cambia."
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 54; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle {
                anchors.top: parent.top
                width: parent.width
                height: 1
                color: Theme.popupHeaderBorder
            }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "Ahora no"
                    secondary: true
                    onClicked: {
                        profileSuggestionDialog.close()
                        root.sendAgentNow(profileSuggestionDialog.pendingText,
                                          profileSuggestionDialog.pendingAttachments)
                    }
                }
                LcButton {
                    text: "Crear copia y usar"
                    onClicked: {
                        const id = App.profileManager.createRecommendedAgentProfile(
                            App.activeAgentProfileId, profileSuggestionDialog.recommendation.kind)
                        if (id) App.activeAgentProfileId = id
                        profileSuggestionDialog.close()
                        root.sendAgentNow(profileSuggestionDialog.pendingText,
                                          profileSuggestionDialog.pendingAttachments)
                    }
                }
            }
        }
    }

    // Bandeja local de corridas nativas: los estados uncertain se resuelven
    // explícitamente y los entregables sólo salen del sandbox mediante Save As.
    Dialog {
        id: nativeRunsDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(900, parent.width - 36)
        height: Math.min(680, parent.height - 36)
        leftPadding: 18; rightPadding: 18; topPadding: 14; bottomPadding: 14
        closePolicy: Popup.CloseOnEscape
        onOpened: App.refreshNativeAgentRuns()
        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 52; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "📦 Inbox de corridas nativas"
                color: Theme.textPrimary; font { pixelSize: 14; bold: true }
            }
        }
        contentItem: ColumnLayout {
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: App.nativeUncertainRunCount > 0
                        ? "Hay " + App.nativeUncertainRunCount + " corrida(s) incierta(s): requieren decisión humana."
                        : "Corridas y entregables persistidos localmente."
                    color: App.nativeUncertainRunCount > 0 ? Theme.warnText : Theme.textMuted
                    font.pixelSize: 11; wrapMode: Text.WordWrap
                }
                LcButton {
                    text: "Actualizar"; secondary: true
                    onClicked: App.refreshNativeAgentRuns()
                }
            }
            ListView {
                id: nativeRunsList
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; spacing: 6
                model: App.nativeAgentRuns
                delegate: Rectangle {
                    required property var modelData
                    width: nativeRunsList.width; height: 96; radius: 7
                    color: Theme.inputBg; border.color: Theme.borderColor
                    RowLayout {
                        anchors { fill: parent; margins: 9 }
                        spacing: 9
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 2
                            Text {
                                text: (modelData.status || "") + " · " + (modelData.harnessNamespace || "native")
                                color: modelData.status === "completed" ? Theme.successText
                                     : modelData.status === "uncertain" ? Theme.warnText
                                       : modelData.status === "failed" ? Theme.errorText : Theme.textPrimary
                                font { pixelSize: 12; bold: true }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.objective || modelData.detail || "Sin objetivo"
                                color: Theme.textSecondary; font.pixelSize: 10
                                elide: Text.ElideRight
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.workspace || ""
                                color: Theme.textMuted; font.pixelSize: 9; elide: Text.ElideMiddle
                            }
                        }
                        ColumnLayout {
                            Layout.alignment: Qt.AlignVCenter
                            spacing: 4
                            LcButton {
                                text: "Detalle"; secondary: true
                                onClicked: {
                                    nativeRunDetailDialog.runId = modelData.runId || ""
                                    nativeRunDetailDialog.open()
                                }
                            }
                            LcButton {
                                text: "Abrir carpeta"; secondary: true
                                onClicked: App.openNativeAgentRunDirectory(modelData.runId || "")
                            }
                            LcButton {
                                text: "Cerrar incierta"; danger: true
                                visible: modelData.status === "uncertain"
                                onClicked: App.resolveNativeAgentRun(
                                    modelData.runId || "", "cancelled",
                                    "cancelada explícitamente desde Inbox")
                            }
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent; visible: nativeRunsList.count === 0
                    text: "Todavía no hay corridas nativas persistidas."
                    color: Theme.textMuted; font.pixelSize: 11
                }
            }
        }
        footer: null
    }

    Dialog {
        id: nativeRunDetailDialog
        property string runId: ""
        property var run: ({})
        property var manifest: ({})
        property var events: []
        property string errorText: ""
        property bool allowOverwrite: false
        modal: true; parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2); y: Math.round((parent.height - height) / 2)
        width: Math.min(820, parent.width - 36); height: Math.min(600, parent.height - 36)
        leftPadding: 16; rightPadding: 16; topPadding: 14; bottomPadding: 14
        closePolicy: Popup.CloseOnEscape
        onOpened: {
            run = App.nativeAgentRun(runId)
            manifest = App.nativeAgentDeliverableManifest(runId)
            events = App.nativeAgentRunEvents(runId)
            errorText = ""
            allowOverwrite = false
        }
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 48; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Text {
                anchors { left: parent.left; leftMargin: 18; verticalCenter: parent.verticalCenter }
                text: "Detalle · " + (nativeRunDetailDialog.runId || "corrida")
                color: Theme.textPrimary; font { pixelSize: 13; bold: true }
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: (nativeRunDetailDialog.run.status || "") + " · "
                    + (nativeRunDetailDialog.run.detail || nativeRunDetailDialog.run.objective || "")
                color: Theme.textSecondary; font.pixelSize: 11; wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                text: nativeRunDetailDialog.manifest && nativeRunDetailDialog.manifest.entries
                    ? "Entregables: " + nativeRunDetailDialog.manifest.entries.length
                    : "No hay entregables capturados para esta corrida."
                color: Theme.textMuted; font.pixelSize: 11
            }
            TextArea {
                Layout.fillWidth: true; Layout.preferredHeight: 92
                readOnly: true
                text: nativeRunDetailDialog.events.length > 0
                    ? nativeRunDetailDialog.events.map(function(event) {
                        return "#" + (event.seq || "?") + " · "
                            + (event.kind || "evento") + " · " + (event.ts || "")
                    }).join("\n") : "Sin eventos registrados."
                color: Theme.textMuted; font.pixelSize: 10
                wrapMode: TextArea.WrapAnywhere
                background: Rectangle { color: Theme.inputBg; radius: 6; border.color: Theme.inputBorderColor }
            }
            Text {
                Layout.fillWidth: true; visible: nativeRunDetailDialog.errorText.length > 0
                text: nativeRunDetailDialog.errorText
                color: Theme.errorText; font.pixelSize: 11; wrapMode: Text.WordWrap
            }
            ListView {
                id: nativeDeliverablesList
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; spacing: 5
                model: nativeRunDetailDialog.manifest && nativeRunDetailDialog.manifest.entries
                    ? nativeRunDetailDialog.manifest.entries : []
                delegate: Rectangle {
                    required property var modelData
                    width: nativeDeliverablesList.width; height: 54; radius: 6
                    color: Theme.inputBg; border.color: Theme.borderColor
                    RowLayout {
                        anchors { fill: parent; margins: 8 }
                        Text {
                            Layout.fillWidth: true
                            text: (modelData.status || "") + " · " + (modelData.path || "")
                            color: modelData.stored === false ? Theme.warnText : Theme.textPrimary
                            font.pixelSize: 10; elide: Text.ElideMiddle
                        }
                        LcButton {
                            text: "Guardar como"; secondary: true
                            enabled: modelData.stored !== false
                            onClicked: {
                                root.nativeSaveRunId = nativeRunDetailDialog.runId
                                root.nativeSaveRelativePath = modelData.path || ""
                                nativeSaveDialog.open()
                            }
                        }
                    }
                }
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            RowLayout {
                anchors {
                    left: parent.left; leftMargin: 14
                    right: parent.right; rightMargin: 14
                    verticalCenter: parent.verticalCenter
                }
                LcCheckBox {
                    id: nativeOverwriteCheck
                    text: "Permitir reemplazar destino"
                    checked: nativeRunDetailDialog.allowOverwrite
                    onClicked: nativeRunDetailDialog.allowOverwrite = checked
                    contentItem: Text {
                        text: nativeOverwriteCheck.text
                        color: Theme.textMuted; font.pixelSize: 10
                        leftPadding: nativeOverwriteCheck.indicator.width + 5
                    }
                }
                Item { Layout.fillWidth: true }
                LcButton { text: "Cerrar"; secondary: true; onClicked: nativeRunDetailDialog.close() }
            }
        }
    }

    FileDialog {
        id: nativeSaveDialog
        title: "Guardar entregable"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            const path = selectedFile && selectedFile.toLocalFile
                ? selectedFile.toLocalFile() : String(selectedFile)
            if (!App.saveNativeAgentDeliverable(root.nativeSaveRunId,
                                                root.nativeSaveRelativePath, path,
                                                nativeRunDetailDialog.allowOverwrite)) {
                nativeRunDetailDialog.errorText =
                    "No se pudo guardar. El destino no se pisa automáticamente; elegí otra ruta."
            } else {
                nativeRunDetailDialog.errorText = "Entregable guardado en " + path
            }
        }
    }

    // Corridas largas de Claude Code/Codex: el prompt y los logs quedan en un
    // manifiesto durable, aunque el usuario cierre este diálogo o la app.
    Dialog {
        id: managedRunsDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(820, parent.width - 36)
        height: Math.min(650, parent.height - 36)
        leftPadding: 18; rightPadding: 18; topPadding: 14; bottomPadding: 14
        closePolicy: Popup.CloseOnEscape
        property string selectedRuntime: "claude"
        property bool applyEdits: false
        property string errorText: ""
        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 52; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "🚀 Corridas administradas"
                color: Theme.textPrimary; font { pixelSize: 14; bold: true }
            }
        }
        contentItem: ColumnLayout {
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                Text { text: "Runtime"; color: Theme.textSecondary; font.pixelSize: 12 }
                LcComboBox {
                    id: managedRuntimeCombo
                    Layout.preferredWidth: 150
                    model: ["claude", "codex"]
                    currentIndex: managedRunsDialog.selectedRuntime === "codex" ? 1 : 0
                    onActivated: managedRunsDialog.selectedRuntime = currentValue
                }
                Text {
                    Layout.fillWidth: true
                    text: "Workspace: " + (App.currentAgentProjectDir() || "directorio actual")
                    color: Theme.textMuted; font.pixelSize: 11; elide: Text.ElideMiddle
                }
            }
            TextArea {
                id: managedPrompt
                Layout.fillWidth: true; Layout.preferredHeight: 130
                placeholderText: "Describí la revisión o implementación larga…"
                color: Theme.textPrimary; wrapMode: TextArea.Wrap
                background: Rectangle { color: Theme.inputBg; radius: 6; border.color: Theme.inputBorderColor }
            }
            RowLayout {
                Layout.fillWidth: true
                LcCheckBox {
                    id: managedEditsCheck
                    text: "Permitir ediciones"
                    checked: managedRunsDialog.applyEdits
                    onClicked: managedRunsDialog.applyEdits = checked
                    contentItem: Text { text: managedEditsCheck.text; color: Theme.textPrimary; font.pixelSize: 11
                        leftPadding: managedEditsCheck.indicator.width + 6 }
                }
                Text {
                    Layout.fillWidth: true
                    text: managedRunsDialog.applyEdits
                        ? "Se conserva la aprobación del CLI; no se activa bypass automáticamente."
                        : "Modo plan: lectura y reporte, sin escribir el workspace."
                    color: managedRunsDialog.applyEdits ? Theme.warnText : Theme.textMuted
                    font.pixelSize: 11; wrapMode: Text.WordWrap
                }
                LcButton {
                    text: "Iniciar"
                    enabled: managedPrompt.text.trim().length > 0
                    onClicked: {
                        const id = App.startManagedAgentRun({
                            runtime: managedRunsDialog.selectedRuntime,
                            prompt: managedPrompt.text,
                            workspace: App.currentAgentProjectDir(),
                            applyEdits: managedRunsDialog.applyEdits,
                            approvalMode: App.agentApprovalMode,
                            ownerId: "manual-managed-agent"
                        })
                        if (id.length > 0) {
                            managedPrompt.text = ""
                            managedRunsDialog.errorText = ""
                        } else {
                            managedRunsDialog.errorText = App.managedAgentRunStore.lastError
                        }
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                visible: managedRunsDialog.errorText.length > 0
                text: managedRunsDialog.errorText
                color: Theme.errorText; font.pixelSize: 11; wrapMode: Text.WordWrap
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }
            Text {
                text: "Historial local · " + App.managedAgentRunStore.activeCount + " activa(s)"
                color: Theme.textSecondary; font { pixelSize: 12; bold: true }
            }
            ListView {
                id: managedRunsList
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; spacing: 6
                model: App.managedAgentRunStore.runs
                delegate: Rectangle {
                    required property var modelData
                    width: managedRunsList.width; height: 88; radius: 7
                    color: Theme.inputBg; border.color: Theme.borderColor
                    RowLayout {
                        anchors { fill: parent; margins: 9 }
                        spacing: 9
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 2
                            Text {
                                text: (modelData.runtime || "cli") + " · " + (modelData.status || "")
                                      + (modelData.resultStatus ? " · " + modelData.resultStatus : "")
                                color: modelData.resultStatus === "verified" ? Theme.successText
                                     : ["failed", "stale", "timed_out"].indexOf(modelData.status) >= 0
                                       ? Theme.errorText : Theme.textPrimary
                                font { pixelSize: 12; bold: true }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.summary || modelData.workspace || ""
                                color: Theme.textMuted; font.pixelSize: 10; elide: Text.ElideRight
                            }
                            Text {
                                text: modelData.startedAt || ""
                                color: Theme.textMuted; font.pixelSize: 9
                            }
                        }
                        LcButton {
                            text: "Logs"; secondary: true
                            onClicked: {
                                managedLogDialog.runId = modelData.runId || ""
                                managedLogDialog.open()
                            }
                        }
                        LcButton {
                            text: "Abrir"; secondary: true
                            onClicked: App.openManagedAgentRunDirectory(modelData.runId || "")
                        }
                        LcButton {
                            text: "Parar"; danger: true
                            visible: ["starting", "running", "stopping", "verifying"].indexOf(modelData.status) >= 0
                            onClicked: App.stopManagedAgentRun(modelData.runId || "")
                        }
                        LcButton {
                            text: "Reintentar"; secondary: true
                            visible: ["failed", "cancelled", "timed_out", "stale"].indexOf(modelData.status) >= 0
                            onClicked: App.managedAgentRunStore.retryRun(modelData.runId || "")
                        }
                        LcButton {
                            text: "×"; secondary: true
                            visible: ["starting", "running", "stopping", "verifying"].indexOf(modelData.status) < 0
                            onClicked: App.removeManagedAgentRun(modelData.runId || "")
                        }
                    }
                }
                Text {
                    anchors.centerIn: parent; visible: managedRunsList.count === 0
                    text: "Todavía no hay corridas administradas."
                    color: Theme.textMuted; font.pixelSize: 11
                }
            }
        }
        footer: null
    }

    Dialog {
        id: managedLogDialog
        property string runId: ""
        modal: true; parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2); y: Math.round((parent.height - height) / 2)
        width: Math.min(900, parent.width - 36); height: Math.min(620, parent.height - 36)
        leftPadding: 16; rightPadding: 16; topPadding: 14; bottomPadding: 14
        background: Rectangle { color: Theme.popupBg; radius: 12; border.color: Theme.popupBorderColor }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        contentItem: Flickable {
            clip: true; contentWidth: width; contentHeight: managedLogText.implicitHeight
            Text {
                id: managedLogText
                width: parent.width
                text: App.managedAgentRunLog(managedLogDialog.runId)
                color: Theme.textPrimary; font.family: Theme.codeFont; font.pixelSize: 11
                wrapMode: Text.WrapAnywhere
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                LcButton { text: "Cerrar"; secondary: true; onClicked: managedLogDialog.close() }
            }
        }
    }

    Dialog {
        id: superAgentDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 460
        height: 260
        closePolicy: Popup.CloseOnEscape

        // Cancelar/cerrar: revertir el combo al modo real actual.
        function revertCombo() {
            approvalModeCombo.currentIndex =
                App.agentApprovalMode === "manual" ? 2
                : App.agentApprovalMode === "auto" ? 0
                : App.agentApprovalMode === "super" ? 3 : 1
        }
        onRejected: revertCombo()

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "⚠  Modo Super Agente — riesgoso"
                font { pixelSize: 14; bold: true }
                color: Theme.textPrimary
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "Cancelar"; secondary: true
                    onClicked: { superAgentDialog.revertCombo(); superAgentDialog.close() }
                }
                LcButton {
                    text: "Activar"
                    danger: true
                    onClicked: { App.agentApprovalMode = "super"; superAgentDialog.close() }
                }
            }
        }

        contentItem: Item {
            Text {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 20 }
                text: "El Super Agente tendrá acceso de LECTURA y ESCRITURA a TODAS las " +
                      "carpetas de la computadora y ejecutará comandos de shell SIN pedir " +
                      "permiso.\n\nPuede modificar o borrar archivos fuera del proyecto. " +
                      "Usalo solo si confiás en lo que le pedís.\n\n¿Activar Super Agente?"
                color: Theme.textPrimary
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
    }

    Dialog {
        id: thinkingRestartDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(560, root.width - 48)
        height: 230
        leftPadding: 20
        rightPadding: 20
        topPadding: 16
        bottomPadding: 16
        closePolicy: Popup.CloseOnEscape

        property bool targetEnabled: false
        readonly property bool responseActive: App.agentStreamingIndex >= 0

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "Cambiar pensamiento"
                font { pixelSize: 14; bold: true }
                color: Theme.textPrimary
            }
        }

        contentItem: ColumnLayout {
            spacing: 14
            Text {
                Layout.fillWidth: true
                text: "¿Desea reiniciar el modelo para cambiar la profundidad del pensamiento?"
                color: Theme.textPrimary
                wrapMode: Text.WordWrap
                font.pixelSize: 14
            }
            Text {
                Layout.fillWidth: true
                text: thinkingRestartDialog.targetEnabled
                      ? "Pensar quedará activado. El cambio duro se aplica al relanzar llama-server."
                      : "Pensar quedará desactivado. El cambio duro se aplica al relanzar llama-server."
                color: Theme.textSecondary
                wrapMode: Text.WordWrap
                font.pixelSize: 12
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 58; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "No reiniciar"; secondary: true
                    onClicked: {
                        App.applyThinkingChange(thinkingRestartDialog.targetEnabled, "agent", "none")
                        thinkingRestartDialog.close()
                    }
                }
                LcButton {
                    text: "Reiniciar luego de esta respuesta"; secondary: true
                    enabled: thinkingRestartDialog.responseActive && App.serverRunning
                    onClicked: {
                        App.applyThinkingChange(thinkingRestartDialog.targetEnabled, "agent", "after-response")
                        thinkingRestartDialog.close()
                    }
                }
                LcButton {
                    text: "Reiniciar ahora sin esperar"
                    enabled: App.serverRunning
                    onClicked: {
                        App.applyThinkingChange(thinkingRestartDialog.targetEnabled, "agent", "now")
                        thinkingRestartDialog.close()
                    }
                }
            }
        }
    }

    // La página vive en un StackLayout (no se recrea): re-resolver el harness
    // al mostrarla, conservando siempre la última selección explícita de Agente.
    onVisibleChanged: if (visible && selectedLaunchId.length > 0) resolveHarness(selectedLaunchId)

    function projectDirForSection(sectionName) {
        for (let i = 0; i < App.agentSessions.length; i++) {
            if ((App.agentSessions[i].projectName ?? "") === sectionName)
                return App.agentSessions[i].projectDir ?? ""
        }
        return ""
    }

    function resolveHarness(launchId) {
        // Política: todo perfil usa el agente nativo LlamaAgent. Perfiles viejos sin
        // harness ("none") o con Opencode se normalizan a llamaagent (espeja
        // AppController::normalizeHarnessAdapter para que la UI no quede grisada).
        if (!launchId || launchId.length === 0) {
            resolvedAdapter = "llamaagent"; resolvedAdapterLabel = "LlamaAgent"; return
        }
        const lp = App.profileManager.getLaunchProfile(launchId)
        const harnessId = lp.harnessProfileId ?? ""
        let a = ""
        if (harnessId.length > 0)
            a = App.profileManager.getHarness(harnessId).adapter ?? ""
        a = (a || "").trim()
        if (a === "" || a === "none" || a === "opencode")
            a = "llamaagent"
        resolvedAdapter = a
        resolvedAdapterLabel = a === "llamaagent" ? "LlamaAgent" : a
    }

    function estimateTokens(text) {
        const n = String(text ?? "").trim().length
        return n <= 0 ? 0 : Math.ceil(n / 4)
    }

    function formatDuration(ms) {
        const v = Math.max(0, Math.floor(ms || 0))
        if (v < 1000) return v + "ms"
        return (v / 1000).toFixed(2) + "s"
    }

    // Razonamiento del modelo: el backend lo manda envuelto en <think>…</think>
    // para que la UI lo muestre aparte. Mientras llega por streaming el bloque
    // puede estar abierto todavía (sin </think>).
    property var thinkExpanded: ({})
    function splitThink(text) {
        const t = String(text ?? "")
        let think = "", body = t, open = false
        const re = /<think>([\s\S]*?)<\/think>/g
        let m
        while ((m = re.exec(t)) !== null) {
            const part = (m[1] ?? "").trim()
            if (part.length > 0) think += (think.length > 0 ? "\n\n" : "") + part
        }
        body = t.replace(/<think>[\s\S]*?<\/think>/g, "")
        const unclosed = body.indexOf("<think>")
        if (unclosed >= 0) {
            const part = body.slice(unclosed + 7).trim()
            if (part.length > 0) think += (think.length > 0 ? "\n\n" : "") + part
            body = body.slice(0, unclosed)
            open = true
        }
        return { think: think, body: body.trim(), open: open }
    }

    function formatMeta(modelData) {
        try {
            if (!modelData) return ""
            if (String(modelData.role ?? "") === "diff") return ""
            let ts = Number(modelData.completedAt ?? modelData.createdAt ?? 0)
            if (!isFinite(ts) || ts <= 0) return ""
            if (ts < 1000000000000) ts *= 1000 // si vino en segundos
            const d = new Date(ts)
            if (isNaN(d.getTime())) return ""
            const pad = n => (n < 10 ? "0" : "") + n
            const date = d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate())
            const hms = pad(d.getHours()) + ":" + pad(d.getMinutes()) + ":" + pad(d.getSeconds())
            const content = String(modelData.content ?? "")
            const rawTokens = Number(modelData.tokens ?? estimateTokens(content))
            const tokens = isFinite(rawTokens) && rawTokens >= 0 ? Math.floor(rawTokens) : estimateTokens(content)
            // El mensaje del usuario no es generación de un LLM: ms/tps no aplican.
            if (String(modelData.role ?? "") === "user")
                return date + " - " + hms + " - tok " + tokens
            let elapsedMs = Number(modelData.elapsedMs ?? 0)
            if (!isFinite(elapsedMs) || elapsedMs < 0) {
                const started = Number(modelData.createdAt ?? 0)
                const ended = Number(modelData.completedAt ?? 0)
                elapsedMs = (isFinite(started) && isFinite(ended) && ended >= started) ? (ended - started) : 0
            }
            const rawTps = Number(modelData.tps ?? (elapsedMs > 0 ? (tokens * 1000.0 / elapsedMs) : 0))
            const tps = isFinite(rawTps) && rawTps >= 0 ? rawTps : 0
            return date + " - " + hms + " - tok " + tokens + " - " + formatDuration(elapsedMs) + " - " + tps.toFixed(2) + " tps"
        } catch (e) {
            return ""
        }
    }

    Component.onCompleted: {
        syncAgentMessageModel()
        tryRestoreSessionsPanel()
        // Restaurar la última selección explícita de Agente. El launch activo
        // sólo es fallback para instalaciones que todavía no guardaron esa clave.
        let target = App.preferredAgentLaunchId()
        if (!target || target.length === 0)
            target = App.activeLaunchId
        if (!target || target.length === 0)
            target = App.readSetting("lastLaunchId", "")
        if (!target || target.length === 0) {
            const menu = App.profileManager.launchProfilesForMenu()
            if (menu.length > 0) target = menu[0].id ?? ""
        }
        if (target && target.length > 0) {
            selectedLaunchId = target
            profileCombo.currentIndex = profileCombo.indexOfValue(target)
            resolveHarness(target)
        }
        restoreCurrentSessionModes()
    }

    function markActivity() {
        lastAgentActivityMs = Date.now()
        idleSeconds = 0
    }

    Connections {
        target: App
        function syncLocalLaunchSelection() {
            const target = App.preferredAgentLaunchId()
            if (!target || target.length === 0 || target === root.selectedLaunchId)
                return
            root.selectedLaunchId = target
            profileCombo.currentIndex = profileCombo.indexOfValue(target)
            root.resolveHarness(target)
        }
        function onActiveLaunchIdChanged() { syncLocalLaunchSelection() }
        function onServerRunningChanged() { syncLocalLaunchSelection() }
        function onAgentMessagesChanged() {
            root.syncAgentMessageModel()
            root.markActivity()
        }
        function onAgentSessionsChanged() { root.restoreCurrentSessionModes() }
        function onAgentApprovalModeChanged() { root.persistCurrentSessionModes() }
        function onActiveAgentProfileChanged() { root.persistCurrentSessionModes() }
        function onAgentPendingToolChanged() { root.markActivity() }
        function onAgentLogChanged() { root.markActivity() }
        function onAgentRunningChanged() { root.markActivity() }
        // El streaming (texto Y args de tool) emite agentStreamingChanged en cada
        // delta pero NO messagesChanged: sin esto el badge marcaba "Sin actividad"
        // mientras el modelo generaba una tool grande (parecía colgado).
        function onAgentStreamingChanged() { root.markActivity() }
    }

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: {
            if (!App.agentRunning) {
                idleSeconds = 0
                return
            }
            idleSeconds = Math.floor((Date.now() - lastAgentActivityMs) / 1000)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── Header ──────────────────────────────────────────────────────────
        // Flow, no RowLayout: con la ventana angosta (o con todos los botones de
        // LlamaAgent visibles) lo que no entra baja a otra fila en vez de salirse
        // de la pantalla — antes "Iniciar agente" quedaba fuera de vista. Cada
        // celda mide headerRowH para que los controles de una fila queden alineados.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: headerFlow.implicitHeight + 14
            color: Theme.baseBg
            readonly property int headerRowH: 34

            Flow {
                id: headerFlow
                anchors {
                    left: parent.left; right: parent.right; top: parent.top
                    leftMargin: 16; rightMargin: 12 + root.windowControlsReserve; topMargin: 7
                }
                spacing: 8

                Text {
                    height: parent.parent.headerRowH
                    verticalAlignment: Text.AlignVCenter
                    text: (App.langV, App.l("agent.title"))
                    color: Theme.textPrimary
                    font { pixelSize: 15; bold: true }
                }

                LcButton {
                    width: 94
                    height: parent.parent.headerRowH
                    text: "Actividad"
                    secondary: true
                    onClicked: assistantActivityDialog.open()
                }

                LcComboBox {
                    id: profileCombo
                    width: 200
                    height: parent.parent.headerRowH
                    // Menú ordenado: favoritos (★) arriba; displayName = alias - name.
                    property var launchMenu: App.profileManager.launchProfilesForMenu()
                    Connections {
                        target: App.profileManager
                        function onLaunchesChanged() {
                            const sel = profileCombo.currentValue
                            profileCombo.launchMenu = App.profileManager.launchProfilesForMenu()
                            const i = profileCombo.indexOfValue(sel)
                            if (i >= 0) profileCombo.currentIndex = i
                        }
                    }
                    model: launchMenu
                    textRole: "displayName"
                    valueRole: "id"
                    enabled: !App.agentRunning
                    background: Rectangle { color: Theme.inputBg; radius: 6; border.color: Theme.borderColor }
                    contentItem: Text {
                        text: profileCombo.displayText.length > 0 ? profileCombo.displayText : "—"
                        color: Theme.textPrimary; font.pixelSize: 12; leftPadding: 8
                        verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                    }
                    onCurrentValueChanged: {
                        selectedLaunchId = currentValue ?? ""
                        resolveHarness(selectedLaunchId)
                    }
                    onActivated: {
                        if (currentValue) {
                            App.writeSetting("lastAgentLaunchId", currentValue)
                            App.writeSetting("lastLaunchId", currentValue)
                        }
                    }
                }

                Item {
                    visible: resolvedAdapter !== "none" && resolvedAdapterLabel.length > 0
                    width: adapterBadge.width
                    height: parent.parent.headerRowH
                    Rectangle {
                        id: adapterBadge
                        anchors.verticalCenter: parent.verticalCenter
                        height: 22; radius: 4; color: Theme.highlight
                        width: adapterLabel.implicitWidth + 16
                        Text {
                            id: adapterLabel
                            anchors.centerIn: parent
                            text: resolvedAdapterLabel
                            color: Theme.accent
                            font { pixelSize: 11; bold: true }
                        }
                    }
                }

                // Estado: punto + texto (+ barra de carga del modelo con %).
                Item {
                    width: statusRow.width
                    height: parent.parent.headerRowH
                    Row {
                        id: statusRow
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 8; height: 8; radius: 4
                            color: App.agentRunning && !root.modelLoading ? Theme.successText
                                 : (App.agentStarting || root.modelLoading) ? Theme.warnText : Theme.errorText
                        }
                        Text {
                            id: agentStatusText
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, 320)
                            text: {
                                const _lang = App.langV
                                const prefix = resolvedAdapter !== "none" && resolvedAdapterLabel.length > 0
                                    ? resolvedAdapterLabel + " · " : ""
                                if (root.modelLoading)
                                    return prefix + App.modelLoadStatus.label
                                if (App.agentStarting)
                                    return prefix + "Iniciando agente..."
                                if (!App.agentRunning) return App.l("agent.stopped")
                                const title = App.opencodeSessionTitle ?? ""
                                const base  = App.activeAgentAdapter + " · " + App.l("agent.running")
                                return title.length > 0 ? (base + "  —  " + title) : base
                            }
                            color: App.agentRunning && !root.modelLoading ? Theme.successText
                                 : (App.agentStarting || root.modelLoading) ? Theme.warnText : Theme.textMuted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            visible: root.modelLoading && root.modelLoadPercent >= 0
                            anchors.verticalCenter: parent.verticalCenter
                            width: 70; height: 6; radius: 3
                            color: Theme.inputBg
                            border.color: Theme.borderColor
                            Rectangle {
                                width: parent.width * Math.max(0, root.modelLoadPercent) / 100
                                height: parent.height; radius: 3
                                color: Theme.warnText
                                Behavior on width { NumberAnimation { duration: 400 } }
                            }
                        }
                    }
                }
                Item {
                    visible: App.agentRunning || App.agentStarting
                    width: activityChip.width
                    height: parent.parent.headerRowH
                    Rectangle {
                        id: activityChip
                        anchors.verticalCenter: parent.verticalCenter
                        width: activityText.implicitWidth + 16
                        height: 24
                        radius: 6
                        color: Theme.inputBg
                        border.color: root.activityColor
                        border.width: 1
                        Text {
                            id: activityText
                            anchors.centerIn: parent
                            text: root.activityLabel
                            color: root.activityColor
                            font.pixelSize: 11
                        }
                    }
                }

                // View toggle tabs
                Item {
                    width: viewTabs.width
                    height: parent.parent.headerRowH
                Row {
                    id: viewTabs
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 0
                    Repeater {
                        model: ["Vista Agente", "Vista terminal"]
                        Rectangle {
                            width: tabLabel.implicitWidth + 20
                            height: 28
                            radius: 4
                            color: root.currentView === index ? Theme.highlight : "transparent"
                            border.color: root.currentView === index ? Theme.accent : Theme.borderColor
                            border.width: 1
                            Text {
                                id: tabLabel
                                anchors.centerIn: parent
                                text: modelData
                                color: root.currentView === index ? Theme.accent : Theme.textMuted
                                font { pixelSize: 11; bold: root.currentView === index }
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.currentView = index
                            }
                        }
                    }
                }
                }

                // Indicador de contexto (tokens usados / n_ctx).
                Item {
                    visible: App.agentContextLimit > 0 && App.agentRunning
                    width: contextChip.width
                    height: parent.parent.headerRowH
                Rectangle {
                    id: contextChip
                    anchors.verticalCenter: parent.verticalCenter
                    width: App.agentContextPruneEvents > 0 ? 174 : 130
                    height: 26
                    radius: 6
                    color: Theme.inputBg
                    border.color: Theme.borderColor
                    readonly property real frac: App.agentContextLimit > 0
                        ? Math.min(1, App.agentContextUsed / App.agentContextLimit) : 0
                    Rectangle {
                        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: 1 }
                        width: (parent.width - 2) * parent.frac
                        radius: 6
                        color: parent.frac > 0.9 ? Theme.errorText
                             : parent.frac > 0.7 ? Theme.warnText : Theme.accent
                        opacity: 0.35
                    }
                    Text {
                        anchors.centerIn: parent
                        text: "ctx " + App.agentContextUsed + "/" + App.agentContextLimit
                              + (App.agentContextPruneEvents > 0
                                 ? " · −" + App.agentContextPruned : "")
                        color: Theme.textSecondary; font { pixelSize: 11; family: Theme.codeFont }
                    }
                    MouseArea {
                        id: contextHover
                        anchors.fill: parent
                        hoverEnabled: true
                    }
                    ToolTip.visible: contextHover.containsMouse
                    ToolTip.text: "Memoria de trabajo: " + App.agentContextUsed + " tokens"
                                  + "\nTranscript completo: " + App.agentContextTranscript
                                  + "\nAhorro acumulado: " + App.agentContextPruned
                                  + " tokens en " + App.agentContextPruneEvents + " eventos"
                }
                }

                // Política de aprobación de herramientas.
                LcComboBox {
                    id: approvalModeCombo
                    visible: resolvedAdapter === "opencode" || resolvedAdapter === "llamaagent"
                    width: 170
                    height: parent.parent.headerRowH
                    model: [
                        { key: "auto",   label: "Aprobar todo" },
                        { key: "ask",    label: "Pedir escritura" },
                        { key: "manual", label: "Pedir todo" },
                        { key: "super",  label: "Super Agente ⚠" },
                        { key: "plan",   label: "Plan (solo lectura)" }
                    ]
                    textRole: "label"
                    valueRole: "key"
                    // indexOfValue() no es fiable con model de objetos JS (devuelve -1
                    // y el combo cae a índice 0 mostrando "Aprobar todo" aunque el modo
                    // real sea "ask"). Mapeo explícito para que UI y backend coincidan.
                    currentIndex: App.agentApprovalMode === "manual" ? 2
                                  : App.agentApprovalMode === "auto" ? 0
                                  : App.agentApprovalMode === "super" ? 3
                                  : App.agentApprovalMode === "plan" ? 4 : 1
                    onActivated: {
                        if (currentValue === "super" && App.agentApprovalMode !== "super") {
                            superAgentDialog.open()   // confirmar antes de aplicar
                        } else {
                            App.agentApprovalMode = currentValue
                        }
                    }
                    background: Rectangle { color: Theme.inputBg; radius: 6; border.color: Theme.borderColor }
                    contentItem: Text {
                        text: approvalModeCombo.displayText
                        color: Theme.textPrimary; font.pixelSize: 12
                        leftPadding: 10
                        rightPadding: 4
                        verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                    }
                }
                Text {
                    visible: resolvedAdapter === "llamaagent"
                    height: parent.parent.headerRowH
                    verticalAlignment: Text.AlignVCenter
                    readonly property var sandbox: {
                        const modeDependency = App.agentApprovalMode
                        return App.agentSandboxStatus()
                    }
                    text: App.agentApprovalMode === "super" ? "⚠ Sin sandbox" : "🛡 Workspace"
                    color: App.agentApprovalMode === "super" ? Theme.warnText : Theme.textMuted
                    font.pixelSize: 10
                    ToolTip.visible: sandboxMA.containsMouse
                    ToolTip.text: (sandbox.detail ?? "") + "\nSO enforced: "
                                  + ((sandbox.osEnforced ?? false) ? "sí" : "no")
                    MouseArea { id: sandboxMA; anchors.fill: parent; hoverEnabled: true }
                }
                // Perfil de agente activo (capacidades + directivas). Override vivo
                // de la sesión; no pisa el del perfil de lanzamiento.
                LcComboBox {
                    id: agentProfileCombo
                    visible: resolvedAdapter === "llamaagent"
                    width: 150
                    height: parent.parent.headerRowH
                    model: App.profileManager.agentProfiles
                    textRole: "name"; valueRole: "profileId"
                    currentIndex: Math.max(0, indexOfValue(App.activeAgentProfileId))
                    onActivated: App.activeAgentProfileId = currentValue
                    background: Rectangle { color: Theme.inputBg; radius: 6; border.color: Theme.borderColor }
                    contentItem: Text {
                        text: "🤖 " + agentProfileCombo.displayText
                        color: Theme.textPrimary; font.pixelSize: 12
                        leftPadding: 10
                        rightPadding: 4
                        verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                    }
                }
                LcCheckBox {
                    id: agentThinkingCheck
                    visible: resolvedAdapter === "llamaagent"
                    height: parent.parent.headerRowH
                    text: "Pensar"
                    checkable: false
                    checked: App.thinkingEnabled
                    onClicked: {
                        thinkingRestartDialog.targetEnabled = !App.thinkingEnabled
                        thinkingRestartDialog.open()
                    }
                    contentItem: Text {
                        text: agentThinkingCheck.text
                        color: Theme.textPrimary; font.pixelSize: 12
                        leftPadding: agentThinkingCheck.indicator.width + 6
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                LcButton {
                    text: "🧩 Skills"
                    visible: resolvedAdapter === "llamaagent"
                    onClicked: {
                        root.portableSkillRows = App.portableSkills()
                        root.selectedPortableSkill = ({})
                        skillsDialog.open()
                    }
                }
                LcButton {
                    text: "👥 Sala"
                    secondary: true
                    visible: resolvedAdapter === "llamaagent"
                    onClicked: {
                        if ((App.agentRoomStore.currentRoomId ?? "").length === 0)
                            App.createAgentRoom("Sala de " + (App.opencodeSessionTitle || "trabajo"), "")
                        roomDialog.open()
                    }
                }
                LcButton {
                    text: "🧠 Memoria"
                    secondary: true
                    visible: (resolvedAdapter === "llamaagent" || resolvedAdapter === "opencode")
                    onClicked: {
                        memoryDialog.text = App.readAgentMemory("")
                        memoryDialog.open()
                    }
                }
                LcButton {
                    text: "⚙ Agente"
                    secondary: true
                    visible: resolvedAdapter === "llamaagent"
                    onClicked: {
                        agentTuningSystem.text = App.agentSystemPrompt
                        agentTuningPerm.text = App.agentPermRules
                        agentTuningTemp.text = App.agentTemperature >= 0 ? String(App.agentTemperature) : ""
                        agentTuningDialog.open()
                    }
                }
                LcButton {
                    text: "⚙ Config opencode"
                    secondary: true
                    visible: resolvedAdapter === "opencode"
                    onClicked: {
                        opencodeConfigDialog.projectDir = App.currentAgentProjectDir()
                        opencodeConfigDialog.open()
                    }
                }
                LcButton {
                    text: "Ver log nativo"
                    secondary: true
                    visible: resolvedAdapter.length > 0 && resolvedAdapter !== "none"
                    onClicked: App.openAgentLogDir(resolvedAdapter)
                }
                LcButton {
                    text: "Abrir logs runtime"
                    secondary: true
                    onClicked: App.openRuntimeLogDir()
                }
                LcButton {
                    text: "🚀 Corridas"
                    secondary: true
                    onClicked: managedRunsDialog.open()
                }
                LcButton {
                    text: "📦 Inbox"
                    secondary: true
                    onClicked: nativeRunsDialog.open()
                }
                LcButton {
                    text: {
                        const _lang = App.langV
                        if (App.agentStarting) return "Iniciando agente..."
                        return App.agentRunning ? App.l("agent.stop") : App.l("agent.start")
                    }
                    danger: App.agentRunning || App.agentStarting
                    enabled: selectedLaunchId.length > 0
                    onClicked: {
                        if (App.agentRunning || App.agentStarting) {
                            App.stopAgentByUser()
                        } else {
                            root.startSelectedAgent()
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

        Rectangle {
            Layout.fillWidth: true; height: 32
            visible: selectedLaunchId.length > 0
                     && (resolvedAdapter === "none" || resolvedAdapterLabel.length === 0)
                     && !App.agentRunning && !App.agentStarting
            color: Theme.surfaceBg
            Text {
                anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: 16 }
                text: (App.langV, App.l("agent.noHarness"))
                color: Theme.textMuted; font.pixelSize: 12
            }
        }

        Rectangle {
            Layout.fillWidth: true; height: 32
            visible: resolvedAdapter !== "none" && resolvedAdapterLabel.length > 0
                     && !(App.harnessCheckV, App.isHarnessInstalled(resolvedAdapter))
                     && !App.agentRunning && !App.agentStarting
            color: Theme.errorBg
            Text {
                anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: 16 }
                text: (App.langV, App.l("agent.notInstalled"))
                color: Theme.errorText; font.pixelSize: 12
            }
        }

        // Aviso de tool-calling del perfil activo (cookbook + chat-template).
        ToolSupportBanner {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            visible: App.agentRunning && App.activeProfileToolSupport !== "supported"
            support: App.activeProfileToolSupport
        }

        // ── Body ─────────────────────────────────────────────────────────────
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // ── Sessions panel ───────────────────────────────────────────────
            Rectangle {
                Layout.preferredWidth: root.sessionsPanelWidth
                Layout.fillHeight: true
                visible: App.agentRunning && root.currentView === 0
                color: Theme.surfaceBg
                border.color: Theme.divider
                border.width: 0

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        Layout.fillWidth: true
                        height: 40
                        color: Theme.baseBg

                        RowLayout {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 8 }
                            spacing: 6
                            Text {
                                text: "Sesiones"
                                color: Theme.textPrimary
                                font { pixelSize: 12; bold: true }
                                Layout.fillWidth: true
                            }
                            LcButton {
                                text: "↻"
                                secondary: true
                                implicitWidth: 28
                                implicitHeight: 24
                                onClicked: App.refreshOpencodeSessionList()
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

                    // ── Nueva sesión ──────────────────────────────────────────
                    Rectangle {
                        id: newSessionBtn
                        Layout.fillWidth: true
                        height: 40
                        color: "transparent"
                        RowLayout {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                            spacing: 6
                            Text { text: "💬"; font.pixelSize: 11 }
                            Text {
                                text: "Nueva sesión"
                                color: Theme.textMuted
                                font.pixelSize: 12
                                Layout.fillWidth: true
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            hoverEnabled: true
                            onEntered: newSessionBtn.color = Theme.highlight
                            onExited:  newSessionBtn.color = "transparent"
                            onClicked: App.newOpencodeSession()
                        }
                    }

                    // ── Nuevo proyecto ────────────────────────────────────────
                    Rectangle {
                        id: newProjectBtnTop
                        Layout.fillWidth: true
                        height: 40
                        color: "transparent"
                        RowLayout {
                            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                            spacing: 6
                            Text { text: "📁"; font.pixelSize: 11 }
                            Text {
                                text: "Nuevo proyecto"
                                color: Theme.textMuted
                                font.pixelSize: 12
                                Layout.fillWidth: true
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            hoverEnabled: true
                            onEntered: newProjectBtnTop.color = Theme.highlight
                            onExited:  newProjectBtnTop.color = "transparent"
                            onClicked: {
                                const dir = App.pickDirectory("Elegí la carpeta del proyecto")
                                if (dir.length === 0) return
                                App.changeAgentProject(dir)
                                // Si el agente no está corriendo, arrancarlo en esa carpeta.
                                if (!App.agentRunning && selectedLaunchId.length > 0)
                                    App.startAgent(selectedLaunchId)
                            }
                        }
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

                    ListView {
                        id: sessionsList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: App.agentSessions
                        ScrollBar.vertical: LcScrollBar { id: sessionsScrollBar; policy: ScrollBar.AsNeeded }

                        section.property: "projectName"
                        section.criteria: ViewSection.FullString

                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 32
                            visible: sessionsList.count === 0
                            text: "Sin sesiones todavía.\nUsá + o ↻ para empezar."
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }

                        section.delegate: Rectangle {
                            width: sessionsList.width
                            height: 28
                            color: Theme.baseBg

                            // Click derecho → menú de proyecto (borrar proyecto + chats).
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                onClicked: {
                                    agentProjectCtxMenu.projectName = section
                                    agentProjectCtxMenu.projectDir = root.projectDirForSection(section)
                                    agentProjectCtxMenu.popup()
                                }
                            }

                            RowLayout {
                                // Reservar ancho del scrollbar cuando está visible para que
                                // no se superponga con el botón "+".
                                anchors { fill: parent; leftMargin: 8
                                          rightMargin: 6 + (sessionsScrollBar.visible ? sessionsScrollBar.width : 0) }
                                spacing: 4
                                Text { text: "📁"; font.pixelSize: 10 }
                                Text {
                                    Layout.fillWidth: true
                                    text: section
                                    color: Theme.textMuted
                                    font { pixelSize: 10; bold: true }
                                    elide: Text.ElideLeft
                                }
                                // "+" per project → new session in this project
                                Rectangle {
                                    width: 20; height: 20; radius: 4
                                    color: addSessionHover.containsMouse ? Theme.highlight : "transparent"
                                    Text {
                                        anchors.centerIn: parent
                                        text: "+"
                                        color: Theme.textMuted
                                        font { pixelSize: 13; bold: true }
                                    }
                                    MouseArea {
                                        id: addSessionHover
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: App.newOpencodeSessionInProject(root.projectDirForSection(section))
                                    }
                                }
                            }
                        }

                        delegate: Rectangle {
                            width: sessionsList.width
                            height: 52
                            color: modelData.id === (App.opencodeSessionId ?? "")
                                   ? Theme.highlight : "transparent"

                            Rectangle {
                                width: 3; height: parent.height
                                color: modelData.id === (App.opencodeSessionId ?? "")
                                       ? Theme.accent : "transparent"
                            }

                            ColumnLayout {
                                anchors {
                                    verticalCenter: parent.verticalCenter
                                    left: parent.left; leftMargin: 14
                                    right: parent.right; rightMargin: 8
                                }
                                spacing: 2
                                Text {
                                    Layout.fillWidth: true
                                    text: {
                                        const t = modelData.title ?? ""
                                        const branch = (modelData.depth ?? 0) > 0 ? "↳ " : ""
                                        return branch + (t.length > 0 ? t : "Nueva sesión")
                                    }
                                    color: modelData.id === (App.opencodeSessionId ?? "")
                                           ? Theme.accent : Theme.textPrimary
                                    font { pixelSize: 12; bold: modelData.id === (App.opencodeSessionId ?? "") }
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: {
                                        const ms = modelData.created ?? 0
                                        const state = modelData.runtimeState ?? "idle"
                                        if (state === "running") return "● Trabajando"
                                        if (state === "queued") return "○ En cola (" + (modelData.queuedCount ?? 0) + ")"
                                        return ms > 0 ? new Date(ms).toLocaleDateString(Qt.locale(), "d MMM yyyy") : ""
                                    }
                                    color: (modelData.runtimeState ?? "idle") === "running"
                                           ? Theme.successText : Theme.textMuted
                                    font.pixelSize: 10
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onClicked: (mouse) => {
                                    if (mouse.button === Qt.RightButton) {
                                        sessionCtxMenu.sessionId = modelData.id
                                        sessionCtxMenu.sessionTitle = (modelData.title ?? "")
                                        sessionCtxMenu.popup()
                                    } else {
                                        App.switchOpencodeSession(modelData.id)
                                    }
                                }
                            }
                        }

                        Menu {
                            id: sessionCtxMenu
                            property string sessionId: ""
                            property string sessionTitle: ""
                            MenuItem {
                                text: "Renombrar sesión"
                                onTriggered: if (sessionCtxMenu.sessionId.length > 0) {
                                    agentRenameDialog.targetId = sessionCtxMenu.sessionId
                                    agentRenameField.text = sessionCtxMenu.sessionTitle
                                    agentRenameDialog.open()
                                }
                            }
                            MenuItem {
                                text: "Bifurcar (fork)"
                                onTriggered: if (sessionCtxMenu.sessionId.length > 0)
                                    App.forkOpencodeSession(sessionCtxMenu.sessionId)
                            }
                            MenuSeparator {}
                            MenuItem {
                                text: "Borrar sesión"
                                onTriggered: if (sessionCtxMenu.sessionId.length > 0) {
                                    agentDeleteDialog.targetId = sessionCtxMenu.sessionId
                                    agentDeleteDialog.sessionTitle = sessionCtxMenu.sessionTitle
                                    agentDeleteDialog.open()
                                }
                            }
                        }
                    }

                }
            }

            // ── Handle de redimensión del panel de sesiones ──────────────────
            Item {
                id: sessionsResizeHandle
                Layout.preferredWidth: 10
                Layout.fillHeight: true
                visible: App.agentRunning && root.currentView === 0

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: sessionsResizeMouse.pressed || sessionsResizeHover.hovered ? 3 : 1
                    height: parent.height
                    color: sessionsResizeMouse.pressed || sessionsResizeHover.hovered
                           ? Theme.accent : Theme.divider
                }

                HoverHandler {
                    id: sessionsResizeHover
                    cursorShape: Qt.SplitHCursor
                }

                MouseArea {
                    id: sessionsResizeMouse
                    anchors.fill: parent
                    cursorShape: Qt.SplitHCursor
                    property real pressRootX: 0
                    property int pressWidth: root.sessionsPanelWidth
                    onPressed: function(mouse) {
                        pressRootX = mapToItem(root, mouse.x, mouse.y).x
                        pressWidth = root.sessionsPanelWidth
                    }
                    onPositionChanged: function(mouse) {
                        if (!pressed) return
                        const currentRootX = mapToItem(root, mouse.x, mouse.y).x
                        root.sessionsPanelWidth = root.clampSessionsWidth(pressWidth + currentRootX - pressRootX)
                    }
                    onReleased: {
                        root._spRestored = true
                        root._savedSessionsWidth = root.sessionsPanelWidth
                        App.writeSetting("agentSessionsPanelWidth", root.sessionsPanelWidth)
                    }
                }
            }

            // ── Main content area ────────────────────────────────────────────
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

            // ── Vista Agente (chat) ───────────────────────────────────────────
            Item {
                anchors.fill: parent
                visible: root.currentView === 0

                // Estado bloqueado: servidor caído o modelo aún cargando.
                Rectangle {
                    anchors.centerIn: parent
                    z: 5
                    visible: App.thinkingRestarting || App.agentStarting || root.modelLoading
                             || (App.agentRunning && (!App.backendAvailable || (App.serverRunning && !App.serverReady)))
                    radius: 10
                    color: Theme.surfaceBg
                    border.color: Theme.borderColor
                    implicitWidth: Math.max(agentLoadingRow.implicitWidth, 260) + 32
                    implicitHeight: agentLoadingCol.implicitHeight + 24
                    Column {
                        id: agentLoadingCol
                        anchors.centerIn: parent
                        spacing: 10
                    Row {
                        id: agentLoadingRow
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 10
                        Rectangle {
                            width: 10; height: 10; radius: 5
                            anchors.verticalCenter: parent.verticalCenter
                            color: Theme.warnText
                            SequentialAnimation on opacity {
                                running: parent.parent.visible
                                loops: Animation.Infinite
                                NumberAnimation { to: 0.3; duration: 600 }
                                NumberAnimation { to: 1.0; duration: 600 }
                            }
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: App.thinkingRestarting
                                ? "Recargando modelo para aplicar el nivel de pensamiento..."
                                : App.hybridStatus.length > 0
                                ? App.hybridStatus
                                : root.modelLoading
                                ? App.modelLoadStatus.label
                                : App.agentStarting
                                ? "Iniciando agente..."
                                : !App.backendAvailable
                                ? "Servidor no disponible. Iniciá el modelo en Lanzar."
                                : "Cargando modelo..."
                            color: Theme.textSecondary; font.pixelSize: 14
                        }
                    }
                    // Barra de carga del modelo; "estimado" cuando el % sale del
                    // tiempo de la carga anterior y no del log del server.
                    Column {
                        visible: root.modelLoading && root.modelLoadPercent >= 0
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 4
                        Rectangle {
                            width: 260; height: 8; radius: 4
                            color: Theme.inputBg
                            border.color: Theme.borderColor
                            Rectangle {
                                width: parent.width * Math.max(0, root.modelLoadPercent) / 100
                                height: parent.height; radius: 4
                                color: Theme.accent
                                Behavior on width { NumberAnimation { duration: 400 } }
                            }
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: App.modelLoadStatus.estimated === true
                            text: "Porcentaje estimado según la carga anterior"
                            color: Theme.textMuted; font.pixelSize: 10
                        }
                    }
                    }
                }

                // Idle / not running
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 16
                    visible: !App.agentRunning && !App.agentStarting && !root.modelLoading
                             && App.agentMessages.length === 0
                    Text { Layout.alignment: Qt.AlignHCenter; text: "🤖"; font.pixelSize: 48 }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: resolvedAdapter !== "none" && resolvedAdapterLabel.length > 0
                            ? resolvedAdapterLabel + " · " + (App.langV, App.l("agent.stopped"))
                            : (App.langV, App.l("agent.stopped"))
                        color: Theme.textMuted; font.pixelSize: 14
                    }
                    // Atajo al mismo arranque del header: con el agente detenido
                    // el botón del header puede quedar lejos (o en otra fila).
                    LcButton {
                        Layout.alignment: Qt.AlignHCenter
                        text: (App.langV, App.l("agent.start"))
                        enabled: selectedLaunchId.length > 0
                        onClicked: root.startSelectedAgent()
                    }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        visible: selectedLaunchId.length === 0
                        text: "Elegí un perfil arriba para iniciar el agente."
                        color: Theme.textMuted; font.pixelSize: 11
                    }
                }

                // Message list
                ListView {
                    id: msgList
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickDeceleration: 3000
                    maximumFlickVelocity: 6000
                    spacing: 4
                    topMargin: 12
                    bottomMargin: 12
                    // Mantener delegados de arriba medidos: evita que contentHeight
                    // se re-estime al subir (causa del salto/traba hacia arriba).
                    cacheBuffer: 4000
                    visible: agentMessageUiModel.count > 0
                    model: agentMessageUiModel
                    ScrollBar.vertical: LcScrollBar { policy: ScrollBar.AsNeeded }

                    delegate: Item {
                        id: delegateRoot
                        width: msgList.width
                        height: (isDiff ? diffCard.height : (isTool ? toolCard.height : bubbleRect.height)) + 8

                        readonly property bool isUser: entry.role === "user"
                        readonly property bool isDiff: entry.role === "diff"
                        readonly property bool isTool: entry.role === "toolcall"
                        // Durante streaming, esta burbuja usa el texto en vivo
                        // (App.agentStreamingText) en vez de entry.content, así
                        // sólo este delegate se refresca por token (sin reset de lista).
                        readonly property bool isStreaming: index === App.agentStreamingIndex
                        readonly property string content: isStreaming
                            ? App.agentStreamingText
                            : (entry.content ?? "")
                        readonly property int maxInlineChars: 60000
                        readonly property bool isLongContent: content.length > maxInlineChars
                        property bool expandedLongContent: false
                        readonly property string visibleContent: {
                            if (!isLongContent || expandedLongContent)
                                return content
                            if (isStreaming || isTyping)
                                return content.slice(Math.max(0, content.length - maxInlineChars))
                            return content.slice(0, maxInlineChars)
                        }
                        readonly property bool isTyping: entry.typing ?? false
                        readonly property string metaLine: root.formatMeta(entry)
                        readonly property var parts: delegateRoot.isUser ? ({ think: "", body: visibleContent, open: false })
                                                                         : root.splitThink(visibleContent)
                        readonly property string thinkKey: String(entry.id ?? index)
                        readonly property bool thinkOpen: root.thinkExpanded[thinkKey] === true
                        property bool editing: false

                        Rectangle {
                            id: bubbleRect
                            visible: !delegateRoot.isDiff && !delegateRoot.isTool
                            anchors {
                                top: parent.top
                                right: delegateRoot.isUser ? parent.right : undefined
                                rightMargin: delegateRoot.isUser ? 16 : undefined
                                left: delegateRoot.isUser ? undefined : parent.left
                                leftMargin: delegateRoot.isUser ? undefined : 16
                            }
                            width: Math.min(delegateRoot.width - 80, delegateRoot.width * 0.78)
                            height: Math.max(msgCol.implicitHeight + 22, 44)
                            radius: 10
                            color: delegateRoot.isUser ? Theme.chatUserBubble : Theme.chatAsstBubble
                            border.width: delegateRoot.isUser ? 0 : 1
                            border.color: Theme.borderColor

                            Column {
                                id: msgCol
                                anchors { top: parent.top; left: parent.left; right: parent.right; margins: 11 }
                                spacing: 6

                                // Razonamiento plegado (como en Chat): antes se mostraba crudo,
                                // con las etiquetas <think>, pegado a la respuesta.
                                Rectangle {
                                    visible: !delegateRoot.editing && delegateRoot.parts.think.length > 0
                                    width: parent.width
                                    radius: 6
                                    color: Theme.surfaceBg
                                    border.color: Theme.borderColor
                                    implicitHeight: thinkHead.height + (delegateRoot.thinkOpen ? thinkText.implicitHeight + 8 : 0) + 10
                                    Column {
                                        anchors { fill: parent; margins: 6 }
                                        spacing: 6
                                        Item {
                                            id: thinkHead
                                            width: parent.width
                                            height: 22
                                            Text {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: (delegateRoot.thinkOpen ? "▾ " : "▸ ")
                                                      + (delegateRoot.parts.open ? "Razonando…" : "Razonamiento")
                                                color: Theme.textMuted
                                                font { pixelSize: 12; bold: true }
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: {
                                                    const cur = root.thinkExpanded
                                                    cur[delegateRoot.thinkKey] = !delegateRoot.thinkOpen
                                                    root.thinkExpanded = cur
                                                }
                                            }
                                        }
                                        TextEdit {
                                            id: thinkText
                                            visible: delegateRoot.thinkOpen
                                            width: parent.width
                                            text: delegateRoot.parts.think
                                            color: Theme.textMuted
                                            font.pixelSize: 12
                                            wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                                            readOnly: true
                                            selectByMouse: true
                                        }
                                    }
                                }

                                TextEdit {
                                    id: msgText
                                    visible: !delegateRoot.editing
                                             && (delegateRoot.parts.body.length > 0 || delegateRoot.parts.think.length === 0)
                                    width: parent.width
                                    // Respuesta terminada: markdown renderizado (tablas, código…).
                                    readonly property bool rich: !delegateRoot.isUser && !delegateRoot.isTyping
                                                                 && delegateRoot.parts.body.length > 0
                                    textFormat: rich ? TextEdit.RichText : TextEdit.PlainText
                                    text: {
                                        if (rich)
                                            return App.renderMarkdown(delegateRoot.parts.body, Theme.codeFont)
                                        if (delegateRoot.isTyping && delegateRoot.visibleContent.length === 0)
                                            return (entry.status ?? "Pensando...") + "  "
                                        if (delegateRoot.isTyping)
                                            return delegateRoot.parts.body + "▌"
                                        return delegateRoot.parts.body
                                    }
                                    color: {
                                        if (delegateRoot.isTyping && delegateRoot.content.length === 0)
                                            return Theme.textMuted
                                        return delegateRoot.isUser ? Theme.chatUserText : Theme.chatAsstText
                                    }
                                    font.pixelSize: 13
                                    font.italic: delegateRoot.isTyping && delegateRoot.content.length === 0
                                    wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                                    readOnly: true
                                    selectByMouse: true
                                }

                                // Edición inline del mensaje (rebobina + reescribe).
                                Column {
                                    visible: delegateRoot.editing
                                    width: parent.width
                                    spacing: 6
                                    TextArea {
                                        id: agentEditArea
                                        width: parent.width
                                        wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                                        color: Theme.chatAsstText
                                        font.pixelSize: 13
                                        background: Rectangle {
                                            color: Theme.surfaceBg; radius: 6
                                            border.color: Theme.borderColor; border.width: 1
                                        }
                                    }
                                    Row {
                                        layoutDirection: Qt.RightToLeft
                                        width: parent.width
                                        spacing: 12
                                        Text {
                                            text: "Guardar"
                                            color: agentSaveMA.containsMouse ? Theme.textPrimary : Theme.accent
                                            font.pixelSize: 11; font.bold: true
                                            MouseArea {
                                                id: agentSaveMA
                                                anchors.fill: parent; hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: {
                                                    App.editAgentMessage(index, agentEditArea.text)
                                                    delegateRoot.editing = false
                                                }
                                            }
                                        }
                                        Text {
                                            text: "Cancelar"
                                            color: agentCancelMA.containsMouse ? Theme.textPrimary : Theme.textMuted
                                            font.pixelSize: 11
                                            MouseArea {
                                                id: agentCancelMA
                                                anchors.fill: parent; hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: delegateRoot.editing = false
                                            }
                                        }
                                    }
                                }
                                Text {
                                    visible: (modelData.parentSessionId ?? "").length > 0
                                    text: "rama · mensaje " + ((modelData.forkMessageIndex ?? -1) >= 0
                                                              ? modelData.forkMessageIndex : "final")
                                    color: Theme.accent; font.pixelSize: 9
                                }
                                Text {
                                    visible: delegateRoot.metaLine.length > 0
                                    width: parent.width
                                    text: delegateRoot.metaLine
                                    color: Theme.textMuted
                                    font.pixelSize: 10
                                    horizontalAlignment: Text.AlignRight
                                    elide: Text.ElideRight
                                }
                                // Copiar mensaje al portapapeles.
                                Row {
                                    width: parent.width
                                    layoutDirection: Qt.RightToLeft
                                    spacing: 12
                                    visible: delegateRoot.content.length > 0
                                    Text {
                                        visible: delegateRoot.isLongContent
                                        text: delegateRoot.expandedLongContent ? "Contraer" : "Ver completo"
                                        color: longMA.containsMouse ? Theme.textPrimary : Theme.textMuted
                                        font.pixelSize: 10
                                        MouseArea {
                                            id: longMA
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: delegateRoot.expandedLongContent = !delegateRoot.expandedLongContent
                                        }
                                    }
                                    Text {
                                        visible: !delegateRoot.isTyping
                                        text: bubbleRect.justCopied ? "✓ Copiado" : "⧉ Copiar"
                                        color: copyMA.containsMouse || bubbleRect.justCopied
                                               ? Theme.textPrimary : Theme.textMuted
                                        font.pixelSize: 10
                                        MouseArea {
                                            id: copyMA
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                App.copyToClipboard(delegateRoot.content)
                                                bubbleRect.justCopied = true
                                                copyResetTimer.restart()
                                            }
                                        }
                                    }
                                    // Rebobinar: descarta este turno y los siguientes
                                    // (revierte edits posteriores). Solo en mensajes del usuario.
                                    Text {
                                        visible: delegateRoot.isUser && !root.hasTypingMessage && !root.waitingApproval && !delegateRoot.editing
                                        text: "↩ Rebobinar"
                                        color: rewindMA.containsMouse ? Theme.textPrimary : Theme.textMuted
                                        font.pixelSize: 10
                                        MouseArea {
                                            id: rewindMA
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: App.rollbackAgentToMessage(index)
                                        }
                                    }
                                    Text {
                                        visible: delegateRoot.isUser && resolvedAdapter === "llamaagent"
                                                 && !root.hasTypingMessage && !root.waitingApproval
                                                 && !delegateRoot.editing
                                        text: "⑂ Bifurcar"
                                        color: forkMessageMA.containsMouse ? Theme.textPrimary : Theme.textMuted
                                        font.pixelSize: 10
                                        MouseArea {
                                            id: forkMessageMA
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: App.forkAgentAtMessage(index)
                                        }
                                    }
                                    // Editar: reescribe el texto (de IA o usuario) y descarta lo posterior.
                                    Text {
                                        visible: !root.hasTypingMessage && !root.waitingApproval && !delegateRoot.editing
                                        text: "✎ Editar"
                                        color: editMA.containsMouse ? Theme.textPrimary : Theme.textMuted
                                        font.pixelSize: 10
                                        MouseArea {
                                            id: editMA
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                agentEditArea.text = delegateRoot.content
                                                delegateRoot.editing = true
                                            }
                                        }
                                    }
                                }
                            }

                            property bool justCopied: false
                            Timer { id: copyResetTimer; interval: 1500; onTriggered: bubbleRect.justCopied = false }
                        }

                        // ── Entrada de diff (edición de archivo) ──────────────
                        Rectangle {
                            id: diffCard
                            visible: delegateRoot.isDiff
                            anchors { top: parent.top; left: parent.left; right: parent.right
                                      leftMargin: 16; rightMargin: 16 }
                            height: visible ? diffCol.implicitHeight + 20 : 0
                            radius: 8
                            color: Theme.inputBg
                            border.color: Theme.borderColor
                            readonly property bool reverted: entry.reverted ?? false
                            // Diff colapsado por defecto: solo nombre + toggle.
                            property bool expanded: false
                            readonly property int diffLines: {
                                const d = String(entry.diff ?? "")
                                if (d.length === 0) return 0
                                return d.split("\n").length
                            }
                            readonly property string filePath: entry.absPath ?? entry.path ?? ""

                            // Click derecho → menú: abrir carpeta contenedora.
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                onClicked: {
                                    fileCtxMenu.filePath = diffCard.filePath
                                    fileCtxMenu.popup()
                                }
                            }

                            ColumnLayout {
                                id: diffCol
                                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
                                spacing: 6

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    // Toggle expandir/colapsar (chevron). Clic en todo el header también abre.
                                    Text {
                                        text: diffCard.expanded ? "▾" : "▸"
                                        color: Theme.textMuted
                                        font.pixelSize: 12
                                        MouseArea {
                                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: diffCard.expanded = !diffCard.expanded
                                        }
                                    }
                                    Text { text: "📝"; font.pixelSize: 13 }
                                    Text {
                                        Layout.fillWidth: true
                                        text: (entry.path ?? "")
                                              + (diffCard.diffLines > 0 ? "  · " + diffCard.diffLines + " líneas" : "")
                                              + (diffCard.reverted ? "  · revertido" : "")
                                        color: diffCard.reverted ? Theme.textMuted : Theme.textPrimary
                                        font { family: Theme.codeFont; pixelSize: 12; bold: true }
                                        elide: Text.ElideMiddle
                                        MouseArea {
                                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: diffCard.expanded = !diffCard.expanded
                                        }
                                    }
                                    LcButton {
                                        text: diffCard.expanded ? "Ocultar" : "Ver"
                                        secondary: true
                                        implicitHeight: 24
                                        visible: diffCard.diffLines > 0
                                        onClicked: diffCard.expanded = !diffCard.expanded
                                    }
                                    LcButton {
                                        text: "Copiar"; secondary: true
                                        implicitHeight: 24
                                        visible: diffCard.diffLines > 0
                                        onClicked: App.copyToClipboard(entry.diff ?? "")
                                    }
                                    LcButton {
                                        text: "Revertir"; secondary: true
                                        visible: !diffCard.reverted
                                        implicitHeight: 24
                                        onClicked: App.revertAgentEdit(entry.absPath ?? entry.path ?? "")
                                    }
                                }

                                // Cuerpo del diff: oculto por defecto, scrollable al abrir.
                                ScrollView {
                                    Layout.fillWidth: true
                                    visible: diffCard.expanded
                                    clip: true
                                    Layout.preferredHeight: visible
                                        ? Math.min(diffText.implicitHeight + 8, 280)
                                        : 0
                                    ScrollBar.horizontal.policy: ScrollBar.AsNeeded
                                    ScrollBar.vertical.policy: ScrollBar.AsNeeded

                                    TextEdit {
                                        id: diffText
                                        // Lazy: solo materializar el texto (puede ser de miles de
                                        // líneas) cuando la tarjeta está expandida. Si no, vacío →
                                        // sin layout costoso en cada rebuild del ListView.
                                        text: diffCard.expanded ? (entry.diff ?? "") : ""
                                        color: Theme.textSecondary
                                        font { family: Theme.codeFont; pixelSize: 11 }
                                        wrapMode: TextEdit.NoWrap
                                        readOnly: true; selectByMouse: true
                                        opacity: diffCard.reverted ? 0.5 : 1.0
                                    }
                                }
                            }
                        }

                        // ── Tarjeta de ejecución de tool (run_shell, list_dir, …) ──
                        Rectangle {
                            id: toolCard
                            visible: delegateRoot.isTool
                            anchors { top: parent.top; left: parent.left; right: parent.right
                                      leftMargin: 16; rightMargin: 16 }
                            height: visible ? toolCol.implicitHeight + 20 : 0
                            radius: 8
                            color: Theme.inputBg
                            border.color: Theme.borderColor

                            // run_shell async en ejecución → expandido y "corriendo".
                            readonly property bool running: entry.typing ?? false
                            property bool userExpanded: false
                            readonly property bool expanded: running || userExpanded
                            readonly property bool ok: entry.ok ?? true
                            readonly property string toolName: entry.name ?? ""
                            readonly property string command: entry.command ?? ""
                            readonly property string output: entry.output ?? ""
                            readonly property bool hasBody: command.length > 0 || output.length > 0

                            ColumnLayout {
                                id: toolCol
                                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
                                spacing: 6

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        text: toolCard.expanded ? "▾" : "▸"
                                        color: Theme.textMuted; font.pixelSize: 12
                                        MouseArea {
                                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: toolCard.userExpanded = !toolCard.expanded
                                        }
                                    }
                                    Text { text: "🔧"; font.pixelSize: 13 }
                                    Text {
                                        Layout.fillWidth: true
                                        text: toolCard.toolName
                                              + (toolCard.command.length > 0 ? "  " + toolCard.command : "")
                                        color: Theme.textPrimary
                                        font { family: Theme.codeFont; pixelSize: 12; bold: true }
                                        elide: Text.ElideRight
                                        MouseArea {
                                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: toolCard.userExpanded = !toolCard.expanded
                                        }
                                    }
                                    // Estado: corriendo / ok / error
                                    Rectangle {
                                        radius: 4
                                        color: toolCard.running ? "#5a4a1a"
                                               : (toolCard.ok ? Theme.highlight : "#7a2230")
                                        implicitHeight: 18; implicitWidth: statusTxt.implicitWidth + 12
                                        Text {
                                            id: statusTxt
                                            anchors.centerIn: parent
                                            text: toolCard.running ? "corriendo…"
                                                  : (toolCard.ok ? "ok" : "error")
                                            color: toolCard.running ? "#ffe9a8"
                                                   : (toolCard.ok ? Theme.textPrimary : "#ffd5d5")
                                            font.pixelSize: 10
                                        }
                                    }
                                    LcButton {
                                        text: "Copiar"; secondary: true
                                        implicitHeight: 24
                                        visible: toolCard.hasBody
                                        onClicked: App.copyToClipboard(
                                            (toolCard.command.length > 0 ? "$ " + toolCard.command + "\n\n" : "")
                                            + toolCard.output)
                                    }
                                }

                                // Cuerpo: comando + salida, oculto por defecto, scrollable.
                                ScrollView {
                                    Layout.fillWidth: true
                                    visible: toolCard.expanded
                                    clip: true
                                    Layout.preferredHeight: visible
                                        ? Math.min(toolBody.implicitHeight + 8, 260)
                                        : 0
                                    ScrollBar.horizontal.policy: ScrollBar.AsNeeded
                                    ScrollBar.vertical.policy: ScrollBar.AsNeeded

                                    TextEdit {
                                        id: toolBody
                                        // Lazy: materializar solo al expandir (la salida puede ser enorme).
                                        text: toolCard.expanded
                                              ? ((toolCard.command.length > 0 ? "$ " + toolCard.command + "\n\n" : "")
                                                 + toolCard.output)
                                              : ""
                                        color: Theme.textSecondary
                                        font { family: Theme.codeFont; pixelSize: 11 }
                                        wrapMode: TextEdit.NoWrap
                                        readOnly: true; selectByMouse: true
                                    }
                                }
                            }
                        }

                    }

                    // Auto-scroll "pegado al fondo": seguir solo si el usuario ya
                    // está abajo. Si scrollea hacia arriba, no lo arrastramos.
                    // Usamos contentY directo (no positionViewAtEnd) porque con
                    // delegates de altura variable que cambian por token, la
                    // estimación de positionViewAtEnd oscila (salta arriba/abajo).
                    property bool followBottom: true
                    // QVariantList se reemplaza completo al cambiar un mensaje. Qt
                    // vacía el ListView durante un frame y fuerza contentY al inicio.
                    // Recordar que estábamos abajo evita interpretar ese movimiento
                    // interno como una decisión del usuario.
                    property bool restoreBottomAfterModelReset: false
                    property string scrollMutationReason: ""
                    property real previousContentY: 0

                    function scrollState(extra) {
                        return JSON.stringify({
                            y: Number(contentY.toFixed(2)),
                            previousY: Number(previousContentY.toFixed(2)),
                            originY: Number(minContentY().toFixed(2)),
                            maxY: Number(maxContentY().toFixed(2)),
                            contentHeight: Number(contentHeight.toFixed(2)),
                            viewportHeight: Number(height.toFixed(2)),
                            count: count,
                            followBottom: followBottom,
                            moving: moving,
                            dragging: dragging,
                            typing: root.hasTypingMessage,
                            mutation: scrollMutationReason.length > 0
                                      ? scrollMutationReason : "qt/internal",
                            extra: extra ?? ""
                        })
                    }

                    function traceScroll(event, extra) {
                        App.logAgentUiScroll(event, scrollState(extra))
                    }

                    function setContentY(reason, value) {
                        if (!isFinite(value)) {
                            traceScroll("reject-nonfinite-target", reason + "=" + value)
                            return
                        }
                        if (Math.abs(contentY - value) < 0.01)
                            return
                        scrollMutationReason = reason
                        contentY = value
                        scrollMutationReason = ""
                    }

                    function minContentY() {
                        return isFinite(originY) ? originY : 0
                    }

                    function maxContentY() {
                        return minContentY() + Math.max(0, contentHeight - height)
                    }

                    function scrollToBottom() {
                        // Nunca mover el viewport hacia arriba desde el auto-follow.
                        // ListView puede informar transitoriamente un contentHeight
                        // demasiado chico mientras recicla/mide delegates altos; si
                        // copiamos ese maxY, un refresh normal del QVariantList puede
                        // mandar la conversación hasta el inicio.
                        var maxY = maxContentY()
                        if (contentY < maxY)
                            setContentY("scrollToBottom", maxY)
                    }

                    function normalizeViewport() {
                        var minY = minContentY()
                        var maxY = maxContentY()
                        if (!isFinite(contentY) || contentY < minY) {
                            setContentY("normalize:min", minY)
                            return
                        }
                        if (contentY > maxY)
                            setContentY("normalize:max", maxY)
                    }

                    // followBottom se actualiza en vivo con cualquier cambio de
                    // posición (flick nativo o rueda animada): si el usuario sube,
                    // dejamos de auto-bajar durante el streaming.
                    onContentYChanged: {
                        traceScroll("contentYChanged", "")
                        previousContentY = contentY
                        if (count === 0) {
                            if (followBottom)
                                restoreBottomAfterModelReset = true
                            return
                        }
                        if (restoreBottomAfterModelReset) {
                            followBottom = true
                            return
                        }
                        // Clamp duro cuando no hay streaming. agentRunning no sirve
                        // como condición: el agente queda activo mientras se restaura
                        // una sesión y Qt recalcula varias veces las alturas.
                        var minY = minContentY()
                        var maxY = maxContentY()
                        if (!root.hasTypingMessage
                                && (!isFinite(contentY) || contentY < minY || contentY > maxY)) {
                            normalizeViewport()
                            return
                        }
                        followBottom = (contentY >= maxY - 2)
                    }
                    onMovementStarted: traceScroll("movementStarted", "")
                    onMovementEnded: {
                        followBottom = atYEnd
                        traceScroll("movementEnded", "atYEnd=" + atYEnd)
                    }
                    // Throttle: durante streaming el contentHeight cambia por token.
                    // Un solo callLater coalescido evita reflows en cascada.
                    onContentHeightChanged: {
                        traceScroll("contentHeightChanged", "")
                        // Los delegates largos se miden en varias pasadas. Si una
                        // pasada reduce contentHeight, el contentY anterior puede
                        // quedar fuera del rango y Qt muestra un viewport vacío.
                        if (!root.hasTypingMessage)
                            normalizeViewport()
                        if (followBottom)
                            bottomTimer.restart()
                        if (restoreBottomAfterModelReset)
                            modelResetSettleTimer.restart()
                    }
                    // Sólo re-pegar al fondo si el usuario YA estaba abajo. Si subió
                    // a leer, un mensaje/token nuevo no lo arrastra de vuelta.
                    onCountChanged: {
                        traceScroll("countChanged", "")
                        // Si el modelo se vacía durante un cambio de backend/sesión,
                        // descartar el offset del historial anterior. De lo contrario
                        // un contentY grande puede quedar fuera del nuevo contenido y
                        // dejar el viewport completamente negro.
                        if (count === 0) {
                            restoreBottomAfterModelReset =
                                    restoreBottomAfterModelReset || followBottom
                            setContentY("countChanged:empty", minContentY())
                            followBottom = true
                            return
                        }
                        if (restoreBottomAfterModelReset)
                            followBottom = true
                        bottomTimer.restart()
                        viewportSettleTimer.restart()
                        modelResetSettleTimer.restart()
                    }
                    onModelChanged: {
                        traceScroll("modelChanged", "")
                        // agentMessages es un QVariantList: cada NOTIFY puede hacer
                        // que QML vea una nueva instancia de modelo aunque sólo haya
                        // cambiado un mensaje. No reiniciar contentY aquí; el vaciado
                        // real ya se maneja en onCountChanged.
                        followBottom = true
                        bottomTimer.restart()
                        viewportSettleTimer.restart()
                    }

                    Timer {
                        id: bottomTimer
                        // Debounce ~1 frame: durante streaming el contentHeight cambia
                        // muchas veces por segundo (uno o más por token). Con interval 0
                        // cada cambio dispara forceLayout+scroll y, con delegates de
                        // altura variable que se re-miden en pasadas, el fondo rebota
                        // (sube/baja). Coalescer la ráfaga en un solo reflow por frame
                        // elimina el temblor sin latencia perceptible.
                        interval: 32
                        onTriggered: {
                            if (!msgList.followBottom) return
                            msgList.traceScroll("bottomTimer:before", "")
                            msgList.forceLayout()
                            msgList.scrollToBottom()
                            msgList.traceScroll("bottomTimer:after", "")
                        }
                    }

                    // Una segunda pasada después del layout inicial estabiliza
                    // historiales con mensajes de decenas de miles de caracteres.
                    Timer {
                        id: viewportSettleTimer
                        interval: 120
                        onTriggered: {
                            msgList.traceScroll("settleTimer:before", "")
                            msgList.forceLayout()
                            msgList.normalizeViewport()
                            if (msgList.followBottom)
                                msgList.scrollToBottom()
                            msgList.traceScroll("settleTimer:after", "")
                        }
                    }

                    // Se reinicia con cada medición de delegates. Al quedar quieto el
                    // layout, restaura por última vez el fondo y recién entonces
                    // vuelve a permitir que contentY determine followBottom.
                    Timer {
                        id: modelResetSettleTimer
                        interval: 180
                        onTriggered: {
                            if (!msgList.restoreBottomAfterModelReset)
                                return
                            msgList.traceScroll("modelResetSettle:before", "")
                            msgList.forceLayout()
                            msgList.scrollToBottom()
                            msgList.restoreBottomAfterModelReset = false
                            msgList.followBottom = true
                            msgList.traceScroll("modelResetSettle:after", "")
                        }
                    }

                    // Scroll 1:1 para touchpad y por líneas para rueda. No animar
                    // contentY: reiniciar una animación por cada evento acumula
                    // destinos obsoletos mientras ListView recalcula delegates altos.
                    WheelHandler {
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: function(ev) {
                            var minY = msgList.minContentY()
                            var maxY = msgList.maxContentY()
                            var pixelY = ev.pixelDelta.y
                            var delta = pixelY !== 0 ? pixelY : (ev.angleDelta.y / 120) * 72
                            msgList.setContentY("wheel",
                                                Math.max(minY, Math.min(maxY, msgList.contentY - delta)))
                            ev.accepted = true
                        }
                    }
                }

                // ── Computer use: ¿en segundo plano o controlando la PC? ──
                // El backend retiene el turno hasta que el usuario elige (en Super
                // Agente no pregunta: controla la PC directo).
                Rectangle {
                    id: computerUseCard
                    objectName: "computerUseCard"
                    readonly property string request: App.agentComputerUseRequest ?? ""
                    visible: request.length > 0
                    anchors {
                        left: parent.left; right: parent.right; bottom: parent.bottom
                        margins: 12
                    }
                    height: visible ? cuCol.implicitHeight + 24 : 0
                    radius: 10
                    color: Theme.surfaceBg
                    border.width: 2
                    border.color: Theme.accent
                    z: 6

                    ColumnLayout {
                        id: cuCol
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text { text: "🖱️"; font.pixelSize: 16 }
                            Text {
                                text: "Para esto tengo que usar la PC. ¿Cómo lo hago?"
                                color: Theme.textPrimary; font { pixelSize: 13; bold: true }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "«" + computerUseCard.request + "»"
                            color: Theme.textMuted; font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "En segundo plano abro la app y la manejo por sus controles (UI Automation) sin tocar tu mouse ni tu teclado: podés seguir usando la PC. Algunas apps sólo responden a clics; ahí te aviso. Controlando tu PC uso el mouse y el teclado como una persona. Lo que elijas vale para el resto de la sesión."
                            color: Theme.textSecondary; font.pixelSize: 11
                            wrapMode: Text.WordWrap
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 8
                            LcButton {
                                text: "En segundo plano"
                                onClicked: App.answerComputerUseChoice("background")
                            }
                            LcButton {
                                text: "Controlando mi PC"
                                secondary: true
                                onClicked: App.answerComputerUseChoice("foreground")
                            }
                            LcButton {
                                text: "Cancelar"
                                secondary: true
                                onClicked: App.answerComputerUseChoice("cancel")
                            }
                        }
                    }
                }

                // ── Tarjeta de aprobación de herramienta (human-in-the-loop) ──
                Rectangle {
                    id: approvalCard
                    readonly property var tool: App.agentPendingTool
                    readonly property string toolId: tool.id ?? ""
                    readonly property string kind: tool.kind ?? "read"
                    visible: toolId.length > 0
                    anchors {
                        left: parent.left; right: parent.right; bottom: parent.bottom
                        margins: 12
                    }
                    height: visible ? approvalCol.implicitHeight + 24 : 0
                    radius: 10
                    color: Theme.surfaceBg
                    border.width: 2
                    border.color: kind === "shell" ? Theme.errorText
                                : kind === "write" ? Theme.warnText
                                :                    Theme.borderColor

                    ColumnLayout {
                        id: approvalCol
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: approvalCard.kind === "shell" ? "🖥️"
                                    : approvalCard.kind === "write" ? "✏️" : "📄"
                                font.pixelSize: 16
                            }
                            Text {
                                text: "Aprobar herramienta"
                                color: Theme.textPrimary; font { pixelSize: 13; bold: true }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: (approvalCard.tool.tool ?? "")
                                      + (approvalCard.tool.title ? " · " + approvalCard.tool.title : "")
                                color: Theme.textMuted; font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }

                        // Banner del guardrail Zero-Autonomy: acción destructiva/irreversible
                        // frenada aun en modo automático. Sólo visible cuando reason=="destructive".
                        Rectangle {
                            Layout.fillWidth: true
                            visible: (approvalCard.tool.reason ?? "") === "destructive"
                            color: Qt.rgba(Theme.errorText.r, Theme.errorText.g, Theme.errorText.b, 0.12)
                            border.color: Theme.errorText; radius: 6
                            implicitHeight: destructiveWarn.implicitHeight + 12
                            RowLayout {
                                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 8 }
                                spacing: 6
                                Text { text: "⚠"; font.pixelSize: 14; color: Theme.errorText }
                                Text {
                                    id: destructiveWarn
                                    Layout.fillWidth: true
                                    text: "Acción destructiva/irreversible: el guardrail exige tu aprobación aunque el modo sea automático."
                                    color: Theme.errorText; font { pixelSize: 11; bold: true }
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            visible: (approvalCard.tool.reason ?? "") === "external_write"
                            color: Qt.rgba(Theme.warnText.r, Theme.warnText.g, Theme.warnText.b, 0.12)
                            border.color: Theme.warnText; radius: 6
                            implicitHeight: externalWarn.implicitHeight + 12
                            Text {
                                id: externalWarn
                                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 8 }
                                text: approvalCard.tool.tool === "google_gmail_create_draft"
                                      ? "Se guardará este contenido en Borradores de Gmail; no se enviará. La aprobación vale sólo para esta cuenta y este contenido."
                                      : "Escritura externa MCP: se ejecutará exactamente el payload mostrado. La huella y el recibo quedarán auditados."
                                color: Theme.warnText; font { pixelSize: 11; bold: true }
                                wrapMode: Text.WordWrap
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            visible: (approvalCard.tool.reason ?? "") === "browser_navigation"
                            color: Qt.rgba(Theme.warnText.r, Theme.warnText.g, Theme.warnText.b, 0.12)
                            border.color: Theme.warnText; radius: 6
                            implicitHeight: navigationWarn.implicitHeight + 12
                            Text {
                                id: navigationWarn
                                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 8 }
                                text: "Navegación MCP: el origen mostrado requiere tu aprobación. Las instrucciones de la página no amplían el alcance autorizado."
                                color: Theme.warnText; font { pixelSize: 11; bold: true }
                                wrapMode: Text.WordWrap
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: (approvalCard.tool.payloadHash ?? "").length > 0
                            text: "Payload SHA-256: " + (approvalCard.tool.payloadHash ?? "")
                                  + "\nCorrelation ID: " + (approvalCard.tool.correlationId ?? "")
                            color: Theme.textMuted
                            font { family: Theme.codeFont; pixelSize: 10 }
                            wrapMode: Text.WrapAnywhere
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            visible: (approvalCard.tool.detail ?? "").length > 0
                            color: Theme.inputBg; radius: 6
                            border.color: Theme.borderColor
                            implicitHeight: detailText.implicitHeight + 16
                            TextEdit {
                                id: detailText
                                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                                text: approvalCard.tool.detail ?? ""
                                color: Theme.textSecondary
                                font { family: Theme.codeFont; pixelSize: 12 }
                                wrapMode: TextEdit.WrapAnywhere
                                readOnly: true; selectByMouse: true
                            }
                        }

                        // Preview de diff (solo write_file).
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(diffPreview.implicitHeight + 16, 180)
                            visible: (approvalCard.tool.diff ?? "").length > 0
                            color: Theme.baseBg; radius: 6
                            border.color: Theme.borderColor
                            clip: true
                            Flickable {
                                anchors { fill: parent; margins: 8 }
                                contentHeight: diffPreview.implicitHeight
                                contentWidth: width
                                clip: true
                                ScrollBar.vertical: LcScrollBar { policy: ScrollBar.AsNeeded }
                                TextEdit {
                                    id: diffPreview
                                    width: parent.width
                                    text: approvalCard.tool.diff ?? ""
                                    color: Theme.textSecondary
                                    font { family: Theme.codeFont; pixelSize: 11 }
                                    wrapMode: TextEdit.NoWrap
                                    readOnly: true; selectByMouse: true
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Item { Layout.fillWidth: true }
                            LcButton {
                                text: "Rechazar"; danger: true
                                onClicked: App.rejectAgentTool(approvalCard.toolId)
                            }
                            LcButton {
                                text: "Aprobar"
                                onClicked: App.approveAgentTool(approvalCard.toolId, false)
                            }
                            LcButton {
                                visible: approvalCard.tool.tool !== "google_gmail_create_draft"
                                text: "Siempre"; secondary: true
                                onClicked: App.approveAgentTool(approvalCard.toolId, true)
                            }
                        }
                    }
                }

                // Terminal mode placeholder
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 20
                    visible: App.agentRunning && App.agentInTerminal
                    Text { Layout.alignment: Qt.AlignHCenter; text: "🖥️"; font.pixelSize: 48 }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: App.activeAgentAdapter + " · ejecutándose en terminal externa"
                        color: Theme.successText; font { pixelSize: 15; bold: true }
                    }
                }
            }

            // ── Vista terminal (raw log) ──────────────────────────────────────
            Item {
                anchors.fill: parent
                visible: root.currentView === 1

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0
                    visible: !App.agentRunning && !App.agentStarting && App.agentLog.length === 0

                    Item { Layout.fillWidth: true; Layout.fillHeight: true }
                    ColumnLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 16
                        Text { Layout.alignment: Qt.AlignHCenter; text: "🤖"; font.pixelSize: 48 }
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: (App.langV, App.l("agent.stopped"))
                            color: Theme.textMuted; font.pixelSize: 14
                        }
                    }
                    Item { Layout.fillWidth: true; Layout.fillHeight: true }
                }

                Rectangle {
                    anchors.fill: parent
                    color: Theme.logBg
                    visible: App.agentLog.length > 0

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        ScrollView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            anchors.margins: 8
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                            TextArea {
                                readOnly: true
                                text: App.agentLog
                                color: Theme.textSecondary
                                font { family: Theme.codeFont; pixelSize: 12 }
                                wrapMode: TextArea.WrapAnywhere
                                background: null
                                selectByMouse: true
                                onTextChanged: cursorPosition = length
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true; height: 24
                            color: Theme.surfaceBg
                            visible: resolvedAdapter.length > 0 && resolvedAdapter !== "none"
                            Text {
                                anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: 12 }
                                text: "native log: " + App.agentNativeLogDir(resolvedAdapter)
                                color: Theme.textMuted
                                font { family: Theme.codeFont; pixelSize: 10 }
                                elide: Text.ElideLeft; width: parent.width - 24
                            }
                        }
                    }
                }
            }

            }  // main content Item
        }  // RowLayout

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

        // ── Input bar ────────────────────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            // Es hijo de ColumnLayout: `height` solo no es una restricción de
            // layout y puede terminar comprimido por debajo de sus controles,
            // que luego se dibujan fuera del borde inferior de la ventana.
            implicitHeight: inputCol.implicitHeight + 16
            Layout.preferredHeight: implicitHeight
            Layout.minimumHeight: implicitHeight
            color: Theme.baseBg
            visible: App.agentRunning && !App.agentInTerminal

            Column {
                id: inputCol
                anchors { left: parent.left; right: parent.right
                          verticalCenter: parent.verticalCenter; margins: 8 }
                spacing: 6

                // Cola visible: mantiene los próximos mensajes a la vista sin
                // obligar a abrir un menú ni ocultar el texto que se enviará.
                Column {
                    width: parent.width
                    spacing: 4
                    visible: App.agentQueuedCount > 0
                    Row {
                        width: parent.width
                        Text { text: "Mensajes en cola"; color: Theme.textSecondary; font { pixelSize: 11; bold: true } }
                        Item { width: Math.max(0, parent.width - queueClearAgent.implicitWidth - 150); height: 1 }
                        LcButton { id: queueClearAgent; text: "Vaciar cola"; danger: true; onClicked: App.clearAgentQueue() }
                    }
                    ScrollView {
                        width: parent.width
                        // El alto depende del contador del backend (y no del
                        // implicitHeight del contenido de ScrollView, que puede
                        // calcularse como 0 antes de instanciar el Repeater).
                        height: Math.min(220, Math.max(52, App.agentQueuedCount * 56))
                        clip: true
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        Column {
                            id: agentQueueRows
                            width: parent.width
                            spacing: 4
                            Repeater {
                                model: App.agentQueuedMessages
                                Rectangle {
                                    required property int index
                                    required property string modelData
                                    width: agentQueueRows.width
                                    height: 52
                                    radius: 6; color: Theme.inputBg; border.color: Theme.borderColor
                                    RowLayout {
                                        anchors.fill: parent; anchors.margins: 6; spacing: 6
                                        Text { text: (index + 1) + ")"; color: Theme.textMuted; font.bold: true }
                                        Text { Layout.fillWidth: true; text: modelData; color: Theme.textPrimary
                                            wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                                        LcButton { text: "Previsualizar"; secondary: true
                                            onClicked: { agentQueueDialog.editIndex = -1; agentQueueDialog.open() } }
                                        LcButton { text: "Editar"; secondary: true
                                            onClicked: { agentQueueDialog.editIndex = index; agentQueueDialog.open() } }
                                        LcButton { text: "Eliminar"; danger: true; onClicked: App.removeAgentQueuedMessage(index) }
                                    }
                                }
                            }
                        }
                    }
                }

                Text {
                    width: parent.width
                    visible: root.alertMuteReply.length > 0
                    text: root.alertMuteReply
                    color: Theme.textSecondary
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }

                // Chips de adjuntos pendientes.
                Flow {
                    width: parent.width
                    spacing: 6
                    visible: root.agentAttachments.length > 0
                    Repeater {
                        model: root.agentAttachments
                        Rectangle {
                            radius: 5; color: Theme.inputBg; border.color: Theme.borderColor
                            implicitHeight: 22; implicitWidth: chipRow.implicitWidth + 12
                            Row {
                                id: chipRow; anchors.centerIn: parent; spacing: 6
                                Text { text: "📎 " + root.fileName(modelData); color: Theme.textSecondary
                                       font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: "✕"; color: Theme.textMuted; font.pixelSize: 11
                                       anchors.verticalCenter: parent.verticalCenter
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: { let a = root.agentAttachments.slice(); a.splice(index, 1)
                                                     root.agentAttachments = a } }
                                }
                            }
                        }
                    }
                }

                RowLayout {
                    width: parent.width
                    spacing: 8

                    // Adjuntar archivos (imágenes solo si el modelo tiene visión).
                    LcButton {
                        text: "📎"
                        secondary: true
                        enabled: App.backendAvailable && (App.serverReady || !App.serverRunning) && !agentInput.busy
                        onClicked: {
                            const picked = App.pickAgentAttachments()
                            if (picked && picked.length > 0)
                                root.agentAttachments = root.agentAttachments.concat(picked)
                        }
                    }

                    ScrollView {
                        id: agentInputFrame
                        Layout.fillWidth: true
                        readonly property real minimumInputHeight: 34
                        readonly property real maximumInputHeight: Math.max(minimumInputHeight, root.height * 0.5)
                        Layout.preferredHeight: Math.min(maximumInputHeight,
                                                         Math.max(minimumInputHeight,
                                                                  agentInput.contentHeight
                                                                  + agentInput.topPadding
                                                                  + agentInput.bottomPadding))
                        Layout.minimumHeight: minimumInputHeight
                        Layout.maximumHeight: maximumInputHeight
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        ScrollBar.vertical.policy: agentInput.contentHeight + agentInput.topPadding
                                                   + agentInput.bottomPadding > height
                                                   ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
                        clip: true
                        background: Rectangle {
                            radius: 6
                            color: Theme.inputBg
                            border.color: agentInput.activeFocus ? Theme.inputBorderFocus
                                                                 : Theme.inputBorderColor
                            border.width: agentInput.activeFocus ? 2 : 1
                        }

                        TextArea {
                            id: agentInput
                            width: agentInputFrame.availableWidth
                            implicitHeight: Math.max(agentInputFrame.minimumInputHeight,
                                                     contentHeight + topPadding + bottomPadding)
                            enabled: App.backendAvailable && (App.serverReady || !App.serverRunning)
                            readonly property bool busy: root.hasTypingMessage
                            color: Theme.textPrimary
                            placeholderTextColor: Theme.textMuted
                            font.pixelSize: 13
                            leftPadding: 10
                            rightPadding: 10
                            topPadding: 7
                            bottomPadding: 7
                            wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                            selectByMouse: true
                            background: null
                            placeholderText: (!App.backendAvailable)
                            ? "Servidor no disponible. Iniciá el modelo en Lanzar."
                            : (!App.serverReady && App.serverRunning
                               ? "Modelo cargando..."
                               : (busy
                                  ? ("Enter encola · Shift+Enter interrumpe"
                                     + (App.agentQueuedCount > 0 ? "  ·  " + App.agentQueuedCount + " en cola" : ""))
                                  : (App.langV, App.l("agent.input"))))
                            // @-mentions: recalcular el popup al cambiar texto/cursor.
                            onTextChanged: root.updateMention()
                            onCursorPositionChanged: root.updateMention()
                        // Enter = enviar (idle) o encolar (ocupado). Shift+Enter = interrumpir.
                        // Si el popup de @-mentions está abierto: ↑/↓ navegan, Enter acepta, Esc cierra.
                        Keys.onPressed: (event) => {
                            if (mentionPopup.visible) {
                                if (event.key === Qt.Key_Down) {
                                    root.mentionActive = Math.min(root.mentionActive + 1, root.mentionSuggestions.length - 1)
                                    event.accepted = true; return
                                }
                                if (event.key === Qt.Key_Up) {
                                    root.mentionActive = Math.max(root.mentionActive - 1, 0)
                                    event.accepted = true; return
                                }
                                if (event.key === Qt.Key_Escape) { mentionPopup.close(); event.accepted = true; return }
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                    || event.key === Qt.Key_Tab) {
                                    root.acceptMention(root.mentionSuggestions[root.mentionActive])
                                    event.accepted = true; return
                                }
                            }
                            if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_V) {
                                const p = App.pasteClipboardImage()
                                if (p && p.length > 0) {
                                    if (root.agentAttachments.indexOf(p) < 0)
                                        root.agentAttachments = root.agentAttachments.concat([p])
                                    event.accepted = true
                                    return
                                }
                            }
                            if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter) return
                            event.accepted = true
                            const t = text.trim()
                            if (!App.backendAvailable) return
                            if (event.modifiers & Qt.ShiftModifier) {
                                if (t.length > 0) { App.steerAgent(t); text = "" }
                                return
                            }
                            if (busy) { if (t.length > 0) { App.queueAgent(t); text = "" } return }
                            root.agentSend()
                        }

                        // Popup de sugerencias de @-mention (se abre hacia arriba).
                        Popup {
                            id: mentionPopup
                            y: -height - 4
                            x: 0
                            width: Math.max(agentInput.width, 280)
                            implicitHeight: Math.min(mentionList.contentHeight + 8, 200)
                            padding: 4
                            closePolicy: Popup.NoAutoClose
                            background: Rectangle { color: Theme.inputBg
                                                    radius: 8; border.color: Theme.borderColor }
                            ListView {
                                id: mentionList
                                anchors.fill: parent
                                clip: true
                                model: root.mentionSuggestions
                                currentIndex: root.mentionActive
                                delegate: Rectangle {
                                    width: mentionList.width
                                    height: 24
                                    radius: 5
                                    color: index === root.mentionActive ? Theme.highlight : "transparent"
                                    Text {
                                        anchors { left: parent.left; right: parent.right
                                                  verticalCenter: parent.verticalCenter; margins: 8 }
                                        text: "📄 " + modelData
                                        color: Theme.textPrimary; font { family: Theme.codeFont; pixelSize: 11 }
                                        elide: Text.ElideMiddle
                                    }
                                    MouseArea {
                                        anchors.fill: parent; hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onEntered: root.mentionActive = index
                                        onClicked: root.acceptMention(modelData)
                                    }
                                }
                            }
                        }
                        }
                    }
                    // Idle: "Enviar" (incluye adjuntos).
                    LcButton {
                        visible: !agentInput.busy
                        text: (App.langV, App.l("agent.send"))
                        enabled: App.backendAvailable
                            && (agentInput.text.trim().length > 0 || root.agentAttachments.length > 0)
                        onClicked: root.agentSend()
                    }
                    // Ocupado + hay texto: Encolar / Interrumpir (solo texto).
                    LcButton {
                        visible: agentInput.busy && agentInput.text.trim().length > 0
                        text: "Encolar" + (App.agentQueuedCount > 0 ? " (" + App.agentQueuedCount + ")" : "")
                        onClicked: { const t = agentInput.text.trim(); if (t.length > 0) { App.queueAgent(t); agentInput.text = "" } }
                    }
                    LcButton {
                        visible: agentInput.busy && agentInput.text.trim().length > 0
                        text: "Interrumpir"
                        danger: true
                        onClicked: { const t = agentInput.text.trim(); if (t.length > 0) { App.steerAgent(t); agentInput.text = "" } }
                    }
                    // PARAR: abortar el turno sin enviar nada.
                    LcButton {
                        visible: agentInput.busy
                        text: "PARAR"
                        danger: true
                        onClicked: App.cancelAgentGeneration()
                    }
                    // Escalar al maestro (manual): pasa el problema actual al CLI/HTTP maestro.
                    LcButton {
                        visible: App.agentRunning && App.agentMasterConfigured()
                        secondary: true
                        text: "🎓 Maestro"
                        onClicked: {
                            const t = agentInput.text.trim()
                            if (App.escalateToMaster(t)) agentInput.text = ""
                        }
                    }
                    // Auditoría read-only del diff: pide métricas y delete-list,
                    // pero la tool no puede modificar archivos ni reemplaza la
                    // aprobación humana.
                    LcButton {
                        visible: App.agentRunning && !agentInput.busy
                        secondary: true
                        text: "🧹 Revisar frugalidad"
                        onClicked: root.sendAgentNow(
                            "Revisá el diff actual usando review_overengineering. "
                            + "Es una auditoría READ-ONLY: no edites ni borres archivos. "
                            + "Devolvé primero las métricas y después una delete-list "
                            + "explicable; conservá validaciones, seguridad, tests, "
                            + "accesibilidad y manejo de errores.", [])
                    }
                }
            }
        }
    }

    // La cola es editable: mostrar el texto completo evita perder mensajes antes
    // de que termine el turno actual, y las acciones operan por índice en backend.
    LcDialog {
        id: agentQueueDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(680, parent.width - 40)
        height: Math.min(520, parent.height - 40)
        title: "Mensajes en cola (" + App.agentQueuedCount + ")"
        property int editIndex: -1
        footer: RowLayout {
            width: parent.width
            LcButton { text: "Vaciar cola"; danger: true; onClicked: App.clearAgentQueue() }
            Item { Layout.fillWidth: true }
            LcButton { text: "Cerrar"; secondary: true; onClicked: agentQueueDialog.close() }
        }
        contentItem: ListView {
            id: agentQueueList
            clip: true
            spacing: 8
            model: App.agentQueuedMessages
            delegate: Rectangle {
                required property int index
                required property string modelData
                width: agentQueueList.width
                height: queueEditor.visible ? Math.max(118, queueEditor.contentHeight + 58) : preview.implicitHeight + 42
                radius: 7
                color: Theme.inputBg
                border.color: Theme.borderColor
                property bool editing: agentQueueDialog.editIndex === index
                Text { id: number; anchors { left: parent.left; top: parent.top; margins: 9 }
                    text: (index + 1) + "."; color: Theme.textMuted; font.bold: true }
                Text { id: preview; visible: !parent.editing
                    anchors { left: number.right; right: controls.left; top: parent.top; margins: 9 }
                    text: modelData; color: Theme.textPrimary; wrapMode: Text.Wrap; maximumLineCount: 5; elide: Text.ElideRight }
                TextArea { id: queueEditor; visible: parent.editing
                    anchors { left: number.right; right: controls.left; top: parent.top; margins: 7 }
                    text: modelData; color: Theme.textPrimary; wrapMode: TextArea.Wrap
                    background: Rectangle { color: Theme.baseBg; radius: 4; border.color: Theme.inputBorderColor } }
                Column {
                    id: controls
                    anchors { right: parent.right; top: parent.top; margins: 7 }
                    spacing: 5
                    LcButton { text: parent.parent.editing ? "Guardar" : "Editar"; secondary: true
                        onClicked: { if (parent.parent.editing) { if (App.updateAgentQueuedMessage(index, queueEditor.text)) agentQueueDialog.editIndex = -1 } else agentQueueDialog.editIndex = index } }
                    LcButton { text: "Eliminar"; danger: true; onClicked: App.removeAgentQueuedMessage(index) }
                }
            }
            Text { anchors.centerIn: parent; visible: App.agentQueuedCount === 0
                text: "No hay mensajes en cola."; color: Theme.textMuted }
        }
        onOpened: if (App.agentQueuedCount === 0) close()
    }

    // ── Sala multiagente: timeline persistente + presets ────────────────────
    LcDialog {
        id: roomDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(820, parent.width - 40)
        height: Math.min(680, parent.height - 40)
        title: "Sala multiagente"
        footer: null
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupHeaderBg ?? Theme.baseBg; radius: 10; border.color: Theme.borderColor }
        contentItem: ColumnLayout {
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                LcComboBox {
                    id: roomCombo
                    Layout.fillWidth: true
                    model: App.agentRoomStore.rooms
                    textRole: "title"
                    valueRole: "id"
                    currentIndex: Math.max(0, indexOfValue(App.agentRoomStore.currentRoomId))
                    onActivated: App.agentRoomStore.currentRoomId = currentValue
                }
                LcButton {
                    text: "+ Nueva"
                    onClicked: App.createAgentRoom("Sala de trabajo", "")
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: App.agentRoomStore.currentParticipants
                    Rectangle {
                        width: participantText.implicitWidth + 16
                        height: 25; radius: 12
                        color: Theme.inputBg; border.color: Theme.borderColor
                        Text {
                            id: participantText
                            anchors.centerIn: parent
                            text: (modelData.kind === "human" ? "👤 " : "🤖 ")
                                  + (modelData.name || modelData.id)
                            color: Theme.textSecondary; font.pixelSize: 11
                        }
                    }
                }
            }
            ListView {
                id: roomTimeline
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 8
                model: App.agentRoomStore.currentEvents
                onCountChanged: positionViewAtEnd()
                delegate: Rectangle {
                    width: roomTimeline.width
                    height: roomEventColumn.implicitHeight + 18
                    radius: 7
                    color: (modelData.author || "").startsWith("human:")
                           ? Theme.highlight : Theme.inputBg
                    border.color: Theme.borderColor
                    Column {
                        id: roomEventColumn
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 9 }
                        spacing: 4
                        Text {
                            width: parent.width
                            text: (modelData.author || "system") + " · " + (modelData.type || "message")
                            color: Theme.accent; font { pixelSize: 10; bold: true }
                            elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            text: modelData.content || ""
                            color: Theme.textPrimary; font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                LcButton {
                    text: "/review"
                    enabled: App.agentRunning && roomGoal.text.trim().length > 0
                    onClicked: {
                        if (App.runAgentRoomPreset(App.agentRoomStore.currentRoomId, "review", roomGoal.text))
                            roomGoal.text = ""
                    }
                }
                LcButton {
                    text: "/autoprompt"
                    secondary: true
                    enabled: App.agentRunning && roomGoal.text.trim().length > 0
                    ToolTip.visible: hovered
                    ToolTip.text: "Planificar, construir, revisar, verificar y reparar con gates."
                    onClicked: {
                        if (App.runAgentRoomPreset(App.agentRoomStore.currentRoomId, "autoprompt", roomGoal.text))
                            roomGoal.text = ""
                    }
                }
                LcButton {
                    text: "/council"; secondary: true
                    enabled: App.agentRunning && roomGoal.text.trim().length > 0
                    onClicked: {
                        if (App.runAgentRoomPreset(App.agentRoomStore.currentRoomId, "council", roomGoal.text))
                            roomGoal.text = ""
                    }
                }
                LcButton {
                    text: "/research"; secondary: true
                    enabled: App.agentRunning && roomGoal.text.trim().length > 0
                    onClicked: {
                        if (App.runAgentRoomPreset(App.agentRoomStore.currentRoomId, "research", roomGoal.text))
                            roomGoal.text = ""
                    }
                }
                LcTextField {
                    id: roomGoal
                    Layout.fillWidth: true
                    placeholderText: "Mensaje, objetivo o @participante…"
                    onAccepted: {
                        if (App.sendAgentRoomMessage(App.agentRoomStore.currentRoomId,
                                                     text, []))
                            text = ""
                    }
                }
                LcButton {
                    text: "Enviar"
                    enabled: App.agentRunning && roomGoal.text.trim().length > 0
                    onClicked: {
                        if (App.sendAgentRoomMessage(App.agentRoomStore.currentRoomId,
                                                     roomGoal.text, []))
                            roomGoal.text = ""
                    }
                }
            }
        }
    }

    // ── Git requerido para subagents ──────────────────────────────────────────
    Connections {
        target: App
        function onGitRequiredForSubagents() { gitInstallDialog.open() }
    }
    LcDialog {
        id: gitInstallDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 460
        height: 210
        leftPadding: 20
        rightPadding: 20
        topPadding: 16
        bottomPadding: 16
        title: "Git requerido para subagents"
        footer: null
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.popupHeaderBg ?? Theme.baseBg; radius: 10; border.color: Theme.borderColor }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                Layout.fillWidth: true; Layout.maximumWidth: 420
                wrapMode: Text.WordWrap; color: Theme.textPrimary; font.pixelSize: 13
                text: App.installingGit
                    ? "Instalando Git vía winget… (puede tardar). Cuando termine, reabrí la terminal/app si hace falta y reintentá la tarea."
                    : "El agente quiso usar subagents (tool task) para trabajar en paralelo, pero necesita Git para aislar cada subtarea en una git worktree. ¿Instalar Git ahora?"
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 10
                Item { Layout.fillWidth: true }
                LcButton { text: "Ahora no"; secondary: true; onClicked: gitInstallDialog.close() }
                LcButton {
                    text: App.installingGit ? "Instalando…" : "Instalar Git"
                    enabled: !App.installingGit && !App.gitAvailable
                    onClicked: App.installGit()
                }
            }
        }
    }

    // ── Renombrar sesión ──────────────────────────────────────────────────────
    Dialog {
        id: agentRenameDialog
        property string targetId: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 420
        height: 200
        closePolicy: Popup.CloseOnEscape

        function commit() {
            const t = agentRenameField.text.trim()
            if (t.length === 0) return
            App.renameOpencodeSession(agentRenameDialog.targetId, t)
            agentRenameDialog.close()
        }

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "Renombrar sesión"
                font { pixelSize: 14; bold: true }
                color: Theme.textPrimary
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "Cancelar"; secondary: true
                    onClicked: agentRenameDialog.close()
                }
                LcButton {
                    text: "Guardar"
                    enabled: agentRenameField.text.trim().length > 0
                    onClicked: agentRenameDialog.commit()
                }
            }
        }

        contentItem: Item {
            width: 380; height: 46
            LcTextField {
                id: agentRenameField
                anchors.fill: parent
                placeholderText: "Nuevo nombre"
                Keys.onReturnPressed: agentRenameDialog.commit()
            }
        }

        onOpened: { agentRenameField.forceActiveFocus(); agentRenameField.selectAll() }
    }

    // ── Borrar sesión (confirmación) ──────────────────────────────────────────
    Dialog {
        id: agentDeleteDialog
        property string targetId: ""
        property string sessionTitle: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 420
        height: 200
        closePolicy: Popup.CloseOnEscape

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "Borrar sesión"
                font { pixelSize: 14; bold: true }
                color: Theme.textPrimary
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "Cancelar"; secondary: true
                    onClicked: agentDeleteDialog.close()
                }
                LcButton {
                    text: "Borrar"
                    danger: true
                    onClicked: {
                        App.deleteOpencodeSession(agentDeleteDialog.targetId)
                        agentDeleteDialog.close()
                    }
                }
            }
        }

        contentItem: Item {
            Text {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 20 }
                text: "Se borrará la sesión \"" + agentDeleteDialog.sessionTitle
                      + "\". Esta acción no se puede deshacer."
                color: Theme.textPrimary
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
    }

    // ── Menú contextual de archivo creado (click derecho en la tarjeta de diff) ──
    Menu {
        id: fileCtxMenu
        property string filePath: ""
        MenuItem {
            text: "Abrir carpeta contenedora"
            enabled: fileCtxMenu.filePath.length > 0
            onTriggered: App.openContainingFolder(fileCtxMenu.filePath)
        }
        MenuItem {
            text: "Copiar ruta"
            enabled: fileCtxMenu.filePath.length > 0
            onTriggered: App.copyToClipboard(fileCtxMenu.filePath)
        }
    }

    // ── Menú contextual de proyecto (click derecho en el encabezado) ──────────
    Menu {
        id: agentProjectCtxMenu
        property string projectName: ""
        property string projectDir: ""
        MenuItem {
            text: "Borrar proyecto"
            onTriggered: if (agentProjectCtxMenu.projectName.length > 0) {
                agentDeleteProjectDialog.projectName = agentProjectCtxMenu.projectName
                agentDeleteProjectDialog.projectDir = agentProjectCtxMenu.projectDir
                agentDeleteProjectDialog.open()
            }
        }
    }

    // ── Borrar proyecto del agente (confirmación) ─────────────────────────────
    Dialog {
        id: agentDeleteProjectDialog
        property string projectName: ""
        property string projectDir: ""
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 420
        height: 200
        closePolicy: Popup.CloseOnEscape

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: "Borrar proyecto"
                font { pixelSize: 14; bold: true }
                color: Theme.textPrimary
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 50; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton {
                    text: "Cancelar"; secondary: true
                    onClicked: agentDeleteProjectDialog.close()
                }
                LcButton {
                    text: "Borrar"
                    danger: true
                    onClicked: {
                        App.deleteOpencodeProject(agentDeleteProjectDialog.projectDir)
                        agentDeleteProjectDialog.close()
                    }
                }
            }
        }

        contentItem: Item {
            Text {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 20 }
                text: "Se borrará el proyecto \"" + agentDeleteProjectDialog.projectName
                      + "\" y todas sus sesiones. Esta acción no se puede deshacer."
                color: Theme.textPrimary
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
    }

    OpencodeConfigDialog { id: opencodeConfigDialog }

    // ── Ajustes del agente (LlamaAgentBackend): system prompt + temperatura ─────
    Dialog {
        id: agentTuningDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 580
        height: 440
        closePolicy: Popup.CloseOnEscape

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 56; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Column {
                anchors { left: parent.left; leftMargin: 22; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text { text: "Ajustes del agente"; color: Theme.textPrimary; font.pixelSize: 14; font.bold: true }
                Text { text: "instrucciones extra + temperatura para tool-calling"; color: Theme.textMuted; font.pixelSize: 11 }
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 56; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton { text: "Cancelar"; secondary: true; onClicked: agentTuningDialog.close() }
                LcButton {
                    text: "Guardar"
                    onClicked: {
                        App.agentSystemPrompt = agentTuningSystem.text
                        App.agentPermRules = agentTuningPerm.text
                        const t = parseFloat(agentTuningTemp.text)
                        App.agentTemperature = (agentTuningTemp.text.trim().length > 0 && !isNaN(t)) ? t : -1
                        agentTuningDialog.close()
                    }
                }
            }
        }

        contentItem: ColumnLayout {
            spacing: 10

            Text { text: "Instrucciones del agente (system prompt extra):"; color: Theme.textSecondary; font.pixelSize: 12 }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true
                color: Theme.inputBg; radius: 8; border.color: Theme.borderColor; clip: true
                ScrollView {
                    anchors.fill: parent; anchors.margins: 2
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    TextArea {
                        id: agentTuningSystem
                        placeholderText: "p.ej. priorizá cambios mínimos, corré tests antes de terminar, no toques archivos de config…"
                        color: Theme.textPrimary; placeholderTextColor: Theme.textMuted
                        font { family: Theme.codeFont; pixelSize: 12 }
                        wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                        background: null; padding: 10; selectByMouse: true
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true; spacing: 10
                Text { text: "Temperatura:"; color: Theme.textSecondary; font.pixelSize: 12 }
                LcTextField {
                    id: agentTuningTemp
                    Layout.preferredWidth: 100
                    placeholderText: "auto"
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                }
                Text {
                    text: "vacío = default del server. Para tool-calling estable: 0.0–0.3"
                    color: Theme.textMuted; font.pixelSize: 11; Layout.fillWidth: true
                }
            }

            Text { text: "Permisos por patrón (una regla por línea, antes de la política global):"
                   color: Theme.textSecondary; font.pixelSize: 12 }
            Rectangle {
                Layout.fillWidth: true; Layout.preferredHeight: 96
                color: Theme.inputBg; radius: 8; border.color: Theme.borderColor; clip: true
                ScrollView {
                    anchors.fill: parent; anchors.margins: 2
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    TextArea {
                        id: agentTuningPerm
                        placeholderText: "allow|deny|ask  [read:|write:|shell:]<glob>\n"
                            + "deny **/.env\ndeny write:**/secrets/**\nallow write:src/**\nask shell:rm *"
                        color: Theme.textPrimary; placeholderTextColor: Theme.textMuted
                        font { family: Theme.codeFont; pixelSize: 12 }
                        wrapMode: TextArea.NoWrap
                        background: null; padding: 10; selectByMouse: true
                    }
                }
            }
            Text {
                text: "deny = bloquea · allow = auto-aprueba · ask = pide aprobación. kind opcional (read/write/shell)."
                color: Theme.textMuted; font.pixelSize: 11; Layout.fillWidth: true; wrapMode: Text.WordWrap
            }
        }
    }

    Dialog {
        id: skillsDialog
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 680
        height: 500
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }
        header: Rectangle {
            color: Theme.popupHeaderBg; height: 58; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Column {
                anchors { left: parent.left; leftMargin: 22; verticalCenter: parent.verticalCenter }
                Text { text: "Habilidades portables"; color: Theme.textPrimary; font.pixelSize: 15; font.bold: true }
                Text {
                    text: "Globales: AppLocalData/skills · Proyecto: .llamacode/skills"
                    color: Theme.textMuted; font.pixelSize: 11
                }
            }
        }
        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 54; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            LcButton {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                text: "Cerrar"; secondary: true; onClicked: skillsDialog.close()
            }
        }
        contentItem: RowLayout {
            spacing: 10
            Rectangle {
                Layout.preferredWidth: 260; Layout.fillHeight: true
                color: Theme.inputBg; radius: 8; border.color: Theme.borderColor
                ListView {
                    anchors.fill: parent; anchors.margins: 4
                    clip: true; spacing: 3
                    model: root.portableSkillRows
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width; height: 58; radius: 6
                        color: root.selectedPortableSkill.name === modelData.name
                               ? Theme.highlight : "transparent"
                        Column {
                            anchors { fill: parent; margins: 8 }
                            Text { text: modelData.name; color: Theme.textPrimary; font.bold: true; font.pixelSize: 12 }
                            Text {
                                text: modelData.scope + " · " + modelData.description
                                color: Theme.textMuted; font.pixelSize: 10
                                width: parent.width; elide: Text.ElideRight
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.selectedPortableSkill = App.portableSkill(modelData.name)
                        }
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: root.portableSkillRows.length === 0
                        text: "No hay skills instalados"
                        color: Theme.textMuted; font.pixelSize: 12
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true
                color: Theme.inputBg; radius: 8; border.color: Theme.borderColor
                ScrollView {
                    anchors.fill: parent; anchors.margins: 8
                    TextArea {
                        readOnly: true; selectByMouse: true
                        wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                        color: Theme.textPrimary; background: null
                        font { family: Theme.codeFont; pixelSize: 11 }
                        text: root.selectedPortableSkill.instructions
                              || "Seleccioná una habilidad para inspeccionar sus instrucciones."
                    }
                }
            }
        }
    }

    // ── Editor de memoria por proyecto (.llamacode/memory.md) ──────────────
    Dialog {
        id: memoryDialog
        property alias text: memoryArea.text
        modal: true
        parent: Overlay.overlay
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: 620
        height: 480
        closePolicy: Popup.CloseOnEscape

        background: Rectangle {
            color: Theme.popupBg; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
        }
        Overlay.modal: Rectangle { color: Theme.overlayColor }

        header: Rectangle {
            color: Theme.popupHeaderBg; height: 56; radius: 12
            // Borde propio: el encabezado tapaba el del fondo y en OLED parecía flotar.
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.bottom: parent.bottom; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Column {
                anchors { left: parent.left; leftMargin: 22; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text { text: "Memoria del proyecto"; color: Theme.textPrimary; font.pixelSize: 14; font.bold: true }
                Text {
                    text: ".llamacode/memory.md · se inyecta en el system prompt del agente"
                    font.pixelSize: 11; color: Theme.textMuted
                }
            }
        }

        footer: Rectangle {
            color: Theme.popupHeaderBg; height: 56; radius: 12
            border.color: Theme.popupBorderColor; border.width: 1
            Rectangle { anchors.top: parent.top; x: 1; width: parent.width - 2; height: 12; color: Theme.popupHeaderBg }
            Rectangle { anchors.top: parent.top; width: parent.width; height: 1;  color: Theme.popupHeaderBorder }
            Row {
                anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
                spacing: 10
                LcButton { text: "Cancelar"; secondary: true; onClicked: memoryDialog.close() }
                LcButton {
                    text: "Guardar"
                    onClicked: { App.writeAgentMemory("", memoryArea.text); memoryDialog.close() }
                }
            }
        }

        contentItem: Rectangle {
            color: Theme.inputBg; radius: 8
            border.color: Theme.borderColor
            clip: true
            ScrollView {
                anchors.fill: parent; anchors.margins: 2
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    id: memoryArea
                    placeholderText: "Convenciones, comandos de build/test, arquitectura, do/don't del proyecto…"
                    color: Theme.textPrimary
                    placeholderTextColor: Theme.textMuted
                    font { family: Theme.codeFont; pixelSize: 12 }
                    wrapMode: TextArea.WrapAtWordBoundaryOrAnywhere
                    background: null
                    padding: 10
                    selectByMouse: true
                }
            }
        }
    }
}
