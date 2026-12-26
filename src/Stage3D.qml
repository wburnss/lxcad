import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material as Style
import QtQuick3D
import QtQuick3D.AssetUtils
import QtQuick3D.Helpers
import Lxplot

// The rig in 3D: the stage floor, the pipes, every fixture with its own
// models (or boxes where its file has none), and the beams straight down.
// Plan millimetres become centimetres here, Y up, with the audience at +Z.
Item {
    id: stage
    property bool showBeams: true
    // Which way up the shadow atlas reads (texture rows run down or up).
    property real shadowFlip: -0.5
    readonly property var simulator: backend.simulator
    // Clicks aim the selected fixtures, rather than pick and move.
    property bool aiming: false
    // A line drawing instead of a lit scene: washed-out faces with dark
    // outlines over the fixtures' own models.
    property bool sketch: false
    // How detailed the sketch is, 0.5 (outlines only) to 4 (every crease);
    // colors and lines stay the same. A page for the PDF takes it as shown.
    property real sketchStrength: 2
    // The sketch in greys only: faces by their lightness, lines in ink.
    property bool sketchMono: false
    // How much the sketch looks drawn by hand, 0 (straight lines) to 2: its
    // lines curved, unfinished, pressed unevenly.
    property real sketchHand: 0
    // How much the sketch's faces are hatched with pen strokes, 0 (flat) to 1.
    property real sketchHatch: 0
    // Text over the view: the theme's, or ink on the sketch's paper.
    readonly property color ink: sketch ? "#23262d" : theme.foreground
    // What only the screen shows (the selection, conflicts, the front's mark),
    // left out of a picture taken for the PDF.
    readonly property bool marking: !shooter.active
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
            clearColor: stage.sketch ? sketchEffect.paper : theme.light ? Qt.darker(theme.background, 1.08) : "#2b2d33"
            // The sketch draws its own lines from the depth: no need to smooth twice.
            antialiasingMode: stage.sketch ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
            effects: stage.sketch ? [sketchEffect] : goboLight.count > 0 ? [goboLight] : []
        }

        // Gobos cast on whatever their beams meet, from the depth (gobolight.frag);
        // the beams come from the simulator, a row of texels each.
        Effect {
            id: goboLight
            readonly property var images: stage.simulator.goboImages
            property real count: stage.simulator.active && stage.showBeams ? stage.simulator.gobos(stage.simulator.revision) : 0
            property real shadowFlip: stage.shadowFlip
            property TextureInput shadows: TextureInput {
                texture: Texture {
                    sourceItem: shadowAtlas
                    minFilter: Texture.Nearest
                    magFilter: Texture.Nearest
                    mipFilter: Texture.None
                    generateMipmaps: false
                }
            }
            property TextureInput beams: TextureInput {
                texture: Texture {
                    textureData: stage.simulator.goboData
                    minFilter: Texture.Nearest
                    magFilter: Texture.Nearest
                    mipFilter: Texture.None
                    generateMipmaps: false
                }
            }
            property TextureInput map0: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[0] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map1: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[1] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map2: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[2] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map3: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[3] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map4: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[4] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map5: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[5] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map6: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[6] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            property TextureInput map7: TextureInput {
                texture: Texture {
                    sourceItem: Image { source: goboLight.images[7] || ""; sourceSize: Qt.size(256, 256) }
                    tilingModeHorizontal: Texture.ClampToEdge
                    tilingModeVertical: Texture.ClampToEdge
                }
            }
            passes: Pass {
                shaders: Shader {
                    stage: Shader.Fragment
                    shader: "qrc:/gobolight.frag"
                }
            }
        }

        Effect {
            id: sketchEffect
            readonly property color paper: "#ffffff" // white: spares ink when printed
            readonly property color ink: "#23262d"
            // How much of their own color faces keep against the paper, and the
            // lines' ink: the same at any detail.
            readonly property real wash: 0.8 // for greys; colors keep all of theirs
            // Finer as the detail grows, so many lines don't clog: 1.6 px for
            // outlines only, 0.5 px with every crease.
            readonly property real lineWidth: (1.6 - 1.1 * (Math.max(0.5, Math.min(4, stage.sketchStrength)) - 0.5) / 3.5)
                                              * Math.max(1, Screen.devicePixelRatio)
            readonly property real inkAmount: 1
            readonly property real mono: stage.sketchMono ? 1 : 0
            // By hand: how far its lines stray (px) and over how long they curve.
            readonly property real hand: 1.2 * stage.sketchHand * (0.8 + 0.2 * stage.sketchHand) * Math.max(1, Screen.devicePixelRatio)
            readonly property real handAmount: stage.sketchHand
            readonly property real handWave: 220 * Math.max(1, Screen.devicePixelRatio)
            // The hatching, and how far apart its strokes are (px).
            readonly property real hatch: stage.sketchHatch
            readonly property real hatchGap: 3.5 * Math.max(1, Screen.devicePixelRatio)
            // The detail: how small a change of shade or slope is inked, from
            // outlines only (3) to the finest creases (0.3), evenly along the slider.
            readonly property real crease: 3 * Math.pow(0.3 / 3, (Math.max(0.5, Math.min(4, stage.sketchStrength)) - 0.5) / 3.5)
            passes: Pass {
                shaders: Shader {
                    stage: Shader.Fragment
                    shader: "qrc:/sketch.frag"
                }
            }
        }

        Node {
            id: orbit
            objectName: "orbit"
            // Turned by hand: no longer one of the viewpoints.
            onEulerRotationChanged: if (!stage.looking) stage.viewpoint = ""
            PerspectiveCamera {
                id: camera
                objectName: "camera3d"
                // The scene (layer 0) and the beams (layer 1).
                layers: ContentLayer.Layer0 | ContentLayer.Layer1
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
                baseColor: stage.sketch || (shooter.active && shooter.style === "sketch") ? "#9fa2a8" : theme.light ? "#c9c9c9" : "#2a2a2e"
                roughness: 0.9
            }
        }
        Model {
            source: "#Cube"
            position: Qt.vector3d((stage.extent.x + stage.extent.width / 2) / 10, 0, 0)
            scale: Qt.vector3d((stage.extent.width + 4000) / 1000, 0.01, 0.02)
            visible: stage.marking
            materials: PrincipledMaterial { baseColor: theme.accent; lighting: PrincipledMaterial.NoLighting }
        }

        // The venue's drawing under the plan, its lines on the floor.
        Model {
            visible: !floorLines.empty
            geometry: UnderlayGeometry {
                id: floorLines
                plan: backend.plan
                revision: backend.plan.revision
            }
            pickable: false
            materials: PrincipledMaterial {
                baseColor: stage.sketch || (shooter.active && shooter.style === "sketch") ? "#55585e" : theme.light ? "#7a7a80" : "#8a8a92"
                lighting: PrincipledMaterial.NoLighting
            }
        }

        // Boxes (risers, set pieces) and drapes, as the plan draws them.
        Repeater3D {
            model: plan.boxes(plan.revision)
            delegate: Model {
                id: boxModel
                required property var modelData
                readonly property bool drape: modelData.kind === "drape"
                // Of an outline of its own (made from a drawing): a prism.
                readonly property bool prism: !drape && (modelData.points || []).length >= 3
                // A wall's piece, seamless with the pieces in line with it (a door's sides and lintel).
                readonly property bool wall: modelData.wall === true
                // A drape is cloth in folds; a box, a block.
                source: drape || prism || wall ? "" : "#Cube"
                geometry: drape ? drapeCloth : prism ? prismBlock : wall ? wallPiece : null
                DetailGeometry {
                    id: wallPiece
                    plan: boxModel.wall ? backend.plan : null
                    uuid: boxModel.modelData.uuid
                    part: "wall"
                    revision: backend.plan ? backend.plan.revision : 0
                }
                DrapeGeometry {
                    id: drapeCloth
                    width: Math.max(10, boxModel.modelData.width)
                    height: Math.max(10, boxModel.modelData.height)
                }
                // In a sketch, a line down the hollow of each fold, on the side the camera sees.
                Model {
                    id: hollowLines
                    visible: boxModel.drape && (stage.sketch || (shooter.active && shooter.style === "sketch"))
                    readonly property real turn: boxModel.eulerRotation.y * Math.PI / 180
                    readonly property vector3d toCamera: camera.scenePosition.minus(boxModel.scenePosition)
                    geometry: DrapeGeometry {
                        width: Math.max(10, boxModel.modelData.width)
                        height: Math.max(10, boxModel.modelData.height)
                        hollows: hollowLines.visible ? (hollowLines.toCamera.x * Math.sin(hollowLines.turn) + hollowLines.toCamera.z * Math.cos(hollowLines.turn) >= 0 ? 1 : -1) : 0
                    }
                    pickable: false
                    materials: PrincipledMaterial {
                        // Lighter than the outlines' ink: a fold, not an edge.
                        baseColor: "#1a1b1f"
                        lighting: PrincipledMaterial.NoLighting
                        lineWidth: Math.max(1, Screen.devicePixelRatio)
                    }
                }
                PrismGeometry {
                    id: prismBlock
                    points: boxModel.prism ? boxModel.modelData.points : []
                    height: Math.max(10, boxModel.modelData.height)
                }
                position: wall ? Qt.vector3d(0, 0, 0) : stage.toScene(modelData.x, modelData.y, modelData.z)
                eulerRotation.y: wall ? 0 : modelData.rotation
                scale: drape || prism || wall ? Qt.vector3d(1, 1, 1)
                             : Qt.vector3d(Math.max(10, modelData.width) / 1000, Math.max(10, modelData.height) / 1000,
                                           Math.max(10, modelData.depth) / 1000)
                pickable: true
                property string uuid: modelData.uuid
                materials: PrincipledMaterial {
                    // Black cloth and grey decks, unless given a color, their own or their layer's.
                    baseColor: boxModel.modelData.selected && stage.marking ? theme.accent
                             : (boxModel.modelData.color || "") !== "" ? boxModel.modelData.color
                             // In a sketch, cloth a dark grey, not black: on black the folds' light and
                             // shadow are washed into one flat tone, and the cloth loses its relief.
                             : boxModel.drape ? (stage.sketch || (shooter.active && shooter.style === "sketch") ? "#2a2c31" : "#18181c")
                             : "#5a5a60"
                    roughness: boxModel.drape ? 1 : 0.7
                    cullMode: boxModel.drape ? Material.NoCulling : Material.BackFaceCulling
                }
            }
        }

        // Line arrays, subs and crash barriers as they look: black cabinets, their
        // grilles and rigging; galvanised barrier sections, their panels and feet.
        Repeater3D {
            model: plan.detailed(plan.revision)
            delegate: Node {
                id: detailed
                required property var modelData
                readonly property bool lit: modelData.selected && stage.marking
                readonly property bool steel: modelData.kind === "barrier"
                readonly property bool prop: modelData.kind === "prop"
                readonly property bool sketched: stage.sketch || (shooter.active && shooter.style === "sketch")
                Repeater3D {
                    // A prop's parts: clothes or wood, skin, black, an instrument, metal (light greys in a sketch).
                    // An imported one's looks keep their colour there, a picture its average.
                    model: detailed.prop ? detailed.modelData.parts.map(p => detailed.sketched
                                               ? { part: p.part, color: p.average !== undefined ? p.average : p.part === "dark" ? "#7d8087" : "#b4b7bd",
                                                   roughness: 0.9, metalness: 0 } : p)
                         : detailed.steel ? [
                        { part: "body", color: "#8d9399", roughness: 0.4, metalness: 0.75 },
                        { part: "grille", color: "#6f757c", roughness: 0.6, metalness: 0.6 },
                        { part: "metal", color: "#a7adb3", roughness: 0.6, metalness: 0.5 }
                    ] : [
                        // Black; light in a sketch, against the drapes' dark: told apart.
                        { part: "body", color: detailed.sketched ? "#a4a7ad" : "#1d1d20", roughness: 0.75, metalness: 0 },
                        { part: "grille", color: detailed.sketched ? "#83868c" : "#43464c", roughness: 0.7, metalness: 0.4 },
                        { part: "driver", color: detailed.sketched ? "#5d6066" : "#0e0e10", roughness: 0.95, metalness: 0 },
                        { part: "plate", color: "#83868c", roughness: 0.8, metalness: 0 },
                        { part: "metal", color: "#4a4c52", roughness: 0.45, metalness: 0.8 }
                    ]
                    delegate: Model {
                        required property var modelData
                        geometry: DetailGeometry {
                            plan: backend.plan
                            uuid: detailed.modelData.uuid
                            part: modelData.part
                            revision: backend.plan.revision
                        }
                        pickable: true
                        // A sketch would ink every slat of a grille: there it is one plate, what is behind it unseen.
                        visible: detailed.steel || detailed.prop || (detailed.sketched ? modelData.part !== "grille" && modelData.part !== "driver"
                                                                      : modelData.part !== "plate")
                        property string uuid: detailed.modelData.uuid
                        // An imported model's picture on its look (wood, metal…), as its file has it.
                        readonly property bool pictured: modelData.pictured === true && !detailed.lit
                        property Texture picture: Texture {
                            textureData: PropLook { model: pictured ? modelData.model : ""; look: pictured ? modelData.look : -1 }
                            generateMipmaps: true
                            mipFilter: Texture.Linear
                        }
                        materials: PrincipledMaterial {
                            baseColorMap: pictured ? picture : null
                            baseColor: detailed.lit ? theme.accent
                                     : !detailed.prop && (detailed.modelData.color || "") !== "" && modelData.part === "body" ? detailed.modelData.color
                                     : modelData.color
                            roughness: modelData.roughness
                            metalness: detailed.lit ? 0 : modelData.metalness
                        }
                    }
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
                readonly property color tubeColor: p.selected && stage.marking ? theme.accent : (p.color || "") !== "" ? p.color : "#9a9a9a"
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
                        baseColor: pipeNode.p.selected && stage.marking ? theme.accent : (pipeNode.p.color || "") !== "" ? pipeNode.p.color : "#2a2a2e"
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
                // How the simulator has it now, or null when it is off.
                readonly property var pose: stage.simulator.active ? stage.simulator.pose(f.uuid, stage.simulator.revision) : null
                readonly property bool colored: (f.color || "") !== ""
                readonly property bool selected: f.selected && stage.marking
                readonly property color body: selected ? theme.accent : f.conflict && stage.marking ? win.danger : colored ? f.color : "#3a3a3f"
                // Its models take the color on their own surfaces when it is selected, in
                // conflict or given a color; otherwise they keep the file's materials.
                readonly property bool painted: selected || (f.conflict && stage.marking) || colored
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

                // Each joint's parts and beams, turned as the simulator says
                // (the body, a yoke on pan, a head on tilt).
                Repeater3D {
                    model: fixtureNode.scene.groups || []
                    delegate: Node {
                        id: joint
                        required property var modelData
                        required property int index
                        // As the simulator turns it; else the body a hand tilts on its yoke.
                        readonly property var turn: fixtureNode.pose && fixtureNode.pose.joints ? fixtureNode.pose.joints[index]
                                                  : index === fixtureNode.f.bodyJoint ? fixtureNode.f.bodyTurn : null
                        position: turn ? turn.position : Qt.vector3d(0, 0, 0)
                        rotation: turn ? turn.rotation : Qt.quaternion(1, 0, 0, 0)

                    Repeater3D {
                        model: joint.modelData.parts || []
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
                                source: part.modelData.model
                                // glTF is in metres; a model drawn in millimetres says so.
                                readonly property real units: 100 * (part.modelData.modelScale || 1)
                                scale: Qt.vector3d(units, units, units)
                            }
                        }
                    }

                    Repeater3D {
                        model: stage.showBeams ? (joint.modelData.beams || []) : []
                        delegate: Node {
                            id: beam
                            required property var modelData
                            position: modelData.position
                            rotation: modelData.rotation
                            // Simulated: as the programmer lights it, else as drawn.
                            readonly property var live: fixtureNode.pose && fixtureNode.pose.beams ? fixtureNode.pose.beams[modelData.index] : null
                            visible: !live || live.on
                            // To the floor, from the fixture's own height.
                            readonly property real length: live ? live.length : Math.max(50, fixtureNode.f.z / 10 + modelData.position.y)
                            readonly property real spread: Math.tan(Math.min(80, live ? live.angle : modelData.angle) / 2 * Math.PI / 180) * length + modelData.radius
                            // Its width where its axis lands, for how bright it is: the far
                            // edge of a beam at a slant doesn't thin the rest of it.
                            readonly property real landing: Math.tan(Math.min(80, live ? live.angle : modelData.angle) / 2 * Math.PI / 180)
                                                            * (live && live.throw ? live.throw : length) + modelData.radius
                            Model {
                                id: cone
                                source: "#Cone"
                                // Out of the shadow cameras' sight (they see layer 0 only).
                                layers: ContentLayer.Layer1
                                // The cone's base sits at its origin and its tip 100 above:
                                // lowered by its length, the tip is at the lens and the
                                // base on the floor.
                                position.y: -beam.length
                                scale: Qt.vector3d(beam.spread / 50, beam.length / 100, beam.spread / 50)
                                pickable: false
                                castsShadows: false
                                receivesShadows: false
                                // Through a gobo, its pattern is projected along the beam.
                                readonly property string gobo: beam.live && beam.live.gobo ? beam.live.gobo : ""
                                materials: gobo !== "" ? [goboMaterial] : [plainMaterial]
                                CustomMaterial {
                                    id: goboMaterial
                                    shadingMode: CustomMaterial.Unshaded
                                    vertexShader: "qrc:/gobobeam.vert"
                                    fragmentShader: "qrc:/gobobeam.frag"
                                    // Both faces: the shader keeps those the ray starts from.
                                    cullMode: Material.NoCulling
                                    depthDrawMode: Material.NeverDepthDraw
                                    // Screen, as the plain beam.
                                    sourceBlend: CustomMaterial.One
                                    destinationBlend: CustomMaterial.OneMinusSrcColor
                                    // Its row in the simulator's gobo beams, for its shadows (-1: none).
                                    property real row: cone.gobo !== "" ? stage.simulator.goboRow(fixtureNode.f.uuid, beam.modelData.index, stage.simulator.revision) : -1
                                    property real shadowFlip: stage.shadowFlip
                                    property TextureInput beams: TextureInput {
                                        texture: Texture {
                                            textureData: stage.simulator.goboData
                                            minFilter: Texture.Nearest
                                            magFilter: Texture.Nearest
                                            mipFilter: Texture.None
                                            generateMipmaps: false
                                        }
                                    }
                                    property TextureInput shadows: TextureInput {
                                        texture: Texture {
                                            sourceItem: shadowAtlas
                                            minFilter: Texture.Nearest
                                            magFilter: Texture.Nearest
                                            mipFilter: Texture.None
                                            generateMipmaps: false
                                        }
                                    }
                                    property color tint: beam.live ? beam.live.color : "white"
                                    property real strength: beam.live
                                        ? Math.min(3, (0.5 + 1.6 * beam.live.intensity) * (beam.live.punch || 1) / (1 + beam.landing / 600))
                                          / Math.sqrt(Math.max(1, (fixtureNode.scene.beams || []).length))
                                        : 0
                                    property TextureInput gobo: TextureInput {
                                        texture: Texture {
                                            sourceItem: Image {
                                                source: cone.gobo
                                                sourceSize: Qt.size(256, 256)
                                            }
                                            tilingModeHorizontal: Texture.ClampToEdge
                                            tilingModeVertical: Texture.ClampToEdge
                                        }
                                    }
                                }
                                PrincipledMaterial {
                                    id: plainMaterial
                                    lighting: PrincipledMaterial.NoLighting
                                    baseColor: beam.live ? beam.live.color
                                             : fixtureNode.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 1)
                                             : fixtureNode.colored ? fixtureNode.f.color : "#fff6d8"
                                    // Many-celled fixtures overlap their beams; together they stay as bright as one.
                                    // Simulated, a wide beam spreads its light thinner, a strong lamp less so.
                                opacity: (beam.live ? (0.06 + 0.16 * beam.live.intensity) * (beam.live.punch || 1) / (1 + beam.landing / 300)
                                              : fixtureNode.colored || fixtureNode.selected ? 0.15 : 0.09)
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
        }

        // Where the simulated beams meet the floor: soft pools of their light.
        Repeater3D {
            model: stage.simulator.active && stage.showBeams ? stage.simulator.spots(stage.simulator.revision) : []
            delegate: Model {
                required property var modelData
                // A gobo's pool is cast by the gobo effect, on the floor as on anything else.
                visible: !modelData.gobo || stage.sketch
                source: "#Rectangle"
                position: modelData.position
                rotation: modelData.rotation
                // Meters: the rectangle is a meter across in this centimeter scene.
                scale: Qt.vector3d(modelData.scale.x, modelData.scale.y, 1)
                pickable: false
                castsShadows: false
                receivesShadows: false
                materials: PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    baseColor: modelData.color
                    // The gobo it projects, or a plain soft pool. Through an
                    // Image: a Texture's own source can't read image providers.
                    baseColorMap: Texture {
                        sourceItem: Image {
                            source: modelData.gobo || "qrc:/spot.png"
                            sourceSize: Qt.size(256, 256)
                        }
                    }
                    opacity: modelData.intensity
                    alphaMode: PrincipledMaterial.Blend
                    blendMode: PrincipledMaterial.Screen
                    cullMode: Material.NoCulling
                    depthDrawMode: Material.NeverDepthDraw
                }
            }
        }
    }

    // What each gobo beam's lens sees, for its shadows: a camera at the lens
    // per beam (Simulator::shadowCameras), its distances packed in a tile of
    // a 4 × 4 atlas (shadowdepth.frag). Never shown: it is only a texture,
    // drawn in a clipped empty box. Captured once when the beams or the scene
    // change (a few times a second at most), not at every frame: the lenses
    // don't move as the camera turns. The beams are left out of what they see
    // (layer 1), which also keeps them from reading the atlas being drawn.
    Item {
        width: 0
        height: 0
        clip: true
        Item {
            id: shadowViews
            width: 4 * shadowAtlas.tile
            height: 4 * shadowAtlas.tile
            visible: shadowAtlas.capturing
            Repeater {
                model: shadowAtlas.capturing ? shadowAtlas.cameras : []
                View3D {
                    required property var modelData
                    x: modelData.tile % 4 * shadowAtlas.tile
                    y: Math.floor(modelData.tile / 4) * shadowAtlas.tile
                    width: shadowAtlas.tile
                    height: shadowAtlas.tile
                    renderMode: View3D.Offscreen
                    importScene: view.scene
                    camera: PerspectiveCamera {
                        position: modelData.position
                        rotation: modelData.rotation
                        fieldOfView: modelData.fov
                        clipNear: 5
                        clipFar: 50000
                        layers: ContentLayer.Layer0
                    }
                    environment: SceneEnvironment {
                        backgroundMode: SceneEnvironment.Color
                        clearColor: "white"
                        antialiasingMode: SceneEnvironment.NoAA
                        // The packed distances as they are: no tone mapping, no gamma.
                        tonemapMode: SceneEnvironment.TonemapModeNone
                        effects: [depthPacker]
                    }
                    Effect {
                        id: depthPacker
                        passes: Pass {
                            shaders: Shader {
                                stage: Shader.Fragment
                                shader: "qrc:/shadowdepth.frag"
                            }
                        }
                    }
                }
            }
        }
        ShaderEffectSource {
            id: shadowAtlas
            objectName: "shadowAtlas"
            readonly property int tile: 512 // the shaders count on it
            // How many beams get shadows at most (a measure for tests).
            property int most: 16
            readonly property var cameras: stage.simulator.active && stage.showBeams && !stage.sketch
                                            ? stage.simulator.shadowCameras(stage.simulator.revision).slice(0, most) : []
            property bool capturing: false
            width: shadowViews.width
            height: shadowViews.height
            sourceItem: shadowViews
            hideSource: true
            live: false
            smooth: false
            textureSize: Qt.size(width, height)
            // A capture: the views shown, a moment for them to draw, the atlas
            // taken from them, then they go.
            onCamerasChanged: if (cameras.length > 0 && !wait.running && !capturing) wait.start()
            Timer {
                id: wait
                interval: 150
                onTriggered: { shadowAtlas.capturing = true; draw.start() }
            }
            Timer {
                id: draw
                interval: 100
                onTriggered: { shadowAtlas.scheduleUpdate(); taken.start() }
            }
            Timer {
                id: taken
                interval: 100
                onTriggered: shadowAtlas.capturing = false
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
        property bool aimingDrag: false
        // Aiming: where the ray meets what it hits, else the floor.
        function aim(x, y) {
            const hit = stage.pickAt(x, y)
            let p = hit.objectHit ? hit.scenePosition : null
            if (p === null) {
                const a = view.mapTo3DScene(Qt.vector3d(x, y, 0))
                const b = view.mapTo3DScene(Qt.vector3d(x, y, 1000))
                const dir = b.minus(a)
                if (dir.y >= -1e-6) return
                p = a.plus(dir.times(-a.y / dir.y))
            }
            stage.simulator.aimAt(p)
        }
        onPressed: (mouse) => {
            win.leaveFields() // the arrows and keys go to the plan again, not a field
            if (stage.aiming) {
                aimingDrag = true
                aim(mouse.x, mouse.y)
                return
            }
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
            if (aimingDrag) { aim(mouse.x, mouse.y); return }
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
            aimingDrag = false
            if (uuid === "") return
            if (moved) plan.endMove()
            else plan.select(uuid, (mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0)
            uuid = ""
            moved = false
        }
        onCanceled: { if (moved) plan.endMove(); uuid = ""; moved = false; aimingDrag = false }
        cursorShape: stage.aiming ? Qt.CrossCursor : uuid !== "" && moved ? Qt.ClosedHandCursor : Qt.ArrowCursor
        // The wheel or the trackpad zooms toward what is under the pointer, not the view's middle.
        onWheel: (wheel) => stage.zoomAt(wheel.x, wheel.y, wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.pixelDelta.y * 4)
    }
    // Nearer (`delta` > 0) or farther, about the point under (x, y): what hits
    // there, else the floor, else the view's middle. The camera and the point
    // it turns about are both drawn toward it, so it stays under the pointer.
    function zoomAt(x, y, delta) {
        if (delta === 0) return
        const hit = pickAt(x, y)
        let p = hit.objectHit ? hit.scenePosition : null
        if (p === null) {
            const a = view.mapTo3DScene(Qt.vector3d(x, y, 0))
            const b = view.mapTo3DScene(Qt.vector3d(x, y, 1000))
            const dir = b.minus(a)
            if (dir.y < -1e-6) p = a.plus(dir.times(-a.y / dir.y))
        }
        const z = camera.position.z
        const next = Math.max(20, Math.min(40000, z * Math.pow(0.998, delta)))
        const f = next / z
        if (p !== null) orbit.position = p.plus(orbit.position.minus(p).times(f))
        camera.position = Qt.vector3d(camera.position.x, camera.position.y, next)
    }

    // A page for the PDF: the scene seen from this camera at print size, off
    // the window, lit or sketched, then handed to the plan.
    // A3 and A4 alike are √2 across one down: 3508 by 2480 is A4 at 300 dpi.
    readonly property size shotSize: Qt.size(3508, 2480)
    function shoot(style, strength) {
        shooter.style = style
        shooter.strength = strength
        // Wholly left of the window, wherever this pane is in it: drawn, never seen.
        shooter.x = -stage.mapToItem(null, 0, 0).x - shooter.width - 100
        shooter.active = true
    }
    Loader {
        id: shooter
        objectName: "shooter"
        property string style: "normal"
        property real strength: 2
        active: false
        // Out of sight: still drawn, at its own size (set off the window in shoot()).
        x: -width - 100
        y: 0
        // In the window's points: its pixels are the page's.
        // At least the page's pixels, whatever the screen's scale; the plan
        // brings a bigger picture down to them.
        width: stage.shotSize.width
        height: stage.shotSize.height
        sourceComponent: View3D {
            importScene: view.scene
            camera: shotCamera
            // The view's camera (`camera` alone here is this view's own).
            PerspectiveCamera {
                id: shotCamera
                layers: ContentLayer.Layer0 | ContentLayer.Layer1
                position: view.camera.scenePosition
                rotation: view.camera.sceneRotation
                fieldOfView: view.camera.fieldOfView
                clipNear: view.camera.clipNear
                clipFar: view.camera.clipFar
            }
            environment: SceneEnvironment {
                backgroundMode: SceneEnvironment.Color
                clearColor: shooter.style === "sketch" ? sketchEffect.paper : view.environment.clearColor
                antialiasingMode: shooter.style === "sketch" ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
                antialiasingQuality: SceneEnvironment.High
                effects: shooter.style === "sketch" ? [shotSketch] : []
            }
            Effect {
                id: shotSketch
                readonly property color paper: sketchEffect.paper
                readonly property color ink: sketchEffect.ink
                // As on the screen: its lines as thick for the picture's height.
                readonly property real wash: sketchEffect.wash
                readonly property real crease: sketchEffect.crease
                readonly property real inkAmount: sketchEffect.inkAmount
                readonly property real mono: sketchEffect.mono
                readonly property real hand: sketchEffect.hand * stage.shotSize.height / Math.max(1, view.height)
                readonly property real handWave: sketchEffect.handWave * stage.shotSize.height / Math.max(1, view.height)
                readonly property real handAmount: sketchEffect.handAmount
                readonly property real hatch: sketchEffect.hatch
                readonly property real hatchGap: sketchEffect.hatchGap * stage.shotSize.height / Math.max(1, view.height)
                readonly property real lineWidth: sketchEffect.lineWidth * stage.shotSize.height / Math.max(1, view.height)
                passes: Pass {
                    shaders: Shader {
                        stage: Shader.Fragment
                        shader: "qrc:/sketch.frag"
                    }
                }
            }
        }
        // A few frames for it to be drawn, then taken.
        onLoaded: shotTimer.start()
    }
    Timer {
        id: shotTimer
        interval: 600
        onTriggered: {
            const style = shooter.style, strength = shooter.strength
            const at = camera.scenePosition, f = camera.forward
            const taken = shooter.item.grabToImage(result => {
                plan.addShot(result.image, style, strength,
                             Qt.vector3d(at.x * 10, -at.z * 10, at.y * 10), Qt.vector3d(f.x, -f.z, f.y))
                shooter.active = false
                backend.say(qsTr("The PDF has a 3D page more, from this view"))
            })
            if (!taken) shooter.active = false
        }
    }

    // A click without a drag selects what is under it; Shift or Ctrl adds.
    TapHandler {
        id: pickTap
        acceptedButtons: Qt.LeftButton
        onTapped: (point, button) => {
            if (stage.aiming) return
            const hit = stage.pickAt(point.position.x, point.position.y)
            const uuid = hit.objectHit && hit.objectHit.uuid !== undefined ? hit.objectHit.uuid : ""
            // Fixtures are the grab's above, which selects them itself.
            if (uuid !== "" && plan.isFixture(uuid)) return
            // The handler's own point carries the modifiers; the tapped one does not.
            const additive = (pickTap.point.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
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
                Style.Material.foreground: stage.viewpoint === modelData.where ? theme.accentForeground : stage.ink
                onClicked: stage.look(modelData.where)
            }
        }
        // This view, as a page of the PDF: lit as it is, or in the sketch look.
        Button {
            id: addShot
            objectName: "shotAdd"
            text: shooter.active ? qsTr("Taking it…") : qsTr("Add to the PDF")
            enabled: !shooter.active
            flat: true
            focusPolicy: Qt.NoFocus
            font.pixelSize: 12
            implicitHeight: 32
            topInset: 0
            bottomInset: 0
            Style.Material.roundedScale: theme.radius
            Style.Material.foreground: stage.ink
            ToolTip.visible: hovered
            ToolTip.text: stage.sketch ? qsTr("A page of the PDF from this view, in this sketch")
                                       : qsTr("A page of the PDF from this view, as it is (K for a sketch)")
            ToolTip.delay: 600
            onClicked: stage.shoot(stage.sketch ? "sketch" : "normal", stage.sketchStrength)
        }
    }
}
