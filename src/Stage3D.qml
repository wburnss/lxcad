import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material as Style
import QtQuick3D
import QtQuick3D.AssetUtils
import QtQuick3D.Helpers
import Lxcad

// The rig in 3D: the stage floor, the pipes, every fixture with its own
// models (or boxes where its file has none), and the beams straight down.
// Plan millimetres become centimetres here, Y up, with the audience at +Z.
Item {
    id: stage
    property bool showBeams: true
    // A line drawing instead of a lit scene: washed-out faces with dark
    // outlines, and every fixture as its GDTF boxes (no models to load).
    property bool sketch: false
    // Room the page around keeps for its own buttons: on the right, and above.
    property real rightReserve: 0
    property real topReserve: 0
    readonly property rect extent: plan.revision >= 0 ? plan.extent() : Qt.rect(0, 0, 0, 0)

    function toScene(x, y, z) { return Qt.vector3d(x / 10, z / 10, -y / 10) }
    // What is under (x, y) in the view. View3D.pick() misses here (Qt 6.12, a
    // view not at the window's corner), so the ray is cast from the camera.
    function pickAt(x, y) {
        const a = view.mapTo3DScene(Qt.vector3d(x, y, 0))
        const b = view.mapTo3DScene(Qt.vector3d(x, y, 1000))
        return view.rayPick(a, b.minus(a).normalized())
    }
    // Back to the view from the audience, framing the whole rig.
    function home() { look("home") }
    // The viewpoint last asked for: "home" (three quarters from the audience),
    // "top" (straight down, upstage at the top as on the plan), "front", "side" (from stage left).
    property string viewpoint: "home"
    property bool looking: false
    function look(where) {
        looking = true
        viewpoint = where
        const cx = (extent.x + extent.width / 2) / 10, cy = -(extent.y + extent.height / 2) / 10
        const w = Math.max(400, extent.width / 10), d = Math.max(400, extent.height / 10)
        const aspect = Math.max(0.2, view.width / Math.max(1, view.height))
        // Far enough back for `across` by `up` (cm) to fill the view, with a margin.
        // From above the lens is wide and close, so what hangs higher shows
        // bigger: a tipped frame reads as a trapezoid, as in the 3D view.
        camera.fieldOfView = where === "top" ? 80 : 45
        const fit = (across, up) => Math.max(up, across / aspect) / (2 * Math.tan(camera.fieldOfView * Math.PI / 360)) * 1.12
        if (where === "top") {
            const tall = plan.extentInView("front")
            const highest = Math.max(300, (tall.y + tall.height) / 10)
            orbit.position = Qt.vector3d(cx, 0, cy)
            orbit.eulerRotation = Qt.vector3d(-90, 0, 0)
            // Fitted at the rig's height, and never lower than 3 m above its top.
            camera.position = Qt.vector3d(0, 0, Math.max(highest + 300, highest + fit(w, d)))
        } else if (where === "front") {
            orbit.position = Qt.vector3d(cx, 400, cy)
            orbit.eulerRotation = Qt.vector3d(0, 0, 0)
            camera.position = Qt.vector3d(0, 0, Math.max(500, fit(w, 1000) + d / 2))
        } else if (where === "side") {
            orbit.position = Qt.vector3d(cx, 400, cy)
            orbit.eulerRotation = Qt.vector3d(0, 90, 0)
            camera.position = Qt.vector3d(0, 0, Math.max(500, fit(d, 1000) + w / 2))
        } else {
            orbit.position = Qt.vector3d(cx, 300, cy)
            orbit.eulerRotation = Qt.vector3d(-24, -20, 0)
            camera.position = Qt.vector3d(0, 0, Math.max(450, Math.max(extent.width, extent.height) / 10 * 1.9))
        }
        looking = false
    }
    Component.onCompleted: home()

    View3D {
        id: view
        objectName: "view3d"
        anchors.fill: parent
        camera: camera
        // Resized, a viewpoint is framed again (unless turned by hand since).
        onWidthChanged: refit.restart()
        onHeightChanged: refit.restart()
        Timer {
            id: refit
            interval: 50
            onTriggered: if (stage.viewpoint !== "" && view.width > 0 && view.height > 0) stage.look(stage.viewpoint)
        }

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: stage.sketch ? "#f4f1ea" : theme.light ? Qt.darker(theme.background, 1.08) : "#2b2d33"
            // The sketch draws its own lines from the depth: no need to smooth twice.
            antialiasingMode: stage.sketch ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
            effects: stage.sketch ? [sketchEffect] : []
        }

        Effect {
            id: sketchEffect
            readonly property color paper: "#f4f1ea"
            readonly property color ink: "#23262d"
            readonly property real wash: 0.45
            readonly property real lineWidth: Math.max(1, Screen.devicePixelRatio)
            passes: Pass {
                shaders: Shader {
                    stage: Shader.Fragment
                    shader: "qrc:/sketch.frag"
                }
            }
        }

        Node {
            id: orbit
            // Turned by hand: no longer one of the viewpoints.
            onEulerRotationChanged: if (!stage.looking) stage.viewpoint = ""
            PerspectiveCamera {
                id: camera
                clipNear: 10
                clipFar: 50000
                fieldOfView: 45
                // A light from the viewer's side, so the black bodies most
                // fixture models have still show their shape.
                DirectionalLight {
                    eulerRotation: Qt.vector3d(-10, 0, 0)
                    brightness: 0.9
                }
            }
        }

        DirectionalLight {
            eulerRotation: Qt.vector3d(-55, -30, 0)
            brightness: 1.1
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-20, 150, 0)
            brightness: 0.45
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(70, 0, 0)
            brightness: 0.25
        }

        // The stage floor, a little larger than the rig, with the setting line.
        Model {
            source: "#Rectangle"
            position: Qt.vector3d((stage.extent.x + stage.extent.width / 2) / 10, -0.5, -(stage.extent.y + stage.extent.height / 2) / 10)
            eulerRotation.x: -90
            scale: Qt.vector3d((stage.extent.width + 4000) / 1000, (stage.extent.height + 4000) / 1000, 1)
            materials: PrincipledMaterial {
                baseColor: stage.sketch ? "#e6e2d8" : theme.light ? "#c9c9c9" : "#2a2a2e"
                roughness: 0.9
            }
        }
        Model {
            source: "#Cube"
            position: Qt.vector3d((stage.extent.x + stage.extent.width / 2) / 10, 0, 0)
            scale: Qt.vector3d((stage.extent.width + 4000) / 1000, 0.01, 0.02)
            materials: PrincipledMaterial { baseColor: theme.accent; lighting: PrincipledMaterial.NoLighting }
        }

        // Boxes (risers, set pieces) and drapes, as the plan draws them.
        Repeater3D {
            model: plan.boxes(plan.revision)
            delegate: Model {
                id: boxModel
                required property var modelData
                readonly property bool drape: modelData.kind === "drape"
                // A drape is cloth in folds; a box, a block.
                source: drape ? "" : "#Cube"
                geometry: drape ? drapeCloth : null
                DrapeGeometry {
                    id: drapeCloth
                    width: Math.max(10, boxModel.modelData.width)
                    height: Math.max(10, boxModel.modelData.height)
                }
                position: stage.toScene(modelData.x, modelData.y, modelData.z)
                eulerRotation.y: modelData.rotation
                scale: drape ? Qt.vector3d(1, 1, 1)
                             : Qt.vector3d(Math.max(10, modelData.width) / 1000, Math.max(10, modelData.height) / 1000,
                                           Math.max(10, modelData.depth) / 1000)
                pickable: true
                property string uuid: modelData.uuid
                materials: PrincipledMaterial {
                    // Black cloth and grey decks, as they are; the layer's color is for the plan.
                    baseColor: boxModel.modelData.selected ? theme.accent : boxModel.drape ? "#18181c" : "#5a5a60"
                    roughness: boxModel.drape ? 1 : 0.7
                    cullMode: boxModel.drape ? Material.NoCulling : Material.BackFaceCulling
                }
            }
        }

        Repeater3D {
            model: plan.pipeCount
            delegate: Node {
                id: pipeNode
                required property int index
                readonly property var p: plan.pipeAt(index, plan.revision)
                visible: p.visible !== false
                // At the middle of its section, turned, sloped and rolled as it is.
                position: p.middle || Qt.vector3d(0, 0, 0)
                rotation: p.orientation || Qt.quaternion(1, 0, 0, 0)
                readonly property color tubeColor: p.selected ? theme.accent : (p.color || "") !== "" ? p.color : "#9a9a9a"
                Model {
                    visible: (pipeNode.p.chords || []).length === 0
                    source: "#Cylinder"
                    eulerRotation.z: 90
                    // A 48 mm tube.
                    scale: Qt.vector3d(0.048, pipeNode.p.length / 1000, 0.048)
                    pickable: true
                    property string uuid: pipeNode.p.uuid
                    materials: trussMetal
                }
                // A truss: each straight run of it (one, or a corner's legs) with its chords
                // at their real spacing up from the trim height, and the diagonals of its sides.
                Repeater3D {
                    // By count, so a change elsewhere on the plan keeps these meshes.
                    model: (pipeNode.p.legs || []).length
                    delegate: Node {
                        id: legNode
                        required property int index
                        readonly property var modelData: pipeNode.p.legs[index] || ({})
                        position: modelData.position
                        eulerRotation.y: modelData.angle
                        // Its section from the trim up, about the pipe's middle line.
                        Node {
                            Model {
                                position.y: -(pipeNode.p.sectionHeight || 0) / 20
                                geometry: TrussGeometry {
                                    truss: pipeNode.p.truss || ""
                                    length: legNode.modelData.length
                                    parts: legNode.modelData.parts
                                    startPlate: legNode.modelData.startPlate
                                    clipAt: legNode.modelData.clipAt || 0
                                    clipSlope: legNode.modelData.clipSlope || 0
                                }
                                pickable: true
                                property string uuid: pipeNode.p.uuid
                                materials: trussMetal
                            }
                        }
                    }
                }
                // A stand's round base, on the floor (its own position: outside the pipe's frame).
                Model {
                    visible: !!pipeNode.p.base
                    parent: pipeNode.parent
                    source: "#Cylinder"
                    position: pipeNode.p.base ? pipeNode.p.base.position : Qt.vector3d(0, 0, 0)
                    scale: pipeNode.p.base ? Qt.vector3d(pipeNode.p.base.diameter / 100, pipeNode.p.base.thickness / 100,
                                                         pipeNode.p.base.diameter / 100) : Qt.vector3d(0, 0, 0)
                    pickable: true
                    property string uuid: pipeNode.p.uuid
                    materials: PrincipledMaterial {
                        baseColor: pipeNode.p.selected ? theme.accent : "#2a2a2e"
                        metalness: 0.2
                        roughness: 0.6
                    }
                }
                // A corner's block at its node.
                Model {
                    visible: pipeNode.p.corner === true
                    source: "#Cube"
                    position: pipeNode.p.hub && pipeNode.p.hub.position ? pipeNode.p.hub.position : Qt.vector3d(0, 0, 0)
                    scale: pipeNode.p.hub && pipeNode.p.hub.size ? pipeNode.p.hub.size : Qt.vector3d(0, 0, 0)
                    pickable: true
                    property string uuid: pipeNode.p.uuid
                    materials: trussMetal
                }
                PrincipledMaterial {
                    id: trussMetal
                    cullMode: Material.NoCulling
                    baseColor: pipeNode.tubeColor
                    // Brushed aluminium: with no sky to reflect, a full metal looks black.
                    metalness: 0.35
                    roughness: 0.45
                }
            }
        }

        Repeater3D {
            model: plan.fixtureCount
            delegate: Node {
                id: fixtureNode
                required property int index
                readonly property var f: plan.fixtureAt(index, plan.revision)
                // Only when its type changes: anything else about it leaves its parts loaded.
                readonly property string type: f.type || ""
                readonly property var scene: backend.library.count >= 0 ? backend.library.scene3d(type) : ({})
                readonly property bool colored: (f.color || "") !== ""
                readonly property color body: f.selected ? theme.accent : f.conflict ? win.danger : colored ? f.color : "#3a3a3f"
                // Its models take the color on their own surfaces when it is selected, in
                // conflict or given a color; otherwise they keep the file's materials.
                readonly property bool painted: f.selected || f.conflict || colored
                PrincipledMaterial {
                    id: paint
                    baseColor: fixtureNode.body
                    roughness: 0.55
                    metalness: 0.1
                }
                visible: f.visible !== false
                position: stage.toScene(f.x, f.y, f.z)
                // Turned, tipped, or stood on the floor the right way up.
                rotation: f.orientation

                // A type with no parts at all still shows as a small box.
                Model {
                    visible: (fixtureNode.scene.parts || []).length === 0
                    source: "#Cube"
                    position.y: -15
                    scale: Qt.vector3d(0.3, 0.3, 0.3)
                    pickable: true
                    property string uuid: fixtureNode.f.uuid
                    materials: PrincipledMaterial { baseColor: fixtureNode.body }
                }

                Repeater3D {
                    model: fixtureNode.scene.parts || []
                    delegate: Node {
                        id: part
                        required property var modelData
                        position: modelData.position
                        rotation: modelData.rotation
                        readonly property bool hasModel: modelData.model.toString() !== "" && loader.status === RuntimeLoader.Success
                        // The loaded models' own materials, to give back when the paint comes off.
                        property var originals: []
                        function repaint() {
                            if (!hasModel) return
                            if (originals.length === 0) {
                                const found = []
                                const walk = (node) => {
                                    const kids = node.children || []
                                    for (let i = 0; i < kids.length; ++i) {
                                        const k = kids[i]
                                        if (k.materials !== undefined && k.geometry !== undefined) {
                                            const own = []
                                            for (let j = 0; j < k.materials.length; ++j) own.push(k.materials[j])
                                            found.push({ model: k, materials: own })
                                        }
                                        walk(k)
                                    }
                                }
                                walk(loader)
                                originals = found
                            }
                            for (const o of originals)
                                o.model.materials = fixtureNode.painted ? [paint] : o.materials
                        }
                        // A model unloaded (sketch) and loaded again is a new set of nodes.
                        onHasModelChanged: { if (!hasModel) originals = []; repaint() }
                        Connections {
                            target: fixtureNode
                            function onPaintedChanged() { part.repaint() }
                        }

                        // The box stands in until (or unless) the model loads,
                        // and it is what a click hits either way.
                        Model {
                            source: "#Cube"
                            scale: Qt.vector3d(Math.max(0.5, part.modelData.size.x) / 100,
                                               Math.max(0.5, part.modelData.size.y) / 100,
                                               Math.max(0.5, part.modelData.size.z) / 100)
                            pickable: true
                            property string uuid: fixtureNode.f.uuid
                            materials: PrincipledMaterial {
                                baseColor: fixtureNode.body
                                // Hidden under a loaded model, which wears the color itself.
                                opacity: part.hasModel ? 0 : 1
                                alphaMode: part.hasModel ? PrincipledMaterial.Blend : PrincipledMaterial.Opaque
                                roughness: 0.6
                            }
                        }
                        RuntimeLoader {
                            id: loader
                            source: stage.sketch ? "" : part.modelData.model
                            // glTF is in metres.
                            scale: Qt.vector3d(100, 100, 100)
                        }
                    }
                }

                Repeater3D {
                    model: stage.showBeams ? (fixtureNode.scene.beams || []) : []
                    delegate: Node {
                        id: beam
                        required property var modelData
                        position: modelData.position
                        rotation: modelData.rotation
                        // To the floor, from the fixture's own height.
                        readonly property real length: Math.max(50, fixtureNode.f.z / 10 + modelData.position.y)
                        readonly property real spread: Math.tan(Math.min(80, modelData.angle) / 2 * Math.PI / 180) * length + modelData.radius
                        Model {
                            source: "#Cone"
                            // The cone's base sits at its origin and its tip 100 above:
                            // lowered by its length, the tip is at the lens and the
                            // base on the floor.
                            position.y: -beam.length
                            scale: Qt.vector3d(beam.spread / 50, beam.length / 100, beam.spread / 50)
                            pickable: false
                            castsShadows: false
                            receivesShadows: false
                            materials: PrincipledMaterial {
                                lighting: PrincipledMaterial.NoLighting
                                baseColor: fixtureNode.f.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 1)
                                         : fixtureNode.colored ? fixtureNode.f.color : "#fff6d8"
                                // Many-celled fixtures overlap their beams; together they stay as bright as one.
                                opacity: (fixtureNode.colored || fixtureNode.f.selected ? 0.15 : 0.09)
                                         / Math.sqrt(Math.max(1, (fixtureNode.scene.beams || []).length))
                                alphaMode: PrincipledMaterial.Blend
                                blendMode: PrincipledMaterial.Screen
                                cullMode: Material.NoCulling
                                depthDrawMode: Material.NeverDepthDraw
                            }
                        }
                    }
                }
            }
        }
    }

    OrbitCameraController {
        anchors.fill: parent
        origin: orbit
        camera: camera
        panEnabled: true
    }

    // A fixture is picked up and moved where it was grabbed: across, at its
    // own height (it hangs on a pipe it is dropped on), or up and down with
    // Shift. Anywhere else, the press goes on to the camera.
    MouseArea {
        id: grab
        objectName: "fixtureGrab"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        // Once a fixture is grabbed the camera's drag must not take over.
        preventStealing: true
        property string uuid: ""
        property bool moved: false
        property bool lifting: false
        property point pressAt
        property vector3d anchor   // where it was grabbed, in the scene
        property vector3d normal   // the plane it moves in

        // Where the ray under (x, y) meets the plane through `anchor`.
        function onPlane(x, y) {
            const a = view.mapTo3DScene(Qt.vector3d(x, y, 0))
            const b = view.mapTo3DScene(Qt.vector3d(x, y, 1000))
            const dir = b.minus(a)
            const denom = dir.dotProduct(normal)
            if (Math.abs(denom) < 1e-6) return null
            const t = anchor.minus(a).dotProduct(normal) / denom
            return t < 0 ? null : a.plus(dir.times(t))
        }
        onPressed: (mouse) => {
            win.leaveFields() // the arrows and keys go to the plan again, not a field
            const hit = stage.pickAt(mouse.x, mouse.y)
            const id = hit.objectHit && hit.objectHit.uuid !== undefined ? hit.objectHit.uuid : ""
            if (id === "" || !plan.isFixture(id)) { mouse.accepted = false; return }
            uuid = id
            moved = false
            pressAt = Qt.point(mouse.x, mouse.y)
            anchor = hit.scenePosition
            lifting = (mouse.modifiers & Qt.ShiftModifier) !== 0
            if (lifting) {
                // Upright, facing the camera.
                const f = camera.scenePosition.minus(anchor)
                normal = Qt.vector3d(f.x, 0, f.z).normalized()
            } else {
                normal = Qt.vector3d(0, 1, 0)
            }
        }
        onPositionChanged: (mouse) => {
            if (uuid === "") return
            if (!moved && Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < 4) return
            const p = onPlane(mouse.x, mouse.y)
            if (p === null) return
            if (!moved) {
                if (plan.selection.indexOf(uuid) < 0) plan.select(uuid, false)
                plan.beginMove()
                moved = true
            }
            // In 5 cm steps, as on the plan; scene units are centimetres.
            const d = p.minus(anchor)
            if (lifting) plan.liftSelectionBy(Math.round(d.y * 10 / 50) * 50)
            else plan.moveSelectionBy(Math.round(d.x * 10 / 50) * 50, Math.round(-d.z * 10 / 50) * 50)
        }
        onReleased: (mouse) => {
            if (uuid === "") return
            if (moved) plan.endMove()
            else plan.select(uuid, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
            uuid = ""
            moved = false
        }
        onCanceled: { if (moved) plan.endMove(); uuid = ""; moved = false }
        cursorShape: uuid !== "" && moved ? Qt.ClosedHandCursor : Qt.ArrowCursor
        onWheel: (wheel) => wheel.accepted = false
    }

    // A click without a drag selects what is under it; Shift or Ctrl adds.
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: (point, button) => {
            const hit = stage.pickAt(point.position.x, point.position.y)
            const uuid = hit.objectHit && hit.objectHit.uuid !== undefined ? hit.objectHit.uuid : ""
            // Fixtures are the grab's above, which selects them itself.
            if (uuid !== "" && plan.isFixture(uuid)) return
            const additive = point.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
            if (uuid !== "") plan.select(uuid, additive)
            else if (!additive) plan.clearSelection()
        }
    }

    // Viewpoints, at the top in the middle: from above in perspective, from the
    // front, from the side, and the three-quarter view.
    Flow {
        objectName: "viewpoints"
        // At the top left, clear of what the page puts at the top right; on two
        // lines when it is narrow.
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 10
        anchors.topMargin: 10 + stage.topReserve
        width: Math.max(160, parent.width - 20 - stage.rightReserve)
        spacing: 2
        Repeater {
            model: [
                { where: "top", text: qsTr("Top") },
                { where: "front", text: qsTr("Front") },
                { where: "side", text: qsTr("Side") },
                { where: "home", text: qsTr("¾") }
            ]
            delegate: Button {
                required property var modelData
                objectName: "viewpoint_" + modelData.where
                text: modelData.text
                flat: stage.viewpoint !== modelData.where
                highlighted: stage.viewpoint === modelData.where
                focusPolicy: Qt.NoFocus
                font.pixelSize: 12
                implicitHeight: 32
                topInset: 0
                bottomInset: 0
                Style.Material.roundedScale: theme.radius
                Style.Material.foreground: stage.viewpoint === modelData.where ? theme.accentForeground : theme.foreground
                onClicked: stage.look(modelData.where)
            }
        }
        // This camera, for the 3D drawing in the PDF.
        Button {
            objectName: "sketchCamera"
            text: qsTr("Use for the PDF")
            flat: true
            focusPolicy: Qt.NoFocus
            font.pixelSize: 12
            implicitHeight: 32
            topInset: 0
            bottomInset: 0
            Style.Material.roundedScale: theme.radius
            Style.Material.foreground: theme.foreground
            ToolTip.visible: hovered
            ToolTip.text: qsTr("The PDF's 3D page will look from here")
            ToolTip.delay: 600
            onClicked: {
                const at = camera.scenePosition, f = camera.forward
                plan.setSketchCamera(Qt.vector3d(at.x * 10, -at.z * 10, at.y * 10), Qt.vector3d(f.x, -f.z, f.y))
                backend.say(qsTr("The PDF's 3D page now looks from this view"))
            }
        }
        Button {
            objectName: "sketchAddCamera"
            text: qsTr("Add to the PDF")
            flat: true
            focusPolicy: Qt.NoFocus
            font.pixelSize: 12
            implicitHeight: 32
            topInset: 0
            bottomInset: 0
            Style.Material.roundedScale: theme.radius
            Style.Material.foreground: theme.foreground
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Another 3D page in the PDF, looking from here")
            ToolTip.delay: 600
            onClicked: {
                const at = camera.scenePosition, f = camera.forward
                plan.addSketchView(Qt.vector3d(at.x * 10, -at.z * 10, at.y * 10), Qt.vector3d(f.x, -f.z, f.y))
                backend.say(qsTr("The PDF has a 3D page more, from this view"))
            }
        }
    }
}
