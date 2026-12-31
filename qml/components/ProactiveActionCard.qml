import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Acción que INGI propone dentro de una tarjeta de actividad. Muestra
// exactamente lo que se va a ejecutar; "Aprobar" manda el hash de lo mostrado,
// así que si la propuesta cambió por debajo no se ejecuta.
ColumnLayout {
    id: root
    property string jobId: ""
    property string suggestedTitle: ""
    property var action: null
    property string message: ""
    readonly property string actionState: action ? String(action.state ?? "") : ""
    readonly property bool canApprove: actionState === "pending"
    readonly property bool canEdit: ["pending", "expired", "revoked", "rejected", "failed"]
        .indexOf(actionState) >= 0
    // La edición vive en un diálogo de la página: la lista se rehace con cada
    // novedad y perdería lo que se está escribiendo.
    signal editRequested(string jobId, string actionId, string dueLocal, string title)
    spacing: 4

    function stateText() {
        switch (actionState) {
        case "pending": return "Propuesta: nada se crea hasta que la apruebes."
        case "executing": return "Creando el recordatorio…"
        case "executed": return "✓ Recordatorio creado."
        case "rejected": return "Rechazada."
        case "expired": return "La propuesta venció. Editala para usarla."
        case "revoked": return "La propuesta ya no es válida. Editala para usarla."
        case "failed": return "No se creó. " + String(action.detail ?? "")
        }
        return ""
    }
    function approve() {
        const result = App.approveProactiveAction(String(action.id), String(action.hash))
        message = result.ok ? "" : String(result.message ?? "No se pudo ejecutar.")
    }

    Text {
        Layout.fillWidth: true
        visible: root.action !== null && String(root.action.dueText ?? "").length > 0
        text: root.action ? "Crear recordatorio: «" + String((root.action.args ?? {}).title ?? "")
                            + "» para el " + String(root.action.dueText ?? "") : ""
        textFormat: Text.PlainText
        color: Theme.textPrimary
        font.pixelSize: 11
        wrapMode: Text.WordWrap
    }
    Text {
        Layout.fillWidth: true
        visible: text.length > 0
        text: root.message.length > 0 ? root.message : root.stateText()
        textFormat: Text.PlainText
        color: root.message.length > 0 || root.actionState === "failed"
               ? Theme.warnText : Theme.textMuted
        font.pixelSize: 10
        wrapMode: Text.WordWrap
    }
    Flow {
        Layout.fillWidth: true
        spacing: 6
        visible: root.canEdit || root.action === null
        LcButton {
            objectName: "approveAction"
            visible: root.canApprove
            text: "Aprobar y crear"
            Accessible.name: "Aprobar y crear el recordatorio propuesto"
            onClicked: root.approve()
        }
        LcButton {
            objectName: "editAction"
            secondary: true
            text: root.action === null ? "Crear recordatorio…" : "Editar"
            Accessible.name: root.action === null
                ? "Crear un recordatorio a partir de este aviso"
                : "Editar el recordatorio propuesto"
            onClicked: root.editRequested(
                root.jobId, root.action ? String(root.action.id) : "",
                root.action ? String(root.action.dueLocal ?? "") : "",
                root.action ? String((root.action.args ?? {}).title ?? "") : root.suggestedTitle)
        }
        LcButton {
            objectName: "rejectAction"
            visible: root.canApprove
            secondary: true
            text: "Rechazar"
            Accessible.name: "Rechazar el recordatorio propuesto"
            onClicked: App.proactiveCoordinator.rejectAction(String(root.action.id))
        }
    }
}
