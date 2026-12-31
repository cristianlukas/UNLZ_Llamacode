import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LlamaCode 1.0

// Sección "systemSection" de Configuración, extraída de SettingsPage.qml (antes
// 3.500 líneas en un solo archivo). La visibilidad la decide la página.
ColumnLayout {
    id: section
    Layout.fillWidth: true
    spacing: 10

    Text {
        text: (App.langV, App.l("settings.system")).toUpperCase()
        color: Theme.accent
        font.pixelSize: 11
        font.bold: true
    }

    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: Theme.borderColor
        radius: 10
        implicitHeight: updateChannelRow.implicitHeight + 32

        RowLayout {
            id: updateChannelRow
            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 16 }
            spacing: 16

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    text: "Canal de actualizaciones"
                    color: Theme.textPrimary
                    font.pixelSize: 14
                    font.bold: true
                }
                Text {
                    text: "Prod ofrece versiones estables. Debug avisa de candidatos de prueba y al actualizar instala la configuración Debug. Build actual: "
                          + (App.buildChannel === "debug" ? "Debug" : "Prod") + "."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            LcComboBox {
                Layout.preferredWidth: 210
                model: [
                    { id: "prod", name: "Prod · estable" },
                    { id: "debug", name: "Debug · pruebas" }
                ]
                textRole: "name"
                valueRole: "id"
                currentIndex: App.updateChannel === "debug" ? 1 : 0
                onActivated: App.updateChannel = currentValue
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        color: Theme.surfaceBg
        border.color: Theme.borderColor
        radius: 10
        implicitHeight: trayInner.implicitHeight + 32

        ColumnLayout {
            id: trayInner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: (App.langV, App.l("settings.minimizeToTray"))
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: (App.langV, App.l("settings.minimizeToTrayDesc"))
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcSwitch {
                    checked: App.readSetting("window/minimizeToTray", false)
                    onToggled: {
                        App.writeSetting("window/minimizeToTray", checked)
                        if (Window.window)
                            Window.window.minimizeToTray = checked
                    }
                }
            }

            // Inicio automático: registro Run en Windows, ~/.config/autostart
            // en Linux (Debug y Prod con entradas separadas).
            Rectangle {
                Layout.fillWidth: true; height: 1; color: Theme.borderColor
                visible: Qt.platform.os === "windows" || Qt.platform.os === "linux"
            }

            RowLayout {
                Layout.fillWidth: true
                visible: Qt.platform.os === "windows" || Qt.platform.os === "linux"
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: (App.langV, App.l(Qt.platform.os === "windows" ? "settings.startWithWindows" : "settings.startWithSystem"))
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: (App.langV, App.l("settings.startWithWindowsDesc"))
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcSwitch {
                    checked: App.startWithWindowsEnabled()
                    onToggled: {
                        const error = App.setStartWithWindowsEnabled(checked)
                        if (error.length > 0)
                            checked = App.startWithWindowsEnabled()
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Resumen diario proactivo"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Una vez al día prepara un resumen de recordatorios, hasta ocho hechos personales relevantes y agenda disponible. Corre en modo de solo lectura; el apagado proactivo global y Modo privacidad lo suspenden y cancelan lo que sigue en cola. El resultado queda en Actividad y la bandeja avisa sin mostrar contenido. Requiere el agente en segundo plano y el switch proactivo global. Usa el perfil seleccionado, que puede enviar datos a un proveedor remoto si está configurado así."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcTextField {
                    id: backgroundBriefingTime
                    Layout.preferredWidth: 86
                    text: App.backgroundDailyBriefingTime
                    inputMask: "00:00;_"
                    enabled: App.backgroundDailyBriefingEnabled
                    onEditingFinished: {
                        if (text.length !== 5 || text.indexOf("_") >= 0) {
                            text = App.backgroundDailyBriefingTime
                            return
                        }
                        App.backgroundDailyBriefingTime = text
                        text = App.backgroundDailyBriefingTime
                    }
                }

                LcSwitch {
                    checked: App.backgroundDailyBriefingEnabled
                    onToggled: App.backgroundDailyBriefingEnabled = checked
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Text {
                    Layout.fillWidth: true
                    text: "Leer el resumen en voz alta cuando termine. Usa la voz configurada; no activa el micrófono ni interrumpe Charla."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                LcSwitch {
                    enabled: App.backgroundDailyBriefingEnabled
                    checked: App.backgroundVoiceAnnouncementsEnabled
                    onToggled: App.backgroundVoiceAnnouncementsEnabled = checked
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Silencio horario sólo para la voz del resumen; el aviso y el resultado mantienen su configuración independiente."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                LcSwitch {
                    checked: App.backgroundVoiceQuietHoursEnabled
                    enabled: App.backgroundDailyBriefingEnabled && App.backgroundVoiceAnnouncementsEnabled
                    Accessible.name: "Pausa horaria de la voz del resumen"
                    onToggled: App.backgroundVoiceQuietHoursEnabled = checked
                }
                Text { text: "desde"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: backgroundVoiceQuietStart
                    Layout.preferredWidth: 68
                    enabled: App.backgroundDailyBriefingEnabled
                             && App.backgroundVoiceAnnouncementsEnabled
                             && App.backgroundVoiceQuietHoursEnabled
                    text: App.backgroundVoiceQuietHoursStart
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Inicio del silencio de voz, hora local HH:mm"
                    onEditingFinished: {
                        App.backgroundVoiceQuietHoursStart = text
                        text = App.backgroundVoiceQuietHoursStart
                    }
                }
                Text { text: "hasta"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: backgroundVoiceQuietEnd
                    Layout.preferredWidth: 68
                    enabled: App.backgroundDailyBriefingEnabled
                             && App.backgroundVoiceAnnouncementsEnabled
                             && App.backgroundVoiceQuietHoursEnabled
                    text: App.backgroundVoiceQuietHoursEnd
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Fin del silencio de voz, hora local HH:mm"
                    onEditingFinished: {
                        App.backgroundVoiceQuietHoursEnd = text
                        text = App.backgroundVoiceQuietHoursEnd
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Frecuencia máxima de avisos proactivos por 24 h y pausa mínima entre ellos. Lo grave no cuenta ni espera; el resto se agrupa y se avisa después."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                Text {
                    text: "máx/24 h"
                    color: Theme.textMuted
                    font.pixelSize: 10
                }
                LcTextField {
                    id: proactiveNotificationMaxPer24h
                    Layout.preferredWidth: 62
                    enabled: App.backgroundAgentEnabled
                    text: App.proactiveNotificationMaxPer24h.toString()
                    validator: IntValidator { bottom: 0; top: 100 }
                    Accessible.name: "Máximo de avisos proactivos por 24 horas"
                    onEditingFinished: {
                        const parsed = parseInt(text, 10)
                        if (isNaN(parsed)) {
                            text = App.proactiveNotificationMaxPer24h.toString()
                            return
                        }
                        App.proactiveNotificationMaxPer24h = parsed
                        text = App.proactiveNotificationMaxPer24h.toString()
                    }
                }
                Text {
                    text: "min"
                    color: Theme.textMuted
                    font.pixelSize: 10
                }
                LcTextField {
                    id: proactiveNotificationCooldown
                    Layout.preferredWidth: 62
                    enabled: App.backgroundAgentEnabled
                    text: App.proactiveNotificationCooldownMinutes.toString()
                    validator: IntValidator { bottom: 0; top: 1440 }
                    Accessible.name: "Pausa mínima entre avisos proactivos, en minutos"
                    onEditingFinished: {
                        const parsed = parseInt(text, 10)
                        if (isNaN(parsed)) {
                            text = App.proactiveNotificationCooldownMinutes.toString()
                            return
                        }
                        App.proactiveNotificationCooldownMinutes = parsed
                        text = App.proactiveNotificationCooldownMinutes.toString()
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: "Temas silenciados. También podés pedirlo por voz o en el chat: «no me avises más de las plantas». Si es algo grave, se avisa igual."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        id: mutedAlertTopicsRepeater
                        model: App.mutedAlertTopics
                        delegate: LcButton {
                            required property var modelData
                            text: String(modelData.topic) + "  ✕"
                            secondary: true
                            Accessible.name: "Volver a avisar sobre " + String(modelData.topic)
                            onClicked: App.unmuteAlertTopic(String(modelData.topic))
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    LcTextField {
                        id: mutedAlertTopicInput
                        Layout.fillWidth: true
                        placeholderText: "Tema a silenciar"
                        Accessible.name: "Tema a silenciar"
                        onAccepted: if (App.muteAlertTopic(text)) text = ""
                    }
                    LcButton {
                        text: "Silenciar"
                        secondary: true
                        enabled: mutedAlertTopicInput.text.trim().length > 0
                        onClicked: if (App.muteAlertTopic(mutedAlertTopicInput.text)) mutedAlertTopicInput.text = ""
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Pausa local del análisis proactivo"
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
                LcSwitch {
                    checked: App.proactiveAnalysisQuietHoursEnabled
                    enabled: App.backgroundAgentEnabled
                    Accessible.name: "Activar pausa horaria para análisis proactivo"
                    onToggled: App.proactiveAnalysisQuietHoursEnabled = checked
                }
                Text { text: "desde"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: proactiveAnalysisQuietStart
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.proactiveAnalysisQuietHoursEnabled
                    text: App.proactiveAnalysisQuietHoursStart
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Inicio de pausa de análisis, hora local HH:mm"
                    onEditingFinished: {
                        App.proactiveAnalysisQuietHoursStart = text
                        text = App.proactiveAnalysisQuietHoursStart
                    }
                }
                Text { text: "hasta"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: proactiveAnalysisQuietEnd
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.proactiveAnalysisQuietHoursEnabled
                    text: App.proactiveAnalysisQuietHoursEnd
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Fin de pausa de análisis, hora local HH:mm"
                    onEditingFinished: {
                        App.proactiveAnalysisQuietHoursEnd = text
                        text = App.proactiveAnalysisQuietHoursEnd
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Pausa local del resumen diario"
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
                LcSwitch {
                    checked: App.backgroundBriefingQuietHoursEnabled
                    enabled: App.backgroundAgentEnabled
                    Accessible.name: "Activar pausa horaria para el resumen diario"
                    onToggled: App.backgroundBriefingQuietHoursEnabled = checked
                }
                Text { text: "desde"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: backgroundBriefingQuietStart
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.backgroundBriefingQuietHoursEnabled
                    text: App.backgroundBriefingQuietHoursStart
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Inicio de pausa del resumen, hora local HH:mm"
                    onEditingFinished: {
                        App.backgroundBriefingQuietHoursStart = text
                        text = App.backgroundBriefingQuietHoursStart
                    }
                }
                Text { text: "hasta"; color: Theme.textMuted; font.pixelSize: 10 }
                LcTextField {
                    id: backgroundBriefingQuietEnd
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.backgroundBriefingQuietHoursEnabled
                    text: App.backgroundBriefingQuietHoursEnd
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Fin de pausa del resumen, hora local HH:mm"
                    onEditingFinished: {
                        App.backgroundBriefingQuietHoursEnd = text
                        text = App.backgroundBriefingQuietHoursEnd
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Pausa avisos proactivos dentro de esta franja horaria local. Lo generado sigue disponible en Actividad."
                    color: Theme.textMuted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                }
                LcSwitch {
                    checked: App.proactiveQuietHoursEnabled
                    enabled: App.backgroundAgentEnabled
                    Accessible.name: "Pausa horaria de avisos proactivos"
                    onToggled: App.proactiveQuietHoursEnabled = checked
                }
                Text {
                    text: "desde"
                    color: Theme.textMuted
                    font.pixelSize: 10
                }
                LcTextField {
                    id: proactiveQuietHoursStart
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.proactiveQuietHoursEnabled
                    text: App.proactiveQuietHoursStart
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Inicio de pausa horaria, hora local HH:mm"
                    onEditingFinished: {
                        App.proactiveQuietHoursStart = text
                        text = App.proactiveQuietHoursStart
                    }
                }
                Text {
                    text: "hasta"
                    color: Theme.textMuted
                    font.pixelSize: 10
                }
                LcTextField {
                    id: proactiveQuietHoursEnd
                    Layout.preferredWidth: 68
                    enabled: App.backgroundAgentEnabled && App.proactiveQuietHoursEnabled
                    text: App.proactiveQuietHoursEnd
                    validator: RegularExpressionValidator { regularExpression: /^(?:[01]\d|2[0-3]):[0-5]\d$/ }
                    Accessible.name: "Fin de pausa horaria, hora local HH:mm"
                    onEditingFinished: {
                        App.proactiveQuietHoursEnd = text
                        text = App.proactiveQuietHoursEnd
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: "Notificaciones de análisis proactivo"
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
                LcSwitch {
                    checked: App.proactiveAnalysisNotificationsEnabled
                    enabled: App.backgroundAgentEnabled
                    Accessible.name: "Notificar análisis proactivo"
                    onToggled: App.proactiveAnalysisNotificationsEnabled = checked
                }
                Text {
                    text: "Resumen diario"
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
                LcSwitch {
                    checked: App.backgroundBriefingNotificationsEnabled
                    enabled: App.backgroundAgentEnabled
                    Accessible.name: "Notificar resumen diario"
                    onToggled: App.backgroundBriefingNotificationsEnabled = checked
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Agente en segundo plano"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Lo inicia al iniciar sesión con el perfil seleccionado y entrega recordatorios aunque la ventana esté cerrada. Puede cargar un modelo y consumir memoria GPU y energía. Las integraciones remotas siguen dependiendo de la configuración."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcSwitch {
                    checked: App.backgroundAgentEnabled
                    onToggled: App.backgroundAgentEnabled = checked
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            Rectangle {
                Layout.fillWidth: true
                color: Theme.surfaceBg
                border.color: Theme.borderColor
                radius: 10
                implicitHeight: barkPushSettings.implicitHeight + 32

                ColumnLayout {
                    id: barkPushSettings
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "Notificaciones móviles Bark"
                            color: Theme.textPrimary
                            font.pixelSize: 14
                            font.bold: true
                            Layout.fillWidth: true
                        }
                        LcSwitch {
                            checked: App.barkPushEnabled
                            onToggled: App.barkPushEnabled = checked
                        }
                    }

                    Text {
                        text: "Opcional para la app Bark de iOS y tu servidor Bark. Se envían sólo avisos de recordatorios y del resumen diario. Endpoint HTTPS terminado en /push; HTTP sólo se admite para localhost. La clave queda en SecretStore."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        LcTextField {
                            id: barkEndpointField
                            Layout.fillWidth: true
                            text: App.barkPushEndpoint
                            placeholderText: "https://tu-servidor-bark/push"
                            onEditingFinished: {
                                App.barkPushEndpoint = text
                                text = App.barkPushEndpoint
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        LcTextField {
                            id: barkDeviceKeyField
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            placeholderText: App.barkPushConfigured
                                            ? "Clave Bark guardada; ingresá otra para reemplazarla"
                                            : "Clave del dispositivo Bark"
                        }
                        Button {
                            text: "Guardar clave"
                            enabled: barkDeviceKeyField.text.length > 0
                            onClicked: {
                                if (App.setBarkPushDeviceKey(barkDeviceKeyField.text))
                                    barkDeviceKeyField.text = ""
                            }
                        }
                        Button {
                            text: "Borrar"
                            visible: App.barkPushConfigured
                            onClicked: App.clearBarkPushDeviceKey()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: App.barkPushStatus
                            color: Theme.textMuted
                            font.pixelSize: 11
                            Layout.fillWidth: true
                        }
                        Text {
                            text: "Incluir título y detalle"
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                        LcSwitch {
                            checked: App.barkPushIncludeContent
                            onToggled: App.barkPushIncludeContent = checked
                        }
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Iniciar el agente al abrir la app"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Levanta el server y el agente del último perfil al arrancar, así las Tasks programadas (cron) disparan a horario sin esperar la carga del modelo."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcSwitch {
                    checked: App.autoStartAgentOnLaunch
                    onToggled: App.autoStartAgentOnLaunch = checked
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Iniciar el agente cuando el servidor esté listo"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Si el modelo se carga sin agente (\"Iniciar solo servidor\" o un cliente LAN que lo pidió), el agente de esta PC arranca solo al quedar listo."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
                LcSwitch {
                    checked: App.agentStartWithServer
                    onToggled: App.agentStartWithServer = checked
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderColor }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: "Auto-stop por inactividad"
                        color: Theme.textPrimary
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        text: "Descarga el modelo y libera VRAM tras N minutos sin chat/agente/API. 0 = nunca."
                        color: Theme.textMuted
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }

                LcSpinBox {
                    from: 0; to: 1440; stepSize: 5
                    value: App.idleAutoStopMin
                    onValueModified: App.idleAutoStopMin = value
                    textFromValue: function(v) { return v === 0 ? "off" : v + " min" }
                }
            }
        }
    }
}
