"""Fit a Tripo3D creature export into the game's model frame.

Headless Blender or the bpy wheel:
    python3 fit_tripo.py -- SRC DST HEIGHT [--eyes x0,x1,z0,z1|S:y0,y1,z0,z1[;...]] [--yaw DEG]

Tripo exports are Blender Z-up with the face towards -Y, roughly square but
sometimes a few degrees off. This script:
- squares the model: the rotation that best lines its big flat faces up with
  the axes (the boxy art makes that well defined), plus an optional extra yaw;
- optionally turns modelled eyes into flat paint (Ches wants eyes only in the
  texture), the way fix_rabbit.py does: each eye window (ranges in the fitted,
  0..1 normalised frame) is rendered unlit as it looks, its pieces are deleted
  and a flat quad textured with the render goes in their place;
- faces glTF -Z, feet at the origin, footprint centred, scaled to HEIGHT metres;
- shrinks the texture to 1024 px JPEG.
"""
import bpy, sys, math, mathutils
import numpy as np

args = sys.argv[sys.argv.index('--') + 1:]
src, dst, height = args[0], args[1], float(args[2])
eyes, yaw = [], 0.0
i = 3
while i < len(args):
    if args[i] == '--eyes':
        eyes = [(('S',) + tuple(float(x) for x in w[2:].split(','))) if w.startswith('S:')
                else tuple(float(x) for x in w.split(',')) for w in args[i + 1].split(';')]
        i += 2
    elif args[i] == '--yaw':
        yaw = float(args[i + 1])
        i += 2
    else:
        raise SystemExit('unknown argument ' + args[i])

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
meshes = [o for o in bpy.data.objects if o.type == 'MESH']
for o in meshes:
    o.select_set(True)
bpy.context.view_layer.objects.active = meshes[0]
if len(meshes) > 1:
    bpy.ops.object.join()
o = bpy.context.view_layer.objects.active
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
me = o.data

# 1. Square the model (area-weighted Procrustes on near-axis face normals).
axes = [mathutils.Vector(a) for a in [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)]]
acc = [mathutils.Vector() for _ in axes]
for p in me.polygons:
    for k, a in enumerate(axes):
        if p.normal.dot(a) > 0.85:
            acc[k] += p.normal * p.area
H = sum(np.outer(np.array(s), np.array(a)) for a, s in zip(axes, acc) if s.length > 0)
U, S, Vt = np.linalg.svd(H)
d = np.sign(np.linalg.det(U @ Vt))
R = mathutils.Matrix((U @ np.diag([1, 1, d]) @ Vt).tolist()).transposed()
R = mathutils.Matrix.Rotation(math.radians(yaw), 3, 'Z') @ R
print('square', [round(math.degrees(x), 2) for x in R.to_euler()])
for v in me.vertices:
    v.co = R @ v.co
# Face -Y -> +Y (glTF -Z after the Y-up export).
for v in me.vertices:
    v.co = mathutils.Vector((-v.co.x, -v.co.y, v.co.z))

lo = [min(v.co[k] for v in me.vertices) for k in range(3)]
hi = [max(v.co[k] for v in me.vertices) for k in range(3)]

# 2. Eyes -> flat paint, the fix_rabbit.py way. A front window (x0,x1,z0,z1)
# is in the normalised x/z of the front face; a side window "S:y0,y1,z0,z1" is
# in the normalised y/z of the flanks and is done on both sides (fish eyes).
# Each window is rendered unlit and straight on as it looks (Tripo's eye art
# is kept), every piece in it on or in front of the face plane is deleted,
# and one flat quad textured with the render takes its place. The renders go
# in a strip along the bottom of the texture (the old atlas shrinks to 3/4).
decals = []  # (image path, corners bl, br, tr, tl)


