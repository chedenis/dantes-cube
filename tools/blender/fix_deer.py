"""Clean up Ches's Tripo deer (deer_tripo.glb) into game/assets/models/townsfolk/deer.glb.

Headless Blender, either `blender -b -P fix_deer.py -- SRC DST [HEIGHT]` or with
the bpy wheel (`pip install bpy`): `python3 fix_deer.py -- SRC DST [HEIGHT]`.
Needs Pillow and numpy.

- Deletes the modelled eyes (166 small mesh islands on the face) so the eyes
  live only in the texture, and repaints the two painted eyes cleanly
  (paint_deer_eyes.py: iris gradient, soft rim, top-left highlights).
- Squares the whole model to its body, then turns the head upright and slides
  it over the body's centre line (it came out ~6 degrees pitched and yawed
  and 1 cm to one side), blending across the neck so nothing tears.
- Faces glTF -Z, feet at the origin, footprint centred, scaled to HEIGHT
  metres (antler tips; default 1.25 for the fawn archetype), 1024 JPEG.
The legs are untouched: straight, symmetric boxes, which the model shader's
foot band steps (FigureSpec::footHeight).
"""
import bpy, sys, os, bmesh, math, mathutils, tempfile
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paint_deer_eyes

args = sys.argv[sys.argv.index('--') + 1:]
src, dst = args[0], args[1]
height = float(args[2]) if len(args) > 2 else 1.25


def islands(bm):
    bm.verts.ensure_lookup_table()
    seen = set(); isl = []
    for v in bm.verts:
        if v.index in seen: continue
        st = [v]; comp = []; seen.add(v.index)
        while st:
            x = st.pop(); comp.append(x)
            for e in x.link_edges:
                y = e.other_vert(x)
                if y.index not in seen: seen.add(y.index); st.append(y)
        isl.append(comp)
    return isl


# Eye regions on the face (Tripo's frame: Blender Z up, face towards -Y), x and z ranges.
EYE_BOXES = [((-0.205, -0.09), (0.575, 0.70)), ((0.055, 0.172), (0.575, 0.70))]
def is_eye(c):
    for (x0, x1), (z0, z1) in EYE_BOXES:
        if all(x0 < v.co.x < x1 and z0 < v.co.z < z1 and v.co.y < -0.26 for v in c): return True
    return False


bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
o = [o for o in bpy.data.objects if o.type == 'MESH'][0]
me = o.data

def fit(f):
    axes = [mathutils.Vector(a) for a in [(1,0,0),(-1,0,0),(0,1,0),(0,-1,0),(0,0,1),(0,0,-1)]]
    acc = [mathutils.Vector() for _ in axes]
    for p in me.polygons:
        if not f(p.center): continue
        for i, a in enumerate(axes):
            if p.normal.dot(a) > 0.8: acc[i] += p.normal * p.area
    H = sum(np.outer(np.array(s), np.array(a)) for a, s in zip(axes, acc) if s.length > 0)
    U, S, Vt = np.linalg.svd(H); d = np.sign(np.linalg.det(U @ Vt))
    return mathutils.Matrix((U @ np.diag([1, 1, d]) @ Vt).tolist())
def deg(R): return [round(math.degrees(x), 2) for x in R.to_euler()]
HEAD = lambda c: 0.5 < c.z < 0.87 and -0.25 < c.x < 0.22 and c.y < -0.04
BODY = lambda c: 0.24 < c.z < 0.48 and c.y > -0.2

# 1. Eyes out.
bm = bmesh.new(); bm.from_mesh(me)
eyes = [c for c in islands(bm) if is_eye(c)]
bmesh.ops.delete(bm, geom=[v for c in eyes for v in c], context='VERTS')
bm.to_mesh(me); bm.free()
print('removed eye islands', len(eyes))

# 2. Square the whole model to its body.
Rb = fit(BODY); print('body tilt', deg(Rb))
inv = Rb.transposed()
for v in me.vertices: v.co = inv @ v.co

# 3. Head: rotate upright about the neck, then slide it over the body centre line.
Rh = fit(HEAD); print('head tilt', deg(Rh))
neck = [v.co for v in me.vertices if 0.47 < v.co.z < 0.53 and v.co.y < 0.1 and abs(v.co.x) < 0.15]
pivot = sum(neck, mathutils.Vector()) / len(neck); pivot.z = 0.5
def w(co):
    if co.y > 0.1: return 0.0
    t = min(max((co.z - 0.47) / 0.06, 0.0), 1.0)
    return t * t * (3 - 2 * t)
q = Rh.transposed().to_quaternion()
for v in me.vertices:
    k = w(v.co)
    if k > 0: v.co = pivot + (mathutils.Quaternion().slerp(q, k) @ (v.co - pivot))
legs = [v.co for v in me.vertices if v.co.z < 0.2]
bodyx = (min(c.x for c in legs) + max(c.x for c in legs)) / 2
face = [v.co for v in me.vertices if HEAD(v.co)]
headx = (min(c.x for c in face) + max(c.x for c in face)) / 2
shift = bodyx - headx
print('head x offset', round(-shift, 4))
for v in me.vertices:
    v.co.x += shift * w(v.co)
print('head after', deg(fit(HEAD)), 'body after', deg(fit(BODY)))

# 4. Face glTF -Z (Blender +Y), feet at origin, footprint centred, scale to height.
for v in me.vertices: v.co = mathutils.Vector((-v.co.x, -v.co.y, v.co.z))
legs = [v.co for v in me.vertices if v.co.z < 0.2]
cx = (min(c.x for c in legs) + max(c.x for c in legs)) / 2
cy = (min(c.y for c in legs) + max(c.y for c in legs)) / 2
z0 = min(v.co.z for v in me.vertices)
top = max(v.co.z for v in me.vertices) - z0
s = height / top
for v in me.vertices: v.co = mathutils.Vector(((v.co.x - cx) * s, (v.co.y - cy) * s, (v.co.z - z0) * s))
me.update()
print('scale', round(s, 4), 'legs top', round(0.2 * s, 3))

# 5. Painted texture, downsized to 1024 JPEG on export.
img = [n.image for m in me.materials for n in m.node_tree.nodes if n.type == 'TEX_IMAGE'][0]
tmp = tempfile.mkdtemp()
orig, painted = os.path.join(tmp, 'orig.png'), os.path.join(tmp, 'painted.png')
img.filepath_raw = orig; img.file_format = 'PNG'; img.save()
paint_deer_eyes.paint(orig, painted)
new = bpy.data.images.load(painted)
new.scale(1024, 1024)
for m in me.materials:
    for n in m.node_tree.nodes:
        if n.type == 'TEX_IMAGE': n.image = new
new.file_format = 'JPEG'
bpy.ops.export_scene.gltf(filepath=dst, export_format='GLB', export_image_format='JPEG', export_jpeg_quality=90,
                          export_yup=True, export_apply=True)
