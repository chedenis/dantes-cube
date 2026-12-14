"""Preview renders of a game-frame figure GLB (metres, feet at origin, facing -Z).

python3 render_figure.py -- MODEL.glb OUT_PREFIX
Writes OUT_PREFIX_front.png (orthographic, straight on: checks flat eyes) and
OUT_PREFIX_34.png (three-quarter, lit).
"""
import bpy, sys, math, mathutils

args = sys.argv[sys.argv.index('--') + 1:]
src, out = args[0], args[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
ms = [o for o in bpy.data.objects if o.type == 'MESH']
pts = [o.matrix_world @ v.co for o in ms for v in o.data.vertices]
lo = mathutils.Vector([min(p[k] for p in pts) for k in range(3)])
hi = mathutils.Vector([max(p[k] for p in pts) for k in range(3)])
c = (lo + hi) / 2
size = max(hi - lo)
sc = bpy.context.scene
sc.render.engine = 'CYCLES'
sc.cycles.samples = 24
sc.cycles.device = 'CPU'
sc.render.film_transparent = False
sc.view_settings.view_transform = 'Standard'
w = bpy.data.worlds.new('w')
w.use_nodes = True
w.node_tree.nodes['Background'].inputs[0].default_value = (0.92, 0.92, 0.9, 1)
w.node_tree.nodes['Background'].inputs[1].default_value = 0.9
sc.world = w
sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN'))
sun.data.energy = 2.5
sun.rotation_euler = (math.radians(50), math.radians(-25), math.radians(-30))
sc.collection.objects.link(sun)
cam = bpy.data.objects.new('cam', bpy.data.cameras.new('cam'))
sc.collection.objects.link(cam)
sc.camera = cam
sc.render.resolution_x = sc.render.resolution_y = 512


def shot(path, direction, ortho):
    d = mathutils.Vector(direction).normalized()
    cam.data.type = 'ORTHO' if ortho else 'PERSP'
    cam.data.ortho_scale = size * (1.15 if direction[0] == 0 else 1.5)
    cam.data.lens = 50
    dist = size * 3.2
    cam.location = c + d * dist
    cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)


# glTF -Z (the figure's front) imports as Blender +Y.
shot(out + '_front.png', (0, 1, 0.0), True)
shot(out + '_34.png', (0.8, 1, 0.5), True)
if len(args) > 2 and args[2] == '--side':
    shot(out + '_side.png', (1, 0, 0.0), True)
