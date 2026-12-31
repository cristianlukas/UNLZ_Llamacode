import QtQuick
import QtQuick.Controls

// Tarjeta real de acciones de INGI: aprobar manda el hash de lo mostrado, los
// botones siguen al estado y editar delega en el diálogo de la página.
ApplicationWindow {
    id: win
    width: 420; height: 300
    visible: true
    property int fails: 0
    property var edits: []
    function check(cond, msg) {
        console.log((cond ? "  PASS " : "  FAIL ") + msg)
        if (!cond) win.fails++
    }
    function button(name) {
        function walk(item) {
            if (item.objectName === name) return item
            for (let i = 0; i < item.children.length; ++i) {
                const found = walk(item.children[i])
                if (found) return found
            }
            return null
        }
        return walk(card)
    }
    function show(state) {
        card.message = ""
        card.action = { id: "action-1", hash: "abc", state: state, detail: "motivo",
                        args: { title: "<b>Pagar</b>" }, dueLocal: "2027-01-05 09:30",
                        dueText: "martes 5 de enero, 09:30" }
    }
    ProactiveActionCard {
        id: card
        width: parent.width
        jobId: "job-1"
        suggestedTitle: "Factura de luz"
        onEditRequested: (job, action, due, title) => win.edits.push([job, action, due, title])
    }
    Component.onCompleted: {
        check(!button("approveAction").visible && button("editAction").text === "Crear recordatorio…",
              "sin propuesta sólo ofrece crear una")
        button("editAction").clicked()
        check(JSON.stringify(win.edits[0]) === JSON.stringify(["job-1", "", "", "Factura de luz"]),
              "crear abre el diálogo con el título del aviso")

        show("pending")
        check(card.canApprove && button("approveAction").visible && button("rejectAction").visible,
              "pendiente: aprobar, editar y rechazar")
        button("editAction").clicked()
        check(win.edits[1][1] === "action-1" && win.edits[1][2] === "2027-01-05 09:30",
              "editar lleva los datos actuales")
        button("approveAction").clicked()
        check(App.approvals.length === 1 && App.approvals[0][0] === "action-1"
              && App.approvals[0][1] === "abc", "aprobar manda el hash mostrado")
        App.approvalResult = { ok: false, message: "La propuesta cambió." }
        button("approveAction").clicked()
        check(card.message === "La propuesta cambió.", "el rechazo del motor se muestra")
        button("rejectAction").clicked()
        check(App.proactiveCoordinator.rejected[0] === "action-1", "rechazar llega al coordinador")

        for (const state of ["expired", "revoked", "rejected", "failed"]) {
            show(state)
            check(!button("approveAction").visible && button("editAction").visible
                  && card.stateText().length > 0, state + ": no se aprueba, se puede editar")
        }
        for (const state of ["executing", "executed"]) {
            show(state)
            check(!button("approveAction").visible && !button("editAction").visible,
                  state + ": sin botones")
        }
        console.log(win.fails === 0 ? "TODO OK" : (win.fails + " FALLAS"))
        Qt.exit(win.fails === 0 ? 0 : 1)
    }
}
