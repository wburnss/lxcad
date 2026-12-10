import QtQuick
import QtQuick3D
import QtQuick3D.AssetUtils
import QtQuick3D.Helpers
import Rigplan

// The rig in 3D: the stage floor, the pipes, every fixture with its own
// models (or boxes where its file has none), and the beams straight down.
// Plan millimetres become centimetres here, Y up, with the audience at +Z.
Item {
    id: stage
    property bool showBeams: true
    readonly property rect extent: plan.revision >= 0 ? plan.extent() : Qt.rect(0, 0, 0, 0)

    function toScene(x, y, z) { return Qt.vector3d(x / 10, z / 10, -y / 10) }
    // Back to the view from the audience, framing the whole rig.
    function home() {
        orbit.position = Qt.vector3d((extent.x + extent.width / 2) / 10, 300, -(extent.y + extent.height / 2) / 10)
        orbit.eulerRotation = Qt.vector3d(-24, -20, 0)
        camera.position = Qt.vector3d(0, 0, Math.max(450, Math.max(extent.width, extent.height) / 10 * 1.9))
    }
    Component.onCompleted: home()

    View3D {
        id: view
        objectName: "view3d"
        anchors.fill: parent
        camera: camera

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: theme.light ? Qt.darker(theme.background, 1.08) : "#2b2d33"
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }

        Node {
            id: orbit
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
                baseColor: theme.light ? "#c9c9c9" : "#2a2a2e"
                roughness: 0.9
            }
        }
        Model {
            source: "#Cube"
            position: Qt.vector3d((stage.extent.x + stage.extent.width / 2) / 10, 0, 0)
            scale: Qt.vector3d((stage.extent.width + 4000) / 1000, 0.01, 0.02)
            materials: PrincipledMaterial { baseColor: theme.accent; lighting: PrincipledMaterial.NoLighting }
        }

        Repeater3D {
            model: plan.pipeCount
            delegate: Node {
                id: pipeNode
                required property int index
                readonly property var p: plan.pipeAt(index, plan.revision)
                visible: p.visible !== false
                position: stage.toScene(p.x, p.y, p.z)
                readonly property color tubeColor: p.selected ? theme.accent : (p.color || "") !== "" ? p.color : "#9a9a9a"
                Model {
                    visible: (pipeNode.p.chords || []).length === 0
                    source: "#Cylinder"
                    eulerRotation.y: pipeNode.p.angle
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
                        Model {
                            geometry: TrussGeometry {
                                truss: pipeNode.p.truss || ""
                                length: legNode.modelData.length
                                parts: legNode.modelData.parts
                                startPlate: legNode.modelData.startPlate
                            }
                            pickable: true
                            property string uuid: pipeNode.p.uuid
                            materials: trussMetal
                        }
                    }
                }
                // A corner's block at its node.
                Model {
                    visible: pipeNode.p.corner === true
                    source: "#Cube"
                    position: pipeNode.p.hub && pipeNode.p.hub.position ? pipeNode.p.hub.position : Qt.vector3d(0, 0, 0)
                    eulerRotation.y: pipeNode.p.angle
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
                readonly property var scene: backend.library.count >= 0 ? backend.library.scene3d(f.type) : ({})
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
                eulerRotation.y: f.rotation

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
                        onHasModelChanged: repaint()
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
                            source: part.modelData.model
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

    // A click without a drag selects what is under it; Shift or Ctrl adds.
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: (point, button) => {
            const hit = view.pick(point.position.x, point.position.y)
            const uuid = hit.objectHit && hit.objectHit.uuid !== undefined ? hit.objectHit.uuid : ""
            const additive = point.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
            if (uuid !== "") plan.select(uuid, additive)
            else if (!additive) plan.clearSelection()
        }
    }
}
