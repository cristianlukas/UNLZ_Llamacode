import QtQuick

// Contratos de UI de AgentPage.qml y ChatPage.qml REALES (staged como texto: las
// páginas necesitan todo el AppController para instanciarse). Fija lo que antes
// sólo se veía a ojo:
//  - los headers son Flow (los controles bajan de fila en vez de quedar bajo
//    los botones de minimizar/maximizar/cerrar) y reservan su ancho;
//  - con el agente detenido hay un botón "Iniciar agente" centrado;
//  - la tarjeta de computer use ofrece segundo plano / controlar la PC / cancelar;
//  - StudIA: su barra no queda bajo los botones de ventana, levanta el servidor
//    de embeddings recién al abrirse, y Main.qml la carga en el índice que le
//    da NavBar (la 16.ª entrada; Configuración pasa a ser la 17.ª).
QtObject {
    property int fails: 0

    function check(condition, message) {
        console.log((condition ? "  PASS " : "  FAIL ") + message)
        if (!condition) fails++
    }

    function read(name) {
        var xhr = new XMLHttpRequest()
        xhr.open("GET", Qt.resolvedUrl(name), false)
        xhr.send()
        return xhr.responseText || ""
    }

    // Texto desde `marker` hasta el cierre de su bloque { ... } (cuenta llaves).
    function block(text, marker) {
        const start = text.indexOf(marker)
        if (start < 0) return ""
        const open = text.indexOf("{", start)
        var depth = 0
        for (var i = open; i < text.length; ++i) {
            if (text[i] === "{") depth++
            else if (text[i] === "}") { depth--; if (depth === 0) return text.substring(start, i + 1) }
        }
        return ""
    }

    function checkHeader(page, label, headerMarker, flowId) {
        const header = block(page, headerMarker)
        check(header.length > 200, label + ": se encuentra el header")
        const flowAt = header.indexOf("id: " + flowId)
        check(flowAt > 0 && header.lastIndexOf("Flow {", flowAt) > 0, label + ": el header es un Flow")
        check(header.indexOf("RowLayout {") < 0 || header.indexOf("RowLayout {") > flowAt,
              label + ": no vuelve a RowLayout (se salía de pantalla con la ventana angosta)")
        check(header.indexOf("rightMargin: 12 + root.windowControlsReserve") > 0,
              label + ": reserva el ancho de los botones de ventana")
        check(header.indexOf("Layout.preferredHeight: " + flowId + ".implicitHeight") > 0,
              label + ": la altura sigue a las filas del Flow")
    }

    Component.onCompleted: {
        const agent = read("AgentPage.qml.txt")
        const chat = read("ChatPage.qml.txt")
        check(agent.length > 5000 && chat.length > 5000, "se leyeron AgentPage y ChatPage")

        const systemSettings = read("SettingsSystemSection.qml.txt")
        check(systemSettings.indexOf("id: proactiveNotificationMaxPer24h") > 0
              && systemSettings.indexOf("id: proactiveNotificationCooldown") > 0
              && systemSettings.indexOf('text: "máx/24 h"') > 0
              && systemSettings.indexOf('text: "min"') > 0
              && systemSettings.indexOf("App.proactiveNotificationMaxPer24h = parsed") > 0
              && systemSettings.indexOf("App.proactiveNotificationCooldownMinutes = parsed") > 0
              && systemSettings.indexOf("App.mutedAlertTopics") > 0
              && systemSettings.indexOf("App.unmuteAlertTopic(") > 0
              && systemSettings.indexOf("App.muteAlertTopic(") > 0
              && agent.indexOf("App.handleAlertMuteCommand(text)") > 0
              && systemSettings.indexOf("id: proactiveQuietHoursStart") > 0
              && systemSettings.indexOf("id: proactiveQuietHoursEnd") > 0
              && systemSettings.indexOf("App.proactiveQuietHoursEnabled = checked") > 0
              && systemSettings.indexOf("App.proactiveAnalysisQuietHoursEnabled = checked") > 0
              && systemSettings.indexOf("App.backgroundBriefingQuietHoursEnabled = checked") > 0
              && systemSettings.indexOf("id: backgroundVoiceQuietStart") > 0
              && systemSettings.indexOf("id: backgroundVoiceQuietEnd") > 0
              && systemSettings.indexOf("App.backgroundVoiceQuietHoursEnabled = checked") > 0
              && systemSettings.indexOf("App.backgroundVoiceQuietHoursStart = text") > 0
              && systemSettings.indexOf("App.backgroundVoiceQuietHoursEnd = text") > 0
              && systemSettings.indexOf("App.proactiveAnalysisNotificationsEnabled = checked") > 0
              && systemSettings.indexOf("App.backgroundBriefingNotificationsEnabled = checked") > 0,
              "Avisos proactivos: cuota, pausa horaria y categorías ajustables en Configuración")

        const chatSettings = read("SettingsChatSection.qml.txt")
        check(chatSettings.indexOf("Distribución de inferencia local · INGI-Charla") > 0
              && chatSettings.indexOf("App.modelRoles.roles") > 0
              && chatSettings.indexOf("App.modelRoles.setRole(modelData.id") > 0
              && chatSettings.indexOf("proactive_analysis: \"INGI · análisis proactivo\"") > 0
              && chatSettings.indexOf('value: "cpu"') > 0
              && chatSettings.indexOf('value: "gpu0"') > 0
              && chatSettings.indexOf('value: "gpu1"') > 0
              && chatSettings.indexOf('value: "split"') > 0,
              "INGI: Configuración distribuye los roles locales entre CPU, GPU 0, GPU 1 o split")
        check(chatSettings.indexOf("Nombre exacto del modelo local") > 0
              && chatSettings.indexOf("placeholderText: \"http://127.0.0.1:8080/v1\"") > 0
              && chatSettings.indexOf("App.modelRoles.setRole(modelData.id, { model: text })") > 0
              && chatSettings.indexOf("App.modelRoles.setRole(modelData.id, { endpoint: text })") > 0,
              "INGI: cada rol permite editar modelo y endpoint local persistentes")
        check(chatSettings.indexOf("App.serverStats") > 0
              && chatSettings.indexOf("gpu.freeMb") > 0
              && chatSettings.indexOf("Sin telemetría NVIDIA reciente") > 0
              && chatSettings.indexOf("telemetría NVIDIA reciente") > 0
              && chatSettings.indexOf("minFreeVramMb") > 0
              && chatSettings.indexOf("maxGpuUtilPct") > 0
              && chatSettings.indexOf("maxGpuTempC") > 0
              && chatSettings.indexOf("VRAM libre mínima por GPU") > 0
              && chatSettings.indexOf("Auto reserva CPU de forma conservadora") > 0
              && chatSettings.indexOf("servidores ni cambia la configuración CUDA") > 0,
              "INGI: afinidad GPU aplica margen de VRAM y mantiene routing explícito")

        check(agent.indexOf("id: responsibilityDailySchedule") > 0
              && agent.indexOf("id: responsibilityCronSchedule") > 0,
              "INGI: alta admite horarios daily y cron simultáneos")
        check(agent.indexOf("id: responsibilityResponseLanguage") > 0
              && agent.indexOf("id: responsibilityResponseDetail") > 0
              && agent.indexOf("id: responsibilityIncludeNextSteps") > 0
              && agent.indexOf("responsePreferences: {") > 0
              && agent.indexOf("no conceden permisos ni habilitan herramientas") > 0,
              "INGI: alta fija idioma, detalle y próximos pasos sin conceder acceso")
        check(agent.indexOf("id: responsibilityResponseLanguageEditor") > 0
              && agent.indexOf("id: responsibilityResponseDetailEditor") > 0
              && agent.indexOf("id: responsibilityIncludeNextStepsEditor") > 0
              && agent.indexOf("setResponsibilityResponsePreferences") > 0
              && agent.indexOf("Number(responsibilityCard.modelData.version)") > 0,
              "INGI: preferencias editables usan control optimista por versión")
        check(agent.indexOf("function parseResponsibilityContextGraphLines(raw)") > 0
              && agent.indexOf("function formatResponsibilityContextGraph(graph)") > 0
              && agent.indexOf("id: responsibilityContextGraphDialog") > 0
              && agent.indexOf("setResponsibilityContextGraph") > 0
              && agent.indexOf("root.responsibilityContextGraphVersion") > 0
              && agent.indexOf("contextGraph: parsedContextGraph.graph") > 0
              && agent.indexOf("contexto del usuario, no evidencia") > 0,
              "INGI: el grafo contextual se edita por versión y se marca como contexto no probatorio")
        check(agent.indexOf('triggerId: "daily-review"') > 0
              && agent.indexOf('var cronId = "cron-review-" + cronIndex') > 0
              && agent.indexOf("resourceId: cronId") > 0
              && agent.indexOf("triggerId: cronId") > 0,
              "INGI: cada recurrencia tiene su grant de origen exacto")
        check(agent.indexOf("responsibilityTimeZone.text.trim()") > 0
              && agent.indexOf("responsibilityCronScheduleModel.get(cronIndex).expression") > 0
              && agent.indexOf("responsibilityCronScheduleModel.count < 8") > 0,
              "INGI: el formulario envía zona IANA y hasta ocho expresiones cron")
        check(agent.indexOf("id: responsibilityDailyCatchUp") > 0
              && agent.indexOf("id: responsibilityCronCatchUp") > 0
              && agent.indexOf("maxCatchUpMinutes: [1, 5, 15, 60, 360, 1440]") > 0,
              "INGI: las ventanas de recuperación diaria y cron se eligen por separado")
        check(agent.indexOf('model: ["Sin vencimiento", "1 día", "7 días", "30 días"]') > 0
              && agent.indexOf("sources[sourceIndex].expiresAtUtc = grantExpiresAtUtc") > 0,
              "INGI: las autorizaciones ofrecen expiración UTC optativa")
        check(agent.indexOf('text: "Catálogo de fuentes autorizadas"') > 0
              && agent.indexOf("sourceGrantCatalog()") > 0
              && agent.indexOf("modelData.accountId") > 0
              && agent.indexOf("modelData.resourceId") > 0
              && agent.indexOf("App.proactiveCoordinator.revokeSourceGrant(") > 0,
              "INGI: el catálogo local lista alcance exacto y revoca grants individuales")
        check(agent.indexOf("id: responsibilityComputePlacement") > 0
              && agent.indexOf('model: ["Automática", "CPU", "GPU 0", "GPU 1", "GPU 0 + GPU 1"]') > 0
              && agent.indexOf("computePolicy: { preferred:") > 0,
              "INGI: la responsabilidad persiste su preferencia CPU/GPU")
        check(agent.indexOf("no cambia perfiles ni mueve el modelo entre GPU") > 0,
              "INGI: la preferencia de cálculo no cambia el servidor activo")
        check(agent.indexOf("id: responsibilityWallBudget") > 0
              && agent.indexOf("wallSeconds: [60, 300, 900, 3600]") > 0
              && agent.indexOf("tokens: [512, 1024, 2048, 4096]") > 0
              && agent.indexOf('model: ["512 tokens", "1.024 tokens", "2.048 tokens", "4.096 tokens"]') > 0
              && agent.indexOf("tools: 0") > 0,
              "INGI: la alta define límites de tiempo y tokens finitos; el análisis mantiene tools deshabilitadas")
        check(agent.indexOf("App.cancelProactiveAnalysis(String(modelData.id ?? \"\"))") > 0
              && agent.indexOf("Se cancelará la inferencia y quedará para revisión manual.") > 0,
              "INGI: Actividad permite detener sólo la inferencia en curso y conservarla para revisión")
        check(agent.indexOf("id: responsibilityStorageBudget") > 0
              && agent.indexOf("storageMb: [0, 1, 10, 50]") > 0,
              "INGI: la alta permite fijar un límite para el ledger de evidencia")
        check(agent.indexOf("id: responsibilityMemoryTokenBudget") > 0
              && agent.indexOf("memoryTokens: [0, 128, 256, 512, 1024]") > 0
              && agent.indexOf("Memoria previa aislada por responsabilidad") > 0
              && agent.indexOf("nunca como evidencia del evento actual") > 0,
              "INGI: la recuperación episódica está desactivada por defecto, aislada y limitada por tokens")
        check(agent.indexOf("id: responsibilityRetention") > 0
              && agent.indexOf("retentionDays: [30, 90, 365]") > 0,
              "INGI: la responsabilidad fija retención explícita para los detalles del ledger")
        check(agent.indexOf("id: responsibilityEventMaxAge") > 0
              && agent.indexOf("maxEventAgeDays: [1, 7, 30, 90]") > 0
              && agent.indexOf("eventos anteriores se guardan como descartados") > 0,
              "INGI: la responsabilidad configura la edad máxima y explica el descarte de eventos viejos")
        check(agent.indexOf("modelData.dateEvidenceState") > 0
              && agent.indexOf("modelData.explicitDateUtc") > 0
              && agent.indexOf("modelData.dateProvenance") > 0
              && agent.indexOf("Fecha explícita de origen") > 0,
              "INGI: la tarjeta etiqueta sólo fechas explícitas con su procedencia")
        check(agent.indexOf("model: App.proactiveActivity") > 0
              && agent.indexOf("modelData.evidenceSummary") > 0
              && agent.indexOf("modelData.priorityScore") > 0
              && agent.indexOf("modelData.priorityExplanation") > 0
              && agent.indexOf("modelData.response") > 0
              && agent.indexOf("modelData.scopeSummary") > 0
              && agent.indexOf("modelData.provenanceSummary") > 0
              && agent.indexOf("Procedencia registrada:") > 0
              && agent.indexOf("modelData.contentTrustSummary") > 0
              && agent.indexOf("Advertencia de contenido externo:") > 0
              && agent.indexOf("modelData.computeRouteSummary") > 0
              && agent.indexOf("modelData.riskSummary") > 0
              && agent.indexOf("modelData.actionSummary") > 0,
              "INGI: actividad muestra accion, alcance, riesgo, ranking, evidencia y resultado durable")
        check(agent.indexOf("modelData.sourceHealthState") > 0
              && agent.indexOf("freshnessThresholdMs") > 0
              && agent.indexOf("Fuente desactualizada") > 0
              && agent.indexOf("autorización vencida") > 0,
              "INGI: Actividad y las fuentes autorizadas muestran frescura, errores y grants vencidos")
        check(agent.indexOf("modelData.suggestedSlots") > 0
              && agent.indexOf("Opciones tentativas (sin aplicar)") > 0,
              "INGI: las alternativas de calendario son visibles y nunca se aplican automáticamente")
        check(agent.indexOf("id: responsibilityGithubReleases") > 0
              && agent.indexOf("id: responsibilityGithubRepositories") > 0
              && agent.indexOf("owner/repo") > 0
              && agent.indexOf("cada 6 horas") > 0
              && agent.indexOf("no descarga ni ejecuta código") > 0
              && agent.indexOf('sourceId: "github-release:" + repository') > 0,
              "INGI: watchlist técnica requiere repositorios públicos explícitos y sólo lectura")
        check(agent.indexOf("id: responsibilityLocalFiles") > 0
              && agent.indexOf("responsibilityLocalFolderDialog.open()") > 0
              && agent.indexOf("localFileGrantForPath") > 0
              && agent.indexOf("No lee ni envía el contenido") > 0
              && agent.indexOf("línea base sin avisos retrospectivos") > 0,
              "INGI: la vigilancia local requiere elegir carpeta y sólo compara metadatos con baseline")
        check(agent.indexOf('text: "Abrir fuente"') > 0
              && agent.indexOf('sourceUrl.indexOf("https://") === 0') > 0
              && agent.indexOf("Qt.openUrlExternally(sourceUrl)") > 0,
              "INGI: la tarjeta abre sólo evidencia HTTPS ya saneada")
        check(agent.indexOf("modelData.feedbackRating") > 0
              && agent.indexOf("recordJobFeedback") > 0
              && agent.indexOf("not_helpful") > 0,
              "INGI: el usuario puede registrar si el análisis le resultó útil")
        check(agent.indexOf("saveProactiveEvidenceToPersonalMemory") > 0
              && agent.indexOf("Guardar evidencia en memoria personal") > 0
              && agent.indexOf("enabled: App.proactiveCoordinator.globallyEnabled") > 0
              && agent.indexOf("!App.privacyModeEnabled") > 0
              && agent.indexOf("sólo se guarda evidencia original") > 0,
              "INGI: el guardado personal requiere clic y copia sólo evidencia con retención de responsabilidad")
        check(agent.indexOf("deferPendingJob") > 0 && agent.indexOf("cancelPendingJob") > 0,
              "INGI: las tarjetas permiten posponer o cancelar sólo trabajo pendiente")
        check(agent.indexOf('Accessible.name: "Activar o pausar el seguimiento proactivo global"') > 0
              && agent.indexOf('Accessible.name: "Actividad proactiva reciente"') > 0
              && agent.indexOf('Accessible.name: "Análisis proactivo: "') > 0
              && agent.indexOf('Accessible.description: "Alcance: "') > 0
              && agent.indexOf('Accessible.name: "Posponer una hora el análisis proactivo de "') > 0
              && agent.indexOf('Accessible.name: "Cancelar el análisis proactivo pendiente de "') > 0,
              "INGI: actividad, alcance y acciones de las tarjetas tienen nombres accesibles sin IDs de cuenta/recurso")
        const proactiveActivityStart = agent.indexOf("id: proactiveActivityList")
        const responsibilityListStart = agent.indexOf("id: responsibilityList", proactiveActivityStart)
        const proactiveActivity = proactiveActivityStart >= 0 && responsibilityListStart > proactiveActivityStart
            ? agent.substring(proactiveActivityStart, responsibilityListStart) : ""
        check(proactiveActivity.length > 0
              && proactiveActivity.indexOf("Accessible.name: \"Análisis proactivo: \"") > 0
              && proactiveActivity.indexOf("Accessible.description: \"Alcance: \"") > 0
              && proactiveActivity.indexOf("modelData.accountId") < 0
              && proactiveActivity.indexOf("modelData.resourceId") < 0,
              "INGI: el árbol accesible de actividad no incorpora IDs de cuenta/recurso")
        check(agent.indexOf('Accessible.name: "Modo de autonomía de "') > 0
              && agent.indexOf('Accessible.name: "Guardar preferencias de respuesta de "') > 0
              && agent.indexOf('Accessible.name: (modelData.state === "paused" ? "Reanudar " : "Pausar ")') > 0
              && agent.indexOf('Accessible.name: "Revocar la responsabilidad "') > 0
              && agent.indexOf('Accessible.name: "Actualizar el avance de "') > 0,
              "INGI: los controles de responsabilidad anuncian su propósito y alcance")
        check(agent.indexOf("id: responsibilityPlanDialog") > 0
              && agent.indexOf("setResponsibilityPlanStages") > 0
              && agent.indexOf("id: responsibilityPlanDraftModel") > 0
              && agent.indexOf('text: "Editar plan por etapas"') > 0
              && agent.indexOf('model: ["Pendiente", "En curso", "Completa", "Bloqueada"]') > 0
              && agent.indexOf("preconditionEvidence") > 0
              && agent.indexOf("verificationEvidence") > 0
              && agent.indexOf("checkpointNote") > 0
              && agent.indexOf("checkpointAtUtc") > 0
              && agent.indexOf("Checkpoint para retomar el trabajo") > 0
              && agent.indexOf("Qué se comprobará para darla por completa") > 0
              && agent.indexOf("responsibilityPlanVersion") > 0,
              "INGI: el plan por etapas conserva precondiciones, verificación y checkpoint recuperable")
        check(agent.indexOf("En cuarentena") > 0
              && agent.indexOf("no se reintentará solo") > 0
              && agent.indexOf("retryQuarantinedJob") > 0
              && agent.indexOf("Reintentar análisis de lectura") > 0,
              "INGI: la cuarentena requiere acción manual y revalida el grant antes del análisis")
        check(agent.indexOf("setResponsibilityDeliveryChannels") > 0
              && agent.indexOf("Permitir avisos en Actividad para esta responsabilidad") > 0
              && agent.indexOf("Permitir push Bark para esta responsabilidad") > 0
              && agent.indexOf("Permitir voz proactiva para esta responsabilidad") > 0,
              "INGI: las responsabilidades exponen permisos independientes por canal")
        check(agent.indexOf("modelData.evidenceReference") > 0
              && agent.indexOf("Abrir fuente de evidencia") > 0,
              "INGI: la tarjeta vincula las referencias de evidencia con la fuente autorizada")
        check(agent.indexOf("proactive_evidence_citations_unverified:") > 0
              && agent.indexOf("Citas no verificadas; el resultado queda en Actividad") > 0,
              "INGI: la tarjeta avisa cuando la validación de citas falla y se suprimen los canales")

        checkHeader(agent, "Agente", "// Flow, no RowLayout", "headerFlow")
        checkHeader(chat, "Chat", "objectName: \"chatHeader\"", "chatHeaderFlow")

        const idle = block(agent, "// Idle / not running")
        check(idle.indexOf("App.l(\"agent.start\")") > 0, "agente detenido: botón Iniciar agente")
        check(idle.indexOf("Layout.alignment: Qt.AlignHCenter") > 0, "agente detenido: el botón está centrado")
        check(idle.indexOf("root.startSelectedAgent()") > 0, "el botón usa el mismo arranque que el header")

        const cu = block(agent, "// ── Computer use: ¿en segundo plano")
        check(cu.length > 200, "existe la tarjeta de computer use")
        check(cu.indexOf("App.answerComputerUseChoice(\"background\")") > 0, "opción En segundo plano")
        check(cu.indexOf("App.answerComputerUseChoice(\"foreground\")") > 0, "opción Controlando mi PC")
        check(cu.indexOf("App.answerComputerUseChoice(\"cancel\")") > 0, "opción Cancelar")

        const studia = read("StudiaPage.qml.txt")
        check(studia.length > 5000, "se leyó StudiaPage")
        const barra = block(studia, "// ── Barra superior ──")
        check(barra.indexOf("rightMargin: 16 + root.windowControlsReserve") > 0,
              "StudIA: la barra reserva el ancho de los botones de ventana")
        check(studia.indexOf("Component.onCompleted: Studia.activar()") > 0,
              "StudIA: el servidor de embeddings arranca al abrir la pestaña")

        const main = read("Main.qml.txt")
        check(main.indexOf("currentIndex === 15; asynchronous: true; source: \"pages/StudiaPage.qml\"") > 0,
              "Main.qml: StudiaPage en el índice 15")
        check(main.indexOf("currentIndex === 16; asynchronous: true; source: \"pages/MonitorPage.qml\"") > 0,
              "Main.qml: Monitor en el índice 16 (la 17.ª entrada de NavBar)")
        check(main.indexOf("currentIndex === 17; asynchronous: true; source: \"pages/SettingsPage.qml\"") > 0,
              "Main.qml: Configuración pasa al índice 17")

        const charla = read("CharlaPage.qml.txt")
        check(charla.length > 10000, "se leyó CharlaPage")
        check(charla.indexOf('objectName: "charlaGoogleWorkspaceCard"') > 0,
              "Ingi-Charla muestra acceso a la configuración de Google")
        check(charla.indexOf("onClicked: googleWorkspaceDialog.open()") > 0,
              "el acceso de Ingi-Charla abre su diálogo de conexión")
        check(charla.indexOf('objectName: "sttOnCpuSwitch"') > 0
              && charla.indexOf('page.cfg.sttDevice = checked ? "cpu" : "gpu"') > 0,
              "Charla: switch Whisper en CPU persiste sttDevice")
        check(charla.indexOf('objectName: "resetVoiceConfigButton"') > 0
              && charla.indexOf("App.resetVoiceConfig(page.pid)") > 0
              && charla.indexOf("visible: page.voiceCustomized") > 0,
              "Charla: voz editada en perfil de sistema se puede restaurar")
        check(charla.indexOf("GoogleWorkspaceSettingsSection") > 0,
              "el diálogo comparte los scopes y acciones de Configuración → Correo")
        const googleSettings = read("GoogleWorkspaceSettingsSection.qml")
        check(googleSettings.indexOf("Abrir Google Cloud") > 0,
              "Google: explica y enlaza la configuración sólo si falta un Client ID")
        check(googleSettings.indexOf("Qt.openUrlExternally(\"https://console.cloud.google.com/auth/clients\")") > 0,
              "Google: abre el navegador predeterminado para configurar una build propia")
        check(googleSettings.indexOf("App.googleWorkspaceClientId.trim().length > 0") > 0,
              "Google: una build configurada habilita la conexión directa")

        // Monitor: todo sale de App.monitor y el reporte se copia desde el header.
        const monitor = read("MonitorPage.qml.txt")
        check(monitor.indexOf("import LlamaCode 1.0") > 0, "Monitor: importa el módulo (Lc* desde qml/pages)")
        check(monitor.indexOf("App.monitor") > 0, "Monitor: lee App.monitor")
        check(monitor.indexOf("App.copyMonitorReport()") > 0, "Monitor: botón Copiar reporte")
        check(monitor.indexOf("PageHeader {") > 0,
              "Monitor: usa PageHeader (reserva el ancho de los botones de ventana)")

        check(monitor.indexOf("actionEnabled: root.hasData") > 0,
              "Monitor: Copiar reporte deshabilitado sin datos")

        // Benchmark: la página carga asíncrona y los Loader de encabezado se
        // creaban de a uno (faltaban de "Fixes" en adelante). Inline component.
        const bench = read("BenchmarkPage.qml.txt")
        check(bench.indexOf("text: \"tabla_") < 0, "Benchmark: títulos sin nombres internos (tabla_best_…)")
        check(bench.indexOf("sourceComponent: sortableHeader") < 0,
              "Benchmark: encabezados sin Loader")
        check((bench.match(/SortableHeader \{ column: /g) || []).length === 25,
              "Benchmark: los 25 encabezados son SortableHeader")

        // Binarios: el build MTP sólo existe para Windows.
        const bins = read("BinariesPage.qml.txt")
        check(bins.indexOf("visible: Qt.platform.os === \"windows\"") > 0,
              "Binarios: Instalar build MTP sólo en Windows")
        check(bins.indexOf("elide: Text.ElideRight") > 0, "Binarios: nombres largos recortados")

        // Agentes: mismo encabezado que el resto (título + arrastre + botones de ventana).
        const agents = read("AgentsPage.qml.txt")
        check(agents.indexOf("PageHeader {") > 0, "Agentes: usa PageHeader")
        check(agents.indexOf("selectedId.length > 0 && App.activeAgentDefinitionId === selectedId") > 0,
              "Agentes: un agente sin guardar no figura como Activo")

        // Respuestas del modelo: razonamiento plegado y markdown seguro (App.renderMarkdown,
        // sin TextEdit.MarkdownText, que cargaría HTML/imágenes remotas).
        check(agent.indexOf("function splitThink(") > 0, "Agente: separa el <think> de la respuesta")
        check(agent.indexOf("App.renderMarkdown(") > 0, "Agente: respuesta en markdown")
        check(chat.indexOf("App.renderMarkdown(") > 0, "Chat: respuesta en markdown")
        check(agent.indexOf("MarkdownText") < 0 && chat.indexOf("MarkdownText") < 0,
              "Chat/Agente: nunca TextEdit.MarkdownText (HTML crudo / imágenes remotas)")
        check(agent.indexOf("\"Segoe UI\"") < 0 && chat.indexOf("\"Segoe UI\"") < 0,
              "Chat/Agente: sin fuentes de Windows fijas")

        // Investigación: el resultado de la última corrida (p. ej. informe rechazado por
        // la auditoría) se muestra; antes quedaba escondido en researchStatus.
        const research = read("ResearchPage.qml.txt")
        check(research.indexOf("id: lastResearchCard") > 0, "Investigación: muestra el resultado de la última corrida")
        check(research.indexOf("visible: !App.researchRunning && status.length > 0") > 0,
              "Investigación: la tarjeta aparece al terminar, no durante la corrida")

        // Lanzar: columna acotada y centrada con la ventana maximizada.
        const launch = read("LaunchPage.qml.txt")
        check(launch.indexOf("Layout.maximumWidth: 1100") > 0, "Lanzar: columna acotada")

        // StudIA: se indexa desde la app (sin consola) y el servidor se levanta
        // desde la propia pestaña.
        check(studia.indexOf("tools/studia/ingest.py sobre") < 0,
              "StudIA: el primer uso no manda a correr ingest.py a mano")
        check(studia.indexOf("Studia.crearIndice(carpeta)") > 0, "StudIA: crear índice desde una carpeta")
        check(studia.indexOf("Studia.actualizarIndice()") > 0, "StudIA: actualizar índice")
        check(studia.indexOf("App.startServer(root.perfilParaIniciar)") > 0,
              "StudIA: iniciar el modelo desde la pestaña")
        check(studia.indexOf("id: franjaIndexado") > 0, "StudIA: progreso del indexado a la vista")
        check(studia.indexOf("App.downloadRecommendedModel(sugerido.repo, sugerido.archivo)") > 0,
              "StudIA: baja el modelo de embeddings con el gestor de LlamaCode")
        check(studia.indexOf("corré tools/studia/vectorizar.py") < 0,
              "StudIA: no manda a vectorizar a mano")

        console.log(fails === 0 ? "ALL PASS" : ("FAIL count=" + fails))
        Qt.exit(fails === 0 ? 0 : 1)
    }
}
