"""Clean up Ches's Tripo rabbit (rabbit_tripo.glb) into game/assets/models/townsfolk/rabbit.glb.

Headless Blender or the bpy wheel: python3 fix_rabbit.py -- SRC DST [HEIGHT]
Needs Pillow and numpy.

Tripo modelled the rabbit's eyes as sunken sockets with eyeballs, eyelids and
a muzzle of many small pieces. Ches wants a flat face with the eyes in the
texture, so this script:
- squares the model, turns the head straight (it was ~5 degrees yawed) and
  centres it over the body;
- renders the face and both sides of the head (the sockets wrap round the
  corners) as they looked, unlit and straight on; keeps Tripo's painted-looking eyes (Ches likes
  them; paint_rabbit_eyes.py in this folder only tidies them); deletes
  every piece of the head's front and sides and puts three flat quads in
  their place, textured with those images (the atlas shrinks to 3/4 to make
  room for them along the bottom);
- faces -Z, feet at the origin, footprint centred, scales to HEIGHT metres
  (ear tips; default 0.45), 1024 JPEG.
"""
import bpy, sys, os, bmesh, math, mathutils, tempfile
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paint_rabbit_eyes

args = sys.argv[sys.argv.index('--') + 1:]
src, dst = args[0], args[1]
height = float(args[2]) if len(args) > 2 else 0.45
tmp = tempfile.mkdtemp()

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
deg = lambda R: [round(math.degrees(x), 2) for x in R.to_euler()]
# Tripo frame: Blender Z up, face towards -Y. Head is z 0.31..0.61, ears above.
HEAD = lambda c: 0.31 < c.z < 0.61 and abs(c.x) < 0.18 and c.y < -0.03
BODY = lambda c: 0.0 < c.z < 0.28

# 1. Square the whole model, then the head (pivot on the neck, blended).
inv = fit(BODY).transposed()
for v in me.vertices: v.co = inv @ v.co
Rh = fit(HEAD); print('head tilt', deg(Rh))
def w(co):
    t = min(max((co.z - 0.29) / 0.03, 0.0), 1.0)
    return t * t * (3 - 2 * t)
neck = [v.co for v in me.vertices if 0.29 < v.co.z < 0.33 and v.co.y < 0.0]
pivot = sum(neck, mathutils.Vector()) / len(neck); pivot.z = 0.31
q = Rh.transposed().to_quaternion()
for v in me.vertices:
    k = w(v.co)
    if k > 0: v.co = pivot + (mathutils.Quaternion().slerp(q, k) @ (v.co - pivot))
legs = [v.co for v in me.vertices if v.co.z < 0.1]
bodyx = (min(c.x for c in legs) + max(c.x for c in legs)) / 2
face = [v.co for v in me.vertices if 0.35 < v.co.z < 0.58 and v.co.y < -0.2]
headx = (min(c.x for c in face) + max(c.x for c in face)) / 2
for v in me.vertices: v.co.x += (bodyx - headx) * w(v.co)
me.update()
print('head x shift', round(bodyx - headx, 4), 'head after', deg(fit(HEAD)))

# 2. The head box: front plane, back plane, sides, top and bottom.
def plane(f):
    ps = [p for p in me.polygons if HEAD(p.center) and f(p.normal)]
    return sum((p.center * p.area for p in ps), mathutils.Vector()) / sum(p.area for p in ps)
yf = plane(lambda n: n.y < -0.95).y
# Back of the head: its big back-facing triangles (small ones belong to the ears).
bp = [p for p in me.polygons if HEAD(p.center) and p.normal.y > 0.95 and p.area > 0.002]
yb = sum(p.center.y * p.area for p in bp) / sum(p.area for p in bp)
hv = [v.co for v in me.vertices if HEAD(v.co) and v.co.y < yf + 0.06]
x0, x1 = min(c.x for c in hv), max(c.x for c in hv)
z0, z1 = min(c.z for c in hv), max(c.z for c in hv)
print('head box x', round(x0, 3), round(x1, 3), 'y', round(yf, 3), round(yb, 3), 'z', round(z0, 3), round(z1, 3))