def plan(a, n, sign, w0, w1, z0, z1):
    A0, A1 = lo[a] + w0 * (hi[a] - lo[a]), lo[a] + w1 * (hi[a] - lo[a])
    Z0, Z1 = lo[2] + z0 * (hi[2] - lo[2]), lo[2] + z1 * (hi[2] - lo[2])
    inside = lambda c: A0 <= c[a] <= A1 and Z0 <= c.z <= Z1
    ma, mz = 0.5 * (A1 - A0), 0.5 * (Z1 - Z0)
    ring = [p for p in me.polygons if sign * p.normal[n] > 0.9 and not inside(p.center)
            and A0 - ma <= p.center[a] <= A1 + ma and Z0 - mz <= p.center.z <= Z1 + mz]
    if not ring:
        print('eye window', (w0, w1, z0, z1), 'has no face around it; skipped')
        return None
    # The face plane: the depth that most of the ring's area sits at (a mean
    # would be dragged forward by socket rims and eyelids).
    span = max(hi[k] - lo[k] for k in range(3))
    # Area inside the window counts too: there the face itself outweighs the
    # eyes, while the ring can catch neighbours such as a beak.
    ring = ring + [p for p in me.polygons if sign * p.normal[n] > 0.9 and inside(p.center)]
    bins = {}
    for p in ring:
        k = round(p.center[n] / (0.01 * span))
        bins[k] = bins.get(k, 0.0) + p.area
    kbest = max(bins, key=bins.get)
    near = [p for p in ring if abs(p.center[n] / (0.01 * span) - kbest) <= 1]
    pf = sum(p.center[n] * p.area for p in near) / sum(p.area for p in near)
    # Keep the window on the face: clamp it to the flat polygons of that plane
    # touching it, so it never reaches round a corner or past the face's edge.
    span = max(hi[k] - lo[k] for k in range(3))
    flat = [p for p in me.polygons if sign * p.normal[n] > 0.9 and abs(p.center[n] - pf) < 0.02 * span
            and A0 - ma <= p.center[a] <= A1 + ma and Z0 - mz <= p.center.z <= Z1 + mz]
    vs = [me.vertices[i].co for p in flat for i in p.vertices]
    m = 0.01 * span
    if not vs:
        vs = [mathutils.Vector((-1e9, -1e9, -1e9)), mathutils.Vector((1e9, 1e9, 1e9))]
    A0, A1 = max(A0, min(v[a] for v in vs) + m), min(A1, max(v[a] for v in vs) - m)
    Z0, Z1 = max(Z0, min(v.z for v in vs) + m), min(Z1, max(v.z for v in vs) - m)
    return dict(a=a, n=n, sign=sign, A0=A0, A1=A1, Z0=Z0, Z1=Z1, pf=pf, win=(w0, w1, z0, z1))


plans = []
for e in eyes:
    if e[0] == 'S':
        plans += [plan(1, 0, sg, *e[1:]) for sg in (1, -1)]
    else:
        plans.append(plan(0, 1, 1, *e))
plans = [q for q in plans if q]

