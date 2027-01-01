import QtQuick
import QtQuick3D
import QtQuick3D.AssetUtils
import QtQuick3D.Helpers

// The 3D scene of the app: the native building or one model from an FBX file, lit, with a camera that orbits a
// target or flies.
// "scene" is the C++ ModelView that hosts it, "Theme" holds every color and number.
Item {
    id: root
    focus: true

    property real yaw: 45
    property real pitch: 25
    property real distance: 10
    property vector3d target: Qt.vector3d(0, 0, 0)
    property bool userMoved: false
    property bool flying: false
    property bool flown: false
    property real flyScale: 1
    property var heldKeys: ({})

    // The vertical field of view: the host's own while it sets the camera, else the orbit's.
    readonly property real orbitFieldOfView: 40
    readonly property real fieldOfView: root.cameraActive ? scene.cameraFov : root.orbitFieldOfView
    // True while the host has put the camera at an exact place (a close-up or an inside view).
    property bool cameraActive: false
    readonly property real fitMargin: 1.06
    readonly property real minPitch: 2
    readonly property real maxPitch: 89.9
    readonly property real orbitSpeed: 0.4
    readonly property real zoomStep: 0.88
    readonly property real fbxUnit: 0.01
    readonly property real lookSpeed: 0.25
    readonly property real flyPitchLimit: 89.9
    readonly property real flySpeedPerSize: 0.4
    readonly property real flyFastFactor: 3
    readonly property real flyWheelStep: 1.25
    readonly property real minFlyScale: 0.05
    readonly property real maxFlyScale: 20
    readonly property real maxFrameTime: 0.1
    readonly property real flyNear: 0.05

    // The length of the diagonal of the building's box, which sets the fly speed.
    readonly property real buildingSize: {
        var lo = scene.boundsMin
        var hi = scene.boundsMax
        var dx = hi.x - lo.x, dy = hi.y - lo.y, dz = hi.z - lo.z
        return Math.max(1, Math.sqrt(dx * dx + dy * dy + dz * dz))
    }
    // How far the camera is from the far side of the building, so the far clip plane never cuts it.
    property real farReach: 0

    // Shadow bias in metres: about one shadow map texel, so it stops acne but is far smaller than a wall's thickness.
    readonly property real shadowBias: Math.max(0.03, Math.min(0.12, root.buildingSize * 0.004))
    // How far the edge of a sun shadow is blurred, in metres.
    readonly property real shadowSoftRadius: 0.03

    readonly property bool topOrtho: scene.orthoScale > 0

    // Puts the camera on its orbit around the target. The flat top view of the plan overlay has its own camera.
    function updateCamera() {
        if (root.topOrtho) {
            var lo = scene.boundsMin
            var hi = scene.boundsMax
            orthoCamera.position = Qt.vector3d((lo.x + hi.x) / 2, hi.y + 20, (lo.z + hi.z) / 2)
            return
        }
        var p = root.pitch * Math.PI / 180
        var y = root.yaw * Math.PI / 180
        var cp = Math.cos(p)
        camera.position = Qt.vector3d(root.target.x + root.distance * cp * Math.sin(y),
                                      root.target.y + root.distance * Math.sin(p),
                                      root.target.z + root.distance * cp * Math.cos(y))
        camera.lookAt(root.target)
        var lo = scene.boundsMin
        var hi = scene.boundsMax
        var c = camera.position
        var fx = Math.max(Math.abs(c.x - lo.x), Math.abs(c.x - hi.x))
        var fy = Math.max(Math.abs(c.y - lo.y), Math.abs(c.y - hi.y))
        var fz = Math.max(Math.abs(c.z - lo.z), Math.abs(c.z - hi.z))
        root.farReach = Math.sqrt(fx * fx + fy * fy + fz * fz)
        scene.reportOrbit(root.yaw, root.pitch, root.distance, root.target, root.userMoved, root.flown)
    }

    // Takes the orbit of another view that moves together with this one.
    function takeOrbit(yaw, pitch, distance, target, moved, flown) {
        root.cameraActive = false
        root.yaw = yaw
        root.pitch = pitch
        root.distance = distance
        root.target = target
        root.userMoved = moved
        root.flown = flown
        updateCamera()
    }

    // The direction the camera looks in, from the yaw and pitch.
    function forward() {
        var p = root.pitch * Math.PI / 180
        var y = root.yaw * Math.PI / 180
        var cp = Math.cos(p)
        return Qt.vector3d(-cp * Math.sin(y), -Math.sin(p), -cp * Math.cos(y))
    }

    // Turns the camera where it stands: the orbit target becomes the point the same distance in front of it.
    function look(dx, dy) {
        var eye = camera.position
        root.yaw -= dx * root.lookSpeed
        root.pitch = Math.max(-root.flyPitchLimit, Math.min(root.flyPitchLimit, root.pitch + dy * root.lookSpeed))
        var f = forward()
        root.target = Qt.vector3d(eye.x + f.x * root.distance, eye.y + f.y * root.distance, eye.z + f.z * root.distance)
        root.flown = true
        updateCamera()
    }

    // True while this key is held down.
    function held(key) {
        return root.heldKeys[key] === true
    }

    // Moves the camera for one frame by the held keys: along the view, to the side, and straight up or down.
    function flyStep(seconds) {
        var ahead = (held(Qt.Key_W) ? 1 : 0) - (held(Qt.Key_S) ? 1 : 0)
        var side = (held(Qt.Key_D) ? 1 : 0) - (held(Qt.Key_A) ? 1 : 0)
        var rise = (held(Qt.Key_E) ? 1 : 0) - (held(Qt.Key_Q) ? 1 : 0)
        if (ahead === 0 && side === 0 && rise === 0)
            return
        var step = root.buildingSize * root.flySpeedPerSize * root.flyScale * Math.min(seconds, root.maxFrameTime)
        if (held(Qt.Key_Shift))
            step *= root.flyFastFactor
        var f = forward()
        var y = root.yaw * Math.PI / 180
        var r = Qt.vector3d(Math.cos(y), 0, -Math.sin(y))
        root.target = Qt.vector3d(root.target.x + (f.x * ahead + r.x * side) * step,
                                  root.target.y + (f.y * ahead + rise) * step,
                                  root.target.z + (f.z * ahead + r.z * side) * step)
        root.userMoved = true
        root.flown = true
        updateCamera()
    }

    // Ends a flight: the camera stays where it is and the held keys are forgotten.
    function stopFlying() {
        root.flying = false
        root.heldKeys = ({})
    }

    // The keys a flight uses.
    function isFlyKey(key) {
        return key === Qt.Key_W || key === Qt.Key_A || key === Qt.Key_S || key === Qt.Key_D ||
               key === Qt.Key_Q || key === Qt.Key_E || key === Qt.Key_Shift
    }

    // Frames the whole building again from the present side, back on an orbit above it.
    function frameAll() {
        root.cameraActive = false
        root.pitch = Math.max(root.minPitch, Math.min(root.maxPitch, root.pitch))
        fit()
    }

    // Frames the whole bounding box for the current angle, as tightly as the window allows.
    function fit() {
        if (root.width <= 0 || root.height <= 0)
            return
        if (root.cameraActive && !root.userMoved) {
            applyCamera()
            return
        }
        if (root.topOrtho) {
            updateCamera()
            return
        }
        var lo = scene.boundsMin
        var hi = scene.boundsMax
        var centre = Qt.vector3d((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2)
        var p = root.pitch * Math.PI / 180
        var y = root.yaw * Math.PI / 180
        var cp = Math.cos(p), sp = Math.sin(p), cy = Math.cos(y), sy = Math.sin(y)
        var fwd = Qt.vector3d(-cp * sy, -sp, -cp * cy)
        var right = Qt.vector3d(cy, 0, -sy)
        var up = Qt.vector3d(-sy * sp, cp, -cy * sp)
        var tanV = Math.tan(root.fieldOfView * Math.PI / 360)
        var tanH = tanV * root.width / root.height
        var need = 0.1
        for (var i = 0; i < 8; ++i) {
            var r = Qt.vector3d((i & 1 ? hi.x : lo.x) - centre.x,
                                (i & 2 ? hi.y : lo.y) - centre.y,
                                (i & 4 ? hi.z : lo.z) - centre.z)
            var along = r.x * fwd.x + r.y * fwd.y + r.z * fwd.z
            var across = Math.abs(r.x * right.x + r.y * right.y + r.z * right.z)
            var rise = Math.abs(r.x * up.x + r.y * up.y + r.z * up.z)
            need = Math.max(need, across / tanH - along, rise / tanV - along)
        }
        root.target = centre
        root.distance = need * root.fitMargin
        root.userMoved = false
        root.flown = false
        updateCamera()
    }

    // Sets the angle of a named view, or the free angle the host gave, then frames the model.
    function applyPreset() {
        root.cameraActive = false
        if (scene.customAngle) {
            root.yaw = scene.angleYaw
            root.pitch = Math.max(root.minPitch, Math.min(root.maxPitch, scene.anglePitch))
        } else {
            root.yaw = scene.preset === 1 ? 0 : 45
            root.pitch = scene.preset === 1 ? root.maxPitch : 25
        }
        fit()
    }

    // Puts the camera where the host says. The orbit values are worked out from it, so a drag goes on from
    // here and the position is the same as the one the host gave.
    function applyCamera() {
        var pos = scene.cameraPosition
        var tgt = scene.cameraTarget
        var v = Qt.vector3d(pos.x - tgt.x, pos.y - tgt.y, pos.z - tgt.z)
        var d = Math.sqrt(v.x * v.x + v.y * v.y + v.z * v.z)
        if (d < 0.001)
            return
        root.cameraActive = true
        root.target = tgt
        root.distance = d
        root.pitch = Math.asin(Math.max(-1, Math.min(1, v.y / d))) * 180 / Math.PI
        root.yaw = Math.atan2(v.x, v.z) * 180 / Math.PI
        root.userMoved = false
        root.flown = true
        updateCamera()
    }

    // The node name without the pivot suffix the FBX reader may add.
    function plainName(node) {
        return ("" + node.objectName).replace(/_\$AssimpFbx\$_.*$/, "")
    }

    // Counts the nodes below this one whose name is in the list. A match is not searched further.
    function countNamed(node, names) {
        if (names.indexOf(plainName(node)) >= 0)
            return 1
        var n = 0
        for (var i = 0; i < node.children.length; i++)
            n += countNamed(node.children[i], names)
        return n
    }

    // Shows a node with the children of every matching node and hides the nodes with no match inside. Returns
    // true when this node stays.
    function markNamed(node, names) {
        var keep = names.indexOf(plainName(node)) >= 0
        if (!keep) {
            for (var i = 0; i < node.children.length; i++) {
                if (markNamed(node.children[i], names))
                    keep = true
            }
        }
        node.visible = keep
        return keep
    }

    // Shows everything below this node again.
    function showAll(node) {
        for (var i = 0; i < node.children.length; i++) {
            node.children[i].visible = true
            showAll(node.children[i])
        }
    }

    // Applies the host's showOnly names to every loaded part and tells the host how many nodes matched. When
    // none match nothing is hidden, so a picture is never empty because the names did not arrive.
    function applyShowOnly() {
        var names = scene.showOnly
        var matched = 0
        var count = partLoaders.count
        for (var i = 0; i < count; i++) {
            var loader = partLoaders.objectAt(i)
            if (loader && loader.status === RuntimeLoader.Success) {
                showAll(loader)
                if (names.length > 0)
                    matched += countNamed(loader, names)
            }
        }
        if (names.length > 0 && matched > 0) {
            for (var j = 0; j < count; j++) {
                var part = partLoaders.objectAt(j)
                if (!part || part.status !== RuntimeLoader.Success)
                    continue
                for (var k = 0; k < part.children.length; k++)
                    markNamed(part.children[k], names)
            }
        }
        scene.reportShowOnly(names.length > 0 ? matched : -1)
    }

    property var madeObjects: []
    property var textureCache: ({})
    property var materialCache: ({})
    property var partList: []
    property bool applied: false
    // The parts load one after another, up to this index, so the window can draw and take input between them.
    property int loadUpTo: 0

    Component { id: textureComponent; Texture { } }
    // Vertex colours are off: the build paints its weathering mask into them, which is not a colour to show.
    Component { id: materialComponent; PrincipledMaterial { vertexColorsEnabled: false } }

    // The key that ties a loaded material to an entry of materials.json: the base color image path in lower
    // case with forward slashes, because the FBX loader keeps no material names.
    function pathKey(source) {
        var text = "" + source
        text = text.replace(/^file:\/\/\//, "")
        try { text = decodeURIComponent(text) } catch (e) { }
        return text.replace(/\\/g, "/").toLowerCase()
    }

    // One texture for each image: materials that use the same image share it.
    function makeTexture(url) {
        var id = "" + url
        if (root.textureCache[id])
            return root.textureCache[id]
        var t = textureComponent.createObject(root, {
            source: url,
            generateMipmaps: true,
            mipFilter: Texture.Linear,
            minFilter: Texture.Linear,
            magFilter: Texture.Linear
        })
        root.madeObjects.push(t)
        root.textureCache[id] = t
        return t
    }

    // One material for each entry of materials.json, shared by every part that uses it.
    function sharedMaterial(e) {
        var m = root.materialCache[e.key]
        if (!m) {
            m = makeMaterial(e)
            root.materialCache[e.key] = m
        }
        return m
    }

    // Makes the material of one entry of materials.json: factors are 1 because the maps carry the values, and
    // roughness, metalness, opacity and occlusion are read from the red channel of their maps.
    function makeMaterial(e) {
        var m = materialComponent.createObject(root, { baseColor: "white", roughness: 1, metalness: 1 })
        root.madeObjects.push(m)
        m.baseColorMap = makeTexture(e.baseColor)
        m.normalMap = makeTexture(e.normal)
        m.roughnessMap = makeTexture(e.roughness)
        m.roughnessChannel = Material.R
        m.metalnessMap = makeTexture(e.metallic)
        m.metalnessChannel = Material.R
        if (e.occlusion !== "") {
            m.occlusionMap = makeTexture(e.occlusion)
            m.occlusionChannel = Material.R
        }
        if (e.opacity !== "") {
            m.opacity = 1
            m.opacityMap = makeTexture(e.opacity)
            m.opacityChannel = Material.R
            if (e.blend)
                m.alphaMode = PrincipledMaterial.Blend
        }
        return m
    }

    // Looks at every part loader: an error shows at once, and when all have loaded the built materials go on.
    function checkParts() {
        var count = partLoaders.count
        var ready = 0
        for (var i = 0; i < count; i++) {
            var item = partLoaders.objectAt(i)
            if (!item)
                continue
            if (item.status === RuntimeLoader.Error) {
                scene.reportStatus(2, item.errorString)
                return
            }
            if (item.status === RuntimeLoader.Success)
                ready++
        }
        // The next part starts after a short pause, once the one before it has loaded.
        var current = partLoaders.objectAt(root.loadUpTo)
        if (count > 0 && root.loadUpTo < count - 1 && current && current.status === RuntimeLoader.Success
                && !nextPart.running)
            nextPart.start()
        if (count > 0 && ready === count) {
            if (!root.applied) {
                root.applied = true
                destroyMade()
                var list = scene.builtMaterials
                for (var j = 0; j < count; j++) {
                    if (list.length > 0)
                        replaceIn(partLoaders.objectAt(j), list)
                    plainColours(partLoaders.objectAt(j))
                }
                applyShowOnly()
            }
            scene.reportStatus(1, "")
        } else {
            scene.reportLoadProgress(ready, count)
            scene.reportStatus(0, "")
        }
    }

    // Empties every loader, which also frees the mesh data it registered, and makes fresh loaders for the parts
    // the host gives now, so a file written again at the same path is read again.
    function takeParts() {
        root.applied = false
        nextPart.stop()
        root.loadUpTo = 0
        destroyMade()
        for (var i = 0; i < partLoaders.count; i++) {
            var item = partLoaders.objectAt(i)
            if (item)
                item.source = ""
        }
        root.partList = []
        root.partList = scene.parts
    }

    // The native building: one material for each key a drawn batch asks for, made when first asked. A new material is
    // plain colour at once and gets its maps one material at a time on a timer, so the window never waits for a pile
    // of image decodes. Maps show at the display size and the ones of materials near the camera go to full size.
    property var nativeEntries: ({})
    property var nativeCache: ({})
    property var nativeSlots: ({})
    property var nativeObjects: []
    property var nativeJobs: []
    property var nativeFallback: null
    property var nativeBatchModel: []
    readonly property string nativeFallbackColor: "#b4b4b4"

    Component { id: nativeMaterialComponent; PrincipledMaterial { vertexColorsEnabled: false } }
    Component { id: nativeTextureComponent; Texture { generateMipmaps: true; mipFilter: Texture.Linear; minFilter: Texture.Linear; magFilter: Texture.Linear } }

    // One texture for a display and full image pair, shared by the materials that use it. It starts at the display size.
    function nativeTexture(full, display) {
        var id = full + "|" + display
        var slot = root.nativeSlots[id]
        if (slot)
            return slot.texture
        var t = nativeTextureComponent.createObject(root, {})
        t.source = display
        root.nativeObjects.push(t)
        root.nativeSlots[id] = { texture: t, full: full, display: display, isFull: false, wantFull: false, order: 0 }
        return t
    }

    // Makes the material of one entry with its colour only, and queues its maps. A painted one multiplies the colour by
    // the vertex colours, which hold the weathering of the mesh.
    function makeNativeMaterial(e, painted) {
        var m = nativeMaterialComponent.createObject(root, { vertexColorsEnabled: painted })
        root.nativeObjects.push(m)
        m.baseColor = Qt.rgba(e.baseColor[0], e.baseColor[1], e.baseColor[2], e.baseColor[3])
        m.roughness = e.roughness
        m.metalness = e.metallic
        m.emissiveFactor = Qt.vector3d(e.emission[0], e.emission[1], e.emission[2])
        if (e.alpha === "blend") {
            m.alphaMode = PrincipledMaterial.Blend
        } else if (e.alpha === "mask") {
            m.alphaMode = PrincipledMaterial.Mask
            m.alphaCutoff = e.alphaCutoff
        }
        if (e.doubleSided)
            m.cullMode = Material.NoCulling
        if (e.baseColorMapDisplay || e.normalMapDisplay || e.ormMapDisplay || e.mrMapDisplay || e.roughnessMapDisplay ||
            e.metallicMapDisplay || e.occlusionMapDisplay || e.opacityMapDisplay || e.emissionMapDisplay)
            root.nativeJobs.push({ kind: "maps", material: m, entry: e })
        return m
    }

    // Gives a material its maps.
    function attachNativeMaps(m, e) {
        if (e.baseColorMapDisplay)
            m.baseColorMap = nativeTexture(e.baseColorMapFull, e.baseColorMapDisplay)
        if (e.normalMapDisplay)
            m.normalMap = nativeTexture(e.normalMapFull, e.normalMapDisplay)
        if (e.ormMapDisplay) {
            var orm = nativeTexture(e.ormMapFull, e.ormMapDisplay)
            m.roughness = 1
            m.metalness = 1
            m.occlusionMap = orm
            m.occlusionChannel = Material.R
            m.roughnessMap = orm
            m.roughnessChannel = Material.G
            m.metalnessMap = orm
            m.metalnessChannel = Material.B
        }
        if (e.mrMapDisplay && !e.ormMapDisplay) {
            // One map with roughness in green and metal in blue, as in glTF.
            var mr = nativeTexture(e.mrMapFull, e.mrMapDisplay)
            m.roughness = 1
            m.metalness = 1
            m.roughnessMap = mr
            m.roughnessChannel = Material.G
            m.metalnessMap = mr
            m.metalnessChannel = Material.B
        }
        if (!e.ormMapDisplay && !e.mrMapDisplay) {
            // Separate grey maps read from the red channel.
            if (e.roughnessMapDisplay) {
                m.roughness = 1
                m.roughnessMap = nativeTexture(e.roughnessMapFull, e.roughnessMapDisplay)
                m.roughnessChannel = Material.R
            }
            if (e.metallicMapDisplay) {
                m.metalness = 1
                m.metalnessMap = nativeTexture(e.metallicMapFull, e.metallicMapDisplay)
                m.metalnessChannel = Material.R
            }
        }
        if (e.occlusionMapDisplay && !e.ormMapDisplay) {
            m.occlusionMap = nativeTexture(e.occlusionMapFull, e.occlusionMapDisplay)
            m.occlusionChannel = Material.R
        }
        if (e.opacityMapDisplay) {
            m.opacityMap = nativeTexture(e.opacityMapFull, e.opacityMapDisplay)
            m.opacityChannel = Material.R
        }
        if (e.emissionMapDisplay)
            m.emissiveMap = nativeTexture(e.emissionMapFull, e.emissionMapDisplay)
    }

    // The material for a key, apart for meshes with painted weathering. A key the host does not know gets one plain grey
    // material.
    function nativeMaterialFor(key, painted) {
        var id = painted ? "painted|" + key : key
        var m = root.nativeCache[id]
        if (m)
            return m
        var e = root.nativeEntries[key]
        if (e) {
            m = makeNativeMaterial(e, painted)
            root.nativeCache[id] = m
            nativeFeed.start()
            return m
        }
        if (!root.nativeFallback) {
            root.nativeFallback = nativeMaterialComponent.createObject(root, { baseColor: root.nativeFallbackColor, roughness: 0.8 })
            root.nativeObjects.push(root.nativeFallback)
        }
        return root.nativeFallback
    }

    // The materials of a batch in submesh order.
    function nativeMaterialList(keys, painted) {
        var out = []
        for (var i = 0; i < keys.length; i++)
            out.push(nativeMaterialFor(keys[i], painted))
        return out
    }

    // Takes the host's batches and materials for a new native scene. The old materials go first, and the batches are
    // given to the repeater only after the entries are in place, so no batch ever asks before the list is there.
    function takeNative() {
        nativeFeed.stop()
        root.nativeBatchModel = []
        for (var i = 0; i < root.nativeObjects.length; i++)
            root.nativeObjects[i].destroy()
        root.nativeObjects = []
        root.nativeJobs = []
        root.nativeCache = ({})
        root.nativeSlots = ({})
        root.nativeFallback = null
        var entries = ({})
        var list = scene.nativeMaterials
        for (var j = 0; j < list.length; j++)
            entries[list[j].key] = list[j]
        root.nativeEntries = entries
        root.nativeBatchModel = scene.nativeBatches
        root.nativeWantFull()
    }

    // Queues the switch of the maps the host chose to full size, nearest first, and of the others back to the display
    // size. The ones that shrink go first, so the graphics memory has room before a bigger map comes in.
    function nativeWantFull() {
        var want = ({})
        var maps = scene.nativeFullMaps
        for (var i = 0; i < maps.length; i++)
            want[maps[i]] = i + 1
        var jobs = root.nativeJobs.filter(function(job) { return job.kind !== "size" })
        var grow = []
        for (var id in root.nativeSlots) {
            var slot = root.nativeSlots[id]
            slot.order = want[slot.full] || 0
            slot.wantFull = slot.order > 0
            if (slot.wantFull === slot.isFull || slot.full === slot.display)
                continue
            if (slot.wantFull)
                grow.push(slot)
            else
                jobs.push({ kind: "size", slot: slot })
        }
        grow.sort(function(a, b) { return a.order - b.order })
        for (var g = 0; g < grow.length; g++)
            jobs.push({ kind: "size", slot: grow[g] })
        root.nativeJobs = jobs
        if (root.nativeJobs.length > 0)
            nativeFeed.start()
    }

    // Does one queued job: the maps of one material, or one texture's size.
    function nativeStep() {
        var job = root.nativeJobs.shift()
        if (!job)
            return
        if (job.kind === "maps") {
            attachNativeMaps(job.material, job.entry)
            nativeWantFull()
        } else if (job.slot.wantFull !== job.slot.isFull) {
            job.slot.isFull = job.slot.wantFull
            job.slot.texture.source = job.slot.isFull ? job.slot.full : job.slot.display
        }
    }

    Timer {
        id: nativeFeed
        interval: 25
        repeat: true
        onRunningChanged: scene.reportNativeBusy(running)
        onTriggered: {
            // A picture made without a window to keep smooth takes every map at once.
            do {
                root.nativeStep()
            } while (!scene.interactive && root.nativeJobs.length > 0)
            if (root.nativeJobs.length === 0)
                stop()
        }
    }

    // Removes the textures and materials made for the last load.
    function destroyMade() {
        for (var i = 0; i < root.madeObjects.length; i++)
            root.madeObjects[i].destroy()
        root.madeObjects = []
        root.textureCache = ({})
        root.materialCache = ({})
    }

    // Swaps the loaded materials for the built ones. A material with no entry keeps the FBX look.
    function replaceIn(node, list) {
        if (node instanceof Model) {
            var swapped = []
            for (var k = 0; k < node.materials.length; k++) {
                var old = node.materials[k]
                var entry = null
                if (old.baseColorMap) {
                    var key = pathKey(old.baseColorMap.source)
                    for (var i = 0; i < list.length; i++) {
                        if (list[i].key === key) { entry = list[i]; break }
                    }
                }
                swapped.push(entry ? sharedMaterial(entry) : old)
            }
            node.materials = swapped
        }
        for (var j = 0; j < node.children.length; j++)
            replaceIn(node.children[j], list)
    }

    // Turns vertex colours off on every material the FBX loader made. The FBX carries the weathering mask in the
    // vertex colours for game engines, and the loader would multiply the base colour by it.
    function plainColours(node) {
        if (node instanceof Model) {
            for (var k = 0; k < node.materials.length; k++) {
                var m = node.materials[k]
                if (m && m.vertexColorsEnabled !== undefined)
                    m.vertexColorsEnabled = false
            }
        }
        for (var j = 0; j < node.children.length; j++)
            plainColours(node.children[j])
    }

    onWidthChanged: if (!root.userMoved) Qt.callLater(fit)
    onHeightChanged: if (!root.userMoved) Qt.callLater(fit)
    Component.onCompleted: {
        root.partList = scene.parts
        applyPreset()
        if (scene.cameraSet)
            applyCamera()
    }

    Connections {
        target: scene
        function onPresetChanged() { root.applyPreset() }
        function onFitRequested() { root.fit() }
        function onCameraChanged() {
            if (scene.cameraSet)
                root.applyCamera()
            else
                root.applyPreset()
        }
        function onOrbitGiven(yaw, pitch, distance, target, moved, flown) { root.takeOrbit(yaw, pitch, distance, target, moved, flown) }
        function onShowOnlyChanged() { if (root.applied) root.applyShowOnly() }
        function onBoundsChanged() { root.fit() }
        function onPartsChanged() { root.takeParts() }
        function onNativeChanged() { root.takeNative() }
        function onNativeCloseChanged() { root.nativeWantFull() }
    }

    // The 3D view is transparent so the viewport colour shows exactly, without the renderer's colour curve.
    Rectangle {
        anchors.fill: parent
        color: Theme.viewport
        visible: !scene.transparent
    }

    View3D {
        id: view
        anchors.fill: parent
        visible: scene.modelFile !== ""

        camera: root.topOrtho ? orthoCamera : camera

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Transparent
            tonemapMode: SceneEnvironment.TonemapModeFilmic
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
            lightProbe: Texture {
                textureData: ProceduralSkyTextureData {
                    skyTopColor: Theme.skyTopColor
                    skyHorizonColor: Theme.skyHorizonColor
                    groundHorizonColor: Theme.groundHorizonColor
                    groundBottomColor: Theme.groundBottomColor
                }
            }
            probeExposure: Theme.probeExposure * scene.skyScale * (scene.nativeInside ? 0.3 : 1.0)
            aoEnabled: !scene.wireframe
            aoStrength: Theme.aoStrength
            aoDistance: 0.25
            aoSoftness: 30
            aoBias: 0.03
            aoSampleRate: 3
            aoDither: true
            debugSettings: DebugSettings { wireframeEnabled: scene.wireframe }
        }

        PerspectiveCamera {
            id: camera
            fieldOfView: root.fieldOfView
            clipNear: root.flown ? root.flyNear : Math.max(root.flyNear, root.distance * 0.02)
            clipFar: Math.max(root.distance * 4, root.farReach * 1.2) + 10
        }

        Connections {
            target: camera
            function onPositionChanged() { scene.reportCamera(camera.position) }
        }

        OrthographicCamera {
            id: orthoCamera
            eulerRotation: Qt.vector3d(-90, 0, 0)
            horizontalMagnification: Math.max(0.0001, scene.orthoScale)
            verticalMagnification: Math.max(0.0001, scene.orthoScale)
            clipNear: 1
            clipFar: 200
        }

        DirectionalLight {
            eulerRotation: scene.sunEuler
            color: Theme.lightColor
            brightness: Theme.keyLightBrightness * scene.sunScale
            visible: scene.sunScale > 0
            castsShadow: scene.shadows
            shadowFactor: 55
            // pcfFactor is a blur radius in metres. Qt's default of 2 m made soft sampling read other surfaces, which
            // drew pale and dark rectangles on walls and lost real shadows. A few centimetres only softens the edge.
            // Cascades keep the map sharp near the camera.
            shadowMapQuality: Light.ShadowMapQualityVeryHigh
            csmNumSplits: 3
            csmBlendRatio: 0.05
            softShadowQuality: Light.PCF16
            pcfFactor: root.shadowSoftRadius
            shadowMapFar: Math.max(root.distance * 4, root.farReach * 1.2) + 10
            shadowBias: root.shadowBias
        }

        Repeater3D {
            id: nativeLoaders
            model: root.nativeBatchModel
            Model {
                required property var modelData
                geometry: modelData.geometry
                instancing: modelData.instancing
                materials: modelData.shown ? root.nativeMaterialList(modelData.materialKeys, modelData.painted) : []
                castsShadows: modelData.castsShadow
                visible: modelData.shown
            }
        }

        // The lights nearest the camera. The renderer carries only a few at a time, so the host picks them by distance.
        Repeater3D {
            id: nativeLightLoaders
            model: scene.nativeLights
            Node {
                required property var modelData
                position: Qt.vector3d(modelData.x, modelData.y, modelData.z)
                PointLight {
                    color: Qt.rgba(modelData.r, modelData.g, modelData.b, 1)
                    // About 1.3 for a 1000 lumen lamp, with the fade falling to a third at 2 m and a tenth at 5 m.
                    brightness: Math.min(3.0, modelData.lumens / 750.0)
                    quadraticFade: 0.5
                    castsShadow: false
                }
            }
        }

        Repeater3D {
            id: partLoaders
            model: root.partList
            RuntimeLoader {
                required property var modelData
                required property int index
                source: index <= root.loadUpTo ? modelData : ""
                // Parts show once all have loaded and have their built materials, as when they loaded at once.
                visible: root.applied && scene.partVisible[index] !== false
                scale: Qt.vector3d(root.fbxUnit, root.fbxUnit, root.fbxUnit)
                onStatusChanged: Qt.callLater(root.checkParts)
            }
        }
    }

    Timer {
        id: nextPart
        interval: 30
        onTriggered: root.loadUpTo = root.loadUpTo + 1
    }

    FrameAnimation {
        running: root.flying
        onTriggered: root.flyStep(frameTime)
    }

    Keys.onShortcutOverride: function(event) {
        if ((root.flying && root.isFlyKey(event.key)) || (event.key === Qt.Key_F && event.modifiers === Qt.NoModifier))
            event.accepted = true
    }
    Keys.onPressed: function(event) {
        if (root.flying && root.isFlyKey(event.key)) {
            var keys = root.heldKeys
            keys[event.key] = true
            root.heldKeys = keys
            event.accepted = true
        } else if (event.key === Qt.Key_F && event.modifiers === Qt.NoModifier && !event.isAutoRepeat
                   && scene.interactive && !root.topOrtho) {
            root.frameAll()
            event.accepted = true
        }
    }
    Keys.onReleased: function(event) {
        if (event.isAutoRepeat || !root.isFlyKey(event.key))
            return
        var keys = root.heldKeys
        delete keys[event.key]
        root.heldKeys = keys
        event.accepted = root.flying
    }
    onActiveFocusChanged: if (!activeFocus) root.stopFlying()

    MouseArea {
        anchors.fill: parent
        enabled: scene.interactive
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        property real lastX: 0
        property real lastY: 0

        onPressed: function(mouse) {
            lastX = mouse.x
            lastY = mouse.y
            root.forceActiveFocus()
            if (mouse.button === Qt.RightButton && !root.topOrtho)
                root.flying = true
        }
        onReleased: function(mouse) {
            if (mouse.button === Qt.RightButton)
                root.stopFlying()
        }
        onCanceled: root.stopFlying()
        onPositionChanged: function(mouse) {
            var dx = mouse.x - lastX
            var dy = mouse.y - lastY
            lastX = mouse.x
            lastY = mouse.y
            root.userMoved = true
            if (root.flying) {
                root.look(dx, dy)
                return
            }
            if (mouse.buttons & Qt.LeftButton) {
                root.yaw -= dx * root.orbitSpeed
                root.pitch = Math.max(Math.min(root.minPitch, root.pitch),
                                      Math.min(root.maxPitch, root.pitch + dy * root.orbitSpeed))
            } else if (mouse.buttons & Qt.MiddleButton) {
                var y = root.yaw * Math.PI / 180
                var p = root.pitch * Math.PI / 180
                var perPixel = 2 * root.distance * Math.tan(root.fieldOfView * Math.PI / 360) / root.height
                var cy = Math.cos(y), sy = Math.sin(y), cp = Math.cos(p), sp = Math.sin(p)
                var right = Qt.vector3d(cy, 0, -sy)
                var up = Qt.vector3d(-sy * sp, cp, -cy * sp)
                root.target = Qt.vector3d(root.target.x + (-dx * right.x + dy * up.x) * perPixel,
                                          root.target.y + (-dx * right.y + dy * up.y) * perPixel,
                                          root.target.z + (-dx * right.z + dy * up.z) * perPixel)
            }
            root.updateCamera()
        }
        onWheel: function(wheel) {
            root.userMoved = true
            if (root.flying) {
                root.flyScale = Math.max(root.minFlyScale, Math.min(root.maxFlyScale,
                                         root.flyScale * Math.pow(root.flyWheelStep, wheel.angleDelta.y / 120)))
                speedHint.show()
                return
            }
            root.distance = Math.max(0.2, Math.min(300, root.distance * Math.pow(root.zoomStep, wheel.angleDelta.y / 120)))
            root.updateCamera()
        }
    }

    Rectangle {
        id: speedHint
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 2 * Theme.unit
        width: speedText.implicitWidth + 6 * Theme.unit
        height: Theme.controlHeight
        radius: Theme.radiusPill
        color: Theme.overlay
        border.color: Theme.line
        visible: false

        // Shows the fly speed for a moment.
        function show() {
            visible = true
            hideTimer.restart()
        }

        Text {
            id: speedText
            anchors.centerIn: parent
            text: qsTr("Fly speed %1x").arg(root.flyScale.toFixed(2))
            color: Theme.text
            font.family: Theme.uiFamily
            font.pixelSize: Theme.sizeSmall
        }

        Timer {
            id: hideTimer
            interval: 1200
            onTriggered: speedHint.visible = false
        }
    }

    Text {
        anchors.centerIn: parent
        width: parent.width - 4 * Theme.unit
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        visible: scene.modelFile === "" && scene.emptyText !== ""
        text: scene.emptyText
        color: Theme.muted
        font.family: Theme.uiFamily
        font.pixelSize: Theme.sizeNormal
    }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.margins: 2 * Theme.unit
        width: loadingNote.implicitWidth + 6 * Theme.unit
        height: Theme.controlHeight
        radius: Theme.radiusPill
        color: Theme.overlay
        border.color: Theme.line
        visible: scene.loadingText !== "" && scene.loadingNote && !scene.transparent

        Text {
            id: loadingNote
            anchors.centerIn: parent
            text: scene.loadingText
            color: Theme.text
            font.family: Theme.uiFamily
            font.pixelSize: Theme.sizeSmall
        }
    }

    Text {
        anchors.centerIn: parent
        width: parent.width - 8 * Theme.unit
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        visible: scene.failure !== ""
        text: scene.failure
        color: Theme.danger
        font.family: Theme.uiFamily
        font.pixelSize: Theme.sizeNormal
    }
}
