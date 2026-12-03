import json
import math
import sys

import bmesh
import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector

OUT_IMAGE, OUT_ANCHORS, LAYOUT = (sys.argv[sys.argv.index("--") + 1:] + ["console"])[:3]
WIDTH = 24.2
HEIGHT = 10.2
DEPTH = 1.4
GRIP = 3.57
PAIR_GAP = 3.4
TILT = math.radians(30)
SIZE = (1600, 900)
SCALE = 25.4
SHELL = (0.004, 0.004, 0.005)
SLATE = (0.012, 0.012, 0.014)
KEY = (0.003, 0.003, 0.0035)
GLASS = (0.002, 0.002, 0.003)
PANEL = (0.02, 0.022, 0.03)
INK = (0.9, 0.9, 0.9)
FRONT = -DEPTH / 2


def material(name, colour, roughness, emission=0.0):
    made = bpy.data.materials.new(name)
    made.use_nodes = True
    shader = next(node for node in made.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
    shader.inputs["Base Color"].default_value = (*colour, 1)
    shader.inputs["Roughness"].default_value = roughness
    shader.inputs["Emission Color"].default_value = (*colour, 1)
    shader.inputs["Emission Strength"].default_value = emission
    return made


def finish(obj, made, bevel):
    obj.data.materials.append(made)
    if bevel:
        modifier = obj.modifiers.new("bevel", "BEVEL")
        modifier.width = bevel
        modifier.segments = 4
        modifier.limit_method = "ANGLE"
    for polygon in obj.data.polygons:
        polygon.use_smooth = True
    return obj


def slab(name, centre, size, made, bevel=0.06, corners=(), radius=0.0):
    mesh = bpy.data.meshes.new(name)
    build = bmesh.new()
    bmesh.ops.create_cube(build, size=1)
    for vertex in build.verts:
        vertex.co = Vector((vertex.co.x * size[0], vertex.co.y * size[1], vertex.co.z * size[2]))
    edges = [edge for edge in build.edges
             if abs(edge.verts[0].co.y - edge.verts[1].co.y) > 1e-6
             and (math.copysign(1, edge.verts[0].co.x), math.copysign(1, edge.verts[0].co.z)) in corners]
    if edges:
        bmesh.ops.bevel(build, geom=edges, offset=radius, segments=16, affect="EDGES", profile=0.5)
    build.to_mesh(mesh)
    build.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = centre
    bpy.context.collection.objects.link(obj)
    return finish(obj, made, bevel)


def disc(name, centre, radius, height, made, bevel=0.04):
    bpy.ops.mesh.primitive_cylinder_add(vertices=64, radius=radius, depth=height, location=centre,
                                        rotation=(math.pi / 2, 0, 0))
    obj = bpy.context.object
    obj.name = name
    return finish(obj, made, bevel)


MARKS = []


def mark(obj):
    MARKS.append(obj)
    return obj


def glyph(name, text, x, z, size, made):
    bpy.ops.object.text_add(location=(x, FRONT - 0.17, z), rotation=(math.pi / 2, 0, 0))
    obj = bpy.context.object
    obj.name = name
    obj.data.body = text
    obj.data.size = size
    obj.data.align_x = "CENTER"
    obj.data.align_y = "CENTER"
    obj.data.extrude = 0.005
    obj.data.materials.append(made)
    return mark(obj)


def arrow(name, x, z, size, direction, made):
    a = math.radians({"up": 90, "down": 270, "left": 180, "right": 0}[direction])
    points = [(x + math.cos(a) * size, z + math.sin(a) * size)] + [
        (x + math.cos(a + d) * size * 0.85, z + math.sin(a + d) * size * 0.85) for d in (math.radians(140), math.radians(-140))]
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([(px, FRONT - 0.17, pz) for px, pz in points], [], [(0, 2, 1)])
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(made)
    return mark(obj)


def grip(side, shell, cap, rim, ink, anchors):
    x = side * ((WIDTH - GRIP) / 2 if LAYOUT == "console" else (PAIR_GAP + GRIP) / 2)
    slab("grip", (x, 0, 0), (GRIP, DEPTH, HEIGHT), shell, 0.12, ((side, 1.0), (side, -1.0)), 1.65)
    stick_z, keys_z = (2.15, -1.2) if side < 0 else (-1.2, 2.15)
    disc("stick_base", (x, FRONT - 0.065, stick_z), 0.95, 0.09, cap, 0.03)
    disc("stick_neck", (x, FRONT - 0.3, stick_z), 0.45, 0.5, cap)
    disc("stick_cap", (x, FRONT - 0.62, stick_z), 0.78, 0.26, cap, 0.1)
    top = FRONT - 0.76
    mark(disc("stick_dot", (x, top, stick_z), 0.1, 0.02, ink, 0.0))
    for dx, dz in ((0, 0.5), (0.5, 0), (0, -0.5), (-0.5, 0)):
        mark(disc("stick_way", (x + dx, top, stick_z + dz), 0.06, 0.02, ink, 0.0))
    name = "stick_left" if side < 0 else "stick_right"
    anchors[name] = (x, top, stick_z)
    anchors[f"{name}_press"] = (x, top, stick_z)
    anchors[f"{name}_move"] = (x + side * 0.95, FRONT - 0.11, stick_z)
    letters = {"up": "X", "down": "B", "left": "Y", "right": "A"}
    for direction, (dx, dz) in {"up": (0, 0.82), "down": (0, -0.82), "left": (-0.82, 0), "right": (0.82, 0)}.items():
        kx, kz = x + dx, keys_z + dz
        disc("key", (kx, FRONT - 0.09, kz), 0.36, 0.14, cap)
        if side < 0:
            arrow(f"arrow_{direction}", kx, kz, 0.17, direction, ink)
            anchors[f"dpad_{direction}"] = (kx, FRONT - 0.16, kz)
        else:
            glyph(f"letter_{letters[direction]}", letters[direction], kx, kz, 0.42, ink)
            anchors[letters[direction]] = (kx, FRONT - 0.16, kz)
    sign_x = x - side * 0.95
    mark(slab("sign", (sign_x, FRONT - 0.03, 4.05), (0.46, 0.1, 0.12), ink, 0.02))
    if side > 0:
        mark(slab("sign", (sign_x, FRONT - 0.03, 4.05), (0.12, 0.1, 0.46), ink, 0.02))
        disc("home", (x - side * 0.55, FRONT - 0.055, -3.3), 0.3, 0.07, cap, 0.02)
    else:
        slab("capture", (x - side * 0.55, FRONT - 0.055, -3.3), (0.5, 0.07, 0.5), cap, 0.03)
    anchors["minus" if side < 0 else "plus"] = (sign_x, FRONT - 0.08, 4.05)
    shoulder_x, shoulder_w = x + side * 0.05, GRIP - 1.0
    slab("shoulder", (shoulder_x, -0.1, HEIGHT / 2 - 0.02), (shoulder_w, 0.6, 0.22), cap, 0.08)
    anchors["L" if side < 0 else "R"] = (shoulder_x - side * (shoulder_w / 2 - 0.35), -0.4, HEIGHT / 2 + 0.09)
    trigger_x, trigger_w = x + side * 0.45, GRIP - 1.7
    slab("trigger", (trigger_x, DEPTH / 2 + 0.2, HEIGHT / 2 - 0.75), (trigger_w, 0.9, 1.7), cap, 0.3)
    anchors["ZL" if side < 0 else "ZR"] = (trigger_x + side * trigger_w / 2, DEPTH / 2 - 0.25, HEIGHT / 2 - 0.1)


def tablet(slate, glass, panel, cap):
    inner = WIDTH - 2 * GRIP
    slab("tablet", (0, 0, 0), (inner, DEPTH, HEIGHT), slate, 0.08)
    slab("glass", (0, FRONT - 0.01, 0), (inner - 0.25, 0.04, HEIGHT - 0.3), glass, 0.0)
    slab("panel", (0, FRONT - 0.035, 0.05), (15.5, 0.02, 8.72), panel, 0.0)
    slab("power", (-inner / 2 + 1.5, 0, HEIGHT / 2 + 0.03), (0.75, 0.3, 0.1), cap, 0.03)
    slab("volume", (-inner / 2 + 3.6, 0, HEIGHT / 2 + 0.03), (1.9, 0.3, 0.1), cap, 0.03)
    for step in range(9):
        slab("vent", (-1.2 + step * 0.55, 0.1, HEIGHT / 2 + 0.005), (0.3, 0.7, 0.05), cap, 0.0)


def light(name, location, power, size):
    data = bpy.data.lights.new(name, "AREA")
    data.energy = power
    data.size = size
    obj = bpy.data.objects.new(name, data)
    obj.location = location
    obj.rotation_euler = (Vector((0, 0, 0)) - Vector(location)).to_track_quat("-Z", "Y").to_euler()
    bpy.context.collection.objects.link(obj)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 96
    scene.render.film_transparent = True
    scene.render.use_freestyle = True
    scene.render.line_thickness_mode = "ABSOLUTE"
    scene.render.line_thickness = 1.0
    layer = scene.view_layers[0]
    layer.use_freestyle = True
    for old in list(layer.freestyle_settings.linesets):
        layer.freestyle_settings.linesets.remove(old)
    lineset = layer.freestyle_settings.linesets.new("outline")
    lineset.select_by_visibility = True
    lineset.select_by_edge_types = True
    lineset.select_silhouette = True
    lineset.select_border = True
    lineset.select_crease = False
    marks = bpy.data.collections.new("marks")
    scene.collection.children.link(marks)
    lineset.select_by_collection = True
    lineset.collection = marks
    lineset.collection_negation = "EXCLUSIVE"
    lineset.linestyle = bpy.data.linestyles.new("outline")
    lineset.linestyle.color = (0.85, 0.85, 0.87)
    lineset.linestyle.alpha = 0.85
    lineset.linestyle.thickness = 6.0
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Standard"
    scene.world = bpy.data.worlds.new("world")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.5, 0.5, 0.5, 1)
    scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.25
    shell = material("shell", SHELL, 0.45)
    cap = material("cap", KEY, 0.35)
    rim = material("rim", (0.16, 0.16, 0.17), 0.5)
    ink = material("ink", INK, 0.5, 0.8)
    anchors = {}
    grip(-1.0, shell, cap, rim, ink, anchors)
    grip(1.0, shell, cap, rim, ink, anchors)
    for obj in MARKS:
        for owner in list(obj.users_collection):
            owner.objects.unlink(obj)
        marks.objects.link(obj)
    if LAYOUT == "console":
        tablet(material("slate", SLATE, 0.4), material("glass", GLASS, 0.5), material("panel", PANEL, 0.6, 0.5), cap)
    light("key", (-14, -30, 22), 9000, 20)
    light("fill", (18, -26, -6), 2500, 24)
    light("top", (0, 6, 40), 6000, 30)
    data = bpy.data.cameras.new("camera")
    data.type = "ORTHO"
    data.ortho_scale = SCALE if LAYOUT == "console" else 13.0
    camera = bpy.data.objects.new("camera", data)
    aim = Vector((0, 0, 0.3))
    camera.location = aim + Vector((0, -60 * math.cos(TILT), 60 * math.sin(TILT)))
    camera.rotation_euler = (math.pi / 2 - TILT, 0, 0)
    bpy.context.collection.objects.link(camera)
    scene.camera = camera
    size = SIZE if LAYOUT == "console" else (1200, 1200)
    scene.render.resolution_x, scene.render.resolution_y = size
    scene.render.filepath = OUT_IMAGE
    bpy.ops.render.render(write_still=True)
    def project(point):
        view = world_to_camera_view(scene, camera, Vector(point))
        return [round(view.x * size[0], 1), round((1 - view.y) * size[1], 1)]

    pixels = {name: project(point) for name, point in anchors.items()}
    boxes = {}
    depsgraph = bpy.context.evaluated_depsgraph_get()
    for obj in bpy.data.objects:
        kind = next((k for k in ("shoulder", "trigger") if obj.name.startswith(k)), None)
        if not kind:
            continue
        mesh = obj.evaluated_get(depsgraph).to_mesh()
        points = [project(obj.matrix_world @ v.co) for v in mesh.vertices]
        left = obj.matrix_world.translation.x < 0
        name = {("shoulder", True): "L", ("trigger", True): "ZL", ("shoulder", False): "R", ("trigger", False): "ZR"}[(kind, left)]
        boxes[name] = [min(p[0] for p in points), min(p[1] for p in points), max(p[0] for p in points), max(p[1] for p in points)]
    with open(OUT_ANCHORS, "w") as out:
        json.dump({"size": list(size), "anchors": pixels, "boxes": boxes}, out, indent=1, sort_keys=True)


main()