if plans:
    import bmesh, os, tempfile
    from PIL import Image
    tmp = tempfile.mkdtemp()
    me.update()
    img = [nd.image for m in me.materials for nd in m.node_tree.nodes if nd.type == 'TEX_IMAGE'][0]
    saved = {}
    for m in me.materials:
        nt = m.node_tree
        tex = [nd for nd in nt.nodes if nd.type == 'TEX_IMAGE'][0]
        out = [nd for nd in nt.nodes if nd.type == 'OUTPUT_MATERIAL'][0]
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
    span = max(hi[k] - lo[k] for k in range(3))
    for i, q in enumerate(plans):
        a, n, sg = q['a'], q['n'], q['sign']
        w, h = q['A1'] - q['A0'], q['Z1'] - q['Z0']
        px = 2000 / span
        sc.render.resolution_x = max(8, int(round(px * w))); sc.render.resolution_y = max(8, int(round(px * h)))
        cam.data.ortho_scale = max(w, h)
        c = mathutils.Vector((0, 0, 0)); c[a] = (q['A0'] + q['A1']) / 2; c.z = (q['Z0'] + q['Z1']) / 2
        c[n] = q['pf'] + sg * span  # in front of the face, looking back at it
        look = mathutils.Vector((0, 0, 0)); look[n] = -sg
        cam.location = c
        cam.data.clip_end = 4 * span
        cam.rotation_euler = look.to_track_quat('-Z', 'Y').to_euler()
        q['png'] = os.path.join(tmp, 'eye%d.png' % i)
        sc.render.filepath = q['png']
        bpy.ops.render.render(write_still=True)
    for m in me.materials:
        nt = m.node_tree
        out = [nd for nd in nt.nodes if nd.type == 'OUTPUT_MATERIAL'][0]
        nt.links.new(saved[m.name], out.inputs['Surface'])

    bm = bmesh.new(); bm.from_mesh(me)
    uvl = bm.loops.layers.uv.active
    eps = 0.002 * span
    for q in plans:
        a, n, sg = q['a'], q['n'], q['sign']
        # Cut along the window's edges first so big faces that cross it lose only the inside part.
        for axis, val in ((a, q['A0']), (a, q['A1']), (2, q['Z0']), (2, q['Z1'])):
            co = mathutils.Vector((0, 0, 0)); co[axis] = val
            no = mathutils.Vector((0, 0, 0)); no[axis] = 1
            bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=co, plane_no=no)
        kill = [f for f in bm.faces if (c := f.calc_center_median()) is not None
                and q['A0'] <= c[a] <= q['A1'] and q['Z0'] <= c.z <= q['Z1'] and sg * (c[n] - q['pf']) > -eps]
        bmesh.ops.delete(bm, geom=kill, context='FACES')
        print('eye window', q['win'], 'axis', n, sg, 'plane', round(q['pf'], 4), 'pieces removed', len(kill))
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context='VERTS')
    S = 0.75
    for f in bm.faces:
        for l in f.loops:
            u, v = l[uvl].uv
            l[uvl].uv = (u * S, 1.0 - S + v * S)
    TEX, pad = 2048, 4
    strip = TEX - int(TEX * S)
    rows = strip - 2 * pad
    orig_png = os.path.join(tmp, 'orig.png')
    img.filepath_raw = orig_png; img.file_format = 'PNG'; img.save()
    atlas = Image.open(orig_png).convert('RGB')
    canvas = Image.new('RGB', (TEX, TEX), atlas.getpixel((0, 0)))
    canvas.paste(atlas.resize((int(TEX * S), int(TEX * S)), Image.LANCZOS), (0, 0))
    # Shrink every decal alike if they don't all fit along the strip at full height.
    need = sum(abs(q['A1'] - q['A0']) / (q['Z1'] - q['Z0']) * rows + 2 * pad for q in plans)
    fit = min(1.0, (TEX - 2 * pad * len(plans)) / max(1.0, need - 2 * pad * len(plans)))
    xcur = 0
    for q in plans:
        a, n, sg = q['a'], q['n'], q['sign']
        y = q['pf'] + sg * 0.5 * eps  # a hair proud of the face so edges don't fight
        def P(av, zv):
            v = mathutils.Vector((0, 0, 0)); v[a] = av; v.z = zv; v[n] = y
            return v
        # Image left..right as seen from the front of this face.
        lft, rgt = q['A0'], q['A1']
        # Seen from +n looking back: for (a=x, n=y, +) image right is -x; for (a=y, n=x, +) right is +y.
        flip = (a == 0 and sg > 0) or (a == 1 and sg < 0)
        if flip:
            lft, rgt = rgt, lft
        corners = [P(lft, q['Z0']), P(rgt, q['Z0']), P(rgt, q['Z1']), P(lft, q['Z1'])]
        w = abs(q['A1'] - q['A0']); h = q['Z1'] - q['Z0']
        hpx = max(4, int(rows * fit))
        wpx = max(4, int(hpx * w / h))
        fimg = Image.open(q['png']).convert('RGB').resize((wpx, hpx), Image.LANCZOS)
        canvas.paste(fimg.resize((wpx + 2 * pad, hpx + 2 * pad), Image.NEAREST), (xcur, TEX - hpx - 2 * pad))
        canvas.paste(fimg, (xcur + pad, TEX - hpx - pad))
        u0, u1 = (xcur + pad) / TEX, (xcur + pad + wpx) / TEX
        v0, v1 = pad / TEX, (pad + hpx) / TEX
        vs = [bm.verts.new(c) for c in corners]
        uvs = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
        if sg * (vs[1].co - vs[0].co).cross(vs[3].co - vs[0].co)[n] < 0:  # wind it to face outwards
            vs, uvs = vs[::-1], uvs[::-1]
        qf = bm.faces.new(vs)
        for l, uv in zip(qf.loops, uvs):
            l[uvl].uv = uv
        xcur += wpx + 2 * pad
    bm.to_mesh(me); bm.free()
    tex_png = os.path.join(tmp, 'tex.png')
    canvas.save(tex_png)
    new = bpy.data.images.load(tex_png)
    for m in me.materials:
        for nd in m.node_tree.nodes:
            if nd.type == 'TEX_IMAGE':
                nd.image = new
me.update()

# 3. Feet at the origin, footprint centred, scaled.
zmin = lo[2]
feet = [v.co for v in me.vertices if v.co.z < zmin + 0.1 * (hi[2] - zmin)]
cx = (min(c.x for c in feet) + max(c.x for c in feet)) / 2
cy = (min(c.y for c in feet) + max(c.y for c in feet)) / 2
s = height / (hi[2] - zmin)
for v in me.vertices:
    v.co = mathutils.Vector(((v.co.x - cx) * s, (v.co.y - cy) * s, (v.co.z - zmin) * s))
me.update()
print('scale', round(s, 4), 'size', [round(max(v.co[k] for v in me.vertices) - min(v.co[k] for v in me.vertices), 3)
                                     for k in range(3)])

for img in bpy.data.images:
    if img.size[0] > 1024:
        img.scale(1024, 1024)
bpy.ops.export_scene.gltf(filepath=dst, export_format='GLB', export_image_format='JPEG', export_jpeg_quality=90,
                          export_yup=True, export_apply=True)