# 3. Render the front and both sides unlit, straight on.
img = [n.image for m in me.materials for n in m.node_tree.nodes if n.type == 'TEX_IMAGE'][0]
saved = {}
for m in me.materials:
    nt = m.node_tree
    tex = [n for n in nt.nodes if n.type == 'TEX_IMAGE'][0]
    out = [n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL'][0]
    em = nt.nodes.new('ShaderNodeEmission')
    nt.links.new(tex.outputs['Color'], em.inputs['Color'])
    saved[m.name] = out.inputs['Surface'].links[0].from_socket
    nt.links.new(em.outputs['Emission'], out.inputs['Surface'])
sc = bpy.context.scene
sc.render.engine = 'CYCLES'; sc.cycles.samples = 16; sc.cycles.device = 'CPU'
sc.cycles.filter_width = 0.5
sc.view_settings.view_transform = 'Standard'
sc.world = bpy.data.worlds.new('w')
cam = bpy.data.objects.new('cam', bpy.data.cameras.new('cam')); sc.collection.objects.link(cam); sc.camera = cam
cam.data.type = 'ORTHO'
PXM = 4000  # render pixels per metre
def shoot(name, centre, look, w, h):
    sc.render.resolution_x = int(round(PXM * w)); sc.render.resolution_y = int(round(PXM * h))
    cam.data.ortho_scale = max(w, h)
    cam.location = centre - look * 1.0
    cam.rotation_euler = look.to_track_quat('-Z', 'Y').to_euler()
    path = os.path.join(tmp, name + '.png')
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    return path
V = mathutils.Vector
zc = (z0 + z1) / 2; fw, fh, fd = x1 - x0, z1 - z0, yb - yf
faces = {  # name: (render, quad corners in image order bl, br, tr, tl)
    'front': (shoot('front', V(((x0 + x1) / 2, yf, zc)), V((0, 1, 0)), fw, fh),
              [V((x0, yf, z0)), V((x1, yf, z0)), V((x1, yf, z1)), V((x0, yf, z1))]),
    'right': (shoot('right', V((x1, (yf + yb) / 2, zc)), V((-1, 0, 0)), fd, fh),
              [V((x1, yf, z0)), V((x1, yb, z0)), V((x1, yb, z1)), V((x1, yf, z1))]),
    'left': (shoot('left', V((x0, (yf + yb) / 2, zc)), V((1, 0, 0)), fd, fh),
             [V((x0, yb, z0)), V((x0, yf, z0)), V((x0, yf, z1)), V((x0, yb, z1))]),
}
for m in me.materials:
    nt = m.node_tree
    out = [n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL'][0]
    nt.links.new(saved[m.name], out.inputs['Surface'])
painted = {k: os.path.join(tmp, k + '_painted.png') for k in faces}
paint_rabbit_eyes.paint(faces['front'][0], painted['front'])
paint_rabbit_eyes.paint_side(faces['right'][0], painted['right'], front_on_left=True)
paint_rabbit_eyes.paint_side(faces['left'][0], painted['left'], front_on_left=False)
if os.environ.get('KEEP'):  # keep the renders next to DST for inspection
    import shutil
    for k in faces:
        shutil.copy(faces[k][0], os.path.join(os.path.dirname(os.path.abspath(dst)), k + '_raw.png'))
        shutil.copy(painted[k], os.path.join(os.path.dirname(os.path.abspath(dst)), k + '_painted.png'))

# 4. Replace the face and the head's sides (sockets wrap round the corners) with three quads.
bm = bmesh.new(); bm.from_mesh(me)
uvl = bm.loops.layers.uv.active
e = 0.004
kill = [f for f in bm.faces
        if (c := f.calc_center_median()).y < yb - e and x0 - 0.01 < c.x < x1 + 0.01 and z0 + e < c.z < z1 - e]
print('head pieces removed', len(kill))
bmesh.ops.delete(bm, geom=kill, context='FACES')
bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context='VERTS')
# Old atlas -> top-left 3/4 of the new texture; the three faces -> bottom strip.
S = 0.75
for f in bm.faces:
    for l in f.loops:
        u, v = l[uvl].uv
        l[uvl].uv = (u * S, 1.0 - S + v * S)
TEX = 2048
strip = TEX - int(TEX * S)
pad = 4
atlas_rows = strip - 2 * pad
orig_png = os.path.join(tmp, 'orig.png')
img.filepath_raw = orig_png; img.file_format = 'PNG'; img.save()
atlas = Image.open(orig_png).convert('RGB')
canvas = Image.new('RGB', (TEX, TEX), atlas.getpixel((0, 0)))
canvas.paste(atlas.resize((int(TEX * S), int(TEX * S)), Image.LANCZOS), (0, 0))
xcur = 0
for k, (_, corners) in faces.items():
    w_m = (corners[1] - corners[0]).length
    wpx = int(round(atlas_rows * w_m / fh))
    fimg = Image.open(painted[k]).convert('RGB').resize((wpx, atlas_rows), Image.LANCZOS)
    canvas.paste(fimg.resize((wpx + 2 * pad, strip), Image.NEAREST), (xcur, TEX - strip))
    canvas.paste(fimg, (xcur + pad, TEX - strip + pad))
    u0, u1 = (xcur + pad) / TEX, (xcur + pad + wpx) / TEX
    v0, v1 = pad / TEX, (strip - pad) / TEX
    vs = [bm.verts.new(c) for c in corners]
    qf = bm.faces.new(vs)
    for l, (uu, vv) in zip(qf.loops, [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]):
        l[uvl].uv = (uu, vv)
    xcur += wpx + 2 * pad
    assert xcur <= TEX
bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
bm.to_mesh(me); bm.free()
tex_png = os.path.join(tmp, 'tex.png')
canvas.save(tex_png)
if os.environ.get('KEEP'): canvas.save(os.path.join(os.path.dirname(os.path.abspath(dst)), 'texture_preview.png'))

# 5. Face glTF -Z, feet at origin, centred footprint, scaled.
for v in me.vertices: v.co = mathutils.Vector((-v.co.x, -v.co.y, v.co.z))
legs = [v.co for v in me.vertices if v.co.z < 0.1]
cx = (min(c.x for c in legs) + max(c.x for c in legs)) / 2
cy = (min(c.y for c in legs) + max(c.y for c in legs)) / 2
zmin = min(v.co.z for v in me.vertices)
s = height / (max(v.co.z for v in me.vertices) - zmin)
for v in me.vertices: v.co = mathutils.Vector(((v.co.x - cx) * s, (v.co.y - cy) * s, (v.co.z - zmin) * s))
me.update()
print('scale', round(s, 4), 'head top', round((z1 - zmin) * s, 3), 'size', [round((max(v.co[i] for v in me.vertices) - min(v.co[i] for v in me.vertices)), 3) for i in range(3)])

new = bpy.data.images.load(tex_png)
new.scale(1024, 1024)
for m in me.materials:
    for n in m.node_tree.nodes:
        if n.type == 'TEX_IMAGE': n.image = new
bpy.ops.export_scene.gltf(filepath=dst, export_format='GLB', export_image_format='JPEG', export_jpeg_quality=90,
                          export_yup=True, export_apply=True)
