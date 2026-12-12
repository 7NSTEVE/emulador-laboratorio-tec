"""Materiales PBR, mapeo UV planar, geometría base y utilidades GPU HIP para Blender 5.1."""
import bpy, math
from mathutils import Vector

def _load_font(path):
    try:
        return bpy.data.fonts.load(path, check_existing=True)
    except Exception:
        return None

FONT = _load_font("C:/Windows/Fonts/arial.ttf")
FONT_BOLD = _load_font("C:/Windows/Fonts/arialbd.ttf")

def _set(node, name, value):
    if name in node.inputs:
        node.inputs[name].default_value = value
        return True
    return False

def make_mat(name, color, rough=0.5, metallic=0.0, emission=None, emission_strength=0.0,
             noise_rough=False, bump=0.18, grain=520.0, smudge=0.0, coat=0.0,
             color_var=0.0, transmission=0.0, ior=1.48, wear_edges=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    _set(bsdf, "Base Color", (*color, 1.0))
    _set(bsdf, "Roughness", rough)
    _set(bsdf, "Metallic", metallic)
    _set(bsdf, "IOR", ior)
    if transmission > 0:
        _set(bsdf, "Transmission Weight", transmission)
    if coat:
        _set(bsdf, "Coat Weight", coat)
        _set(bsdf, "Coat Roughness", 0.14)
    if emission is not None:
        if not _set(bsdf, "Emission Color", (*emission, 1.0)):
            _set(bsdf, "Emission", (*emission, 1.0))
        _set(bsdf, "Emission Strength", emission_strength)
    if color_var > 0:
        nc = nt.nodes.new("ShaderNodeTexNoise")
        nc.inputs["Scale"].default_value = 6.5
        nc.inputs["Detail"].default_value = 3.0
        nc.inputs["Roughness"].default_value = 0.55
        mixc = nt.nodes.new("ShaderNodeMixRGB")
        mixc.blend_type = 'MULTIPLY'
        mixc.inputs[0].default_value = color_var
        mixc.inputs[1].default_value = (*color, 1.0)
        mixc.inputs[2].default_value = (color[0] * 0.78, color[1] * 0.76, color[2] * 0.72, 1.0)
        nt.links.new(nc.outputs["Fac"], mixc.inputs[0])
        nt.links.new(mixc.outputs["Color"], bsdf.inputs["Base Color"])
    if noise_rough:
        fine = nt.nodes.new("ShaderNodeTexNoise")
        fine.inputs["Scale"].default_value = grain
        fine.inputs["Detail"].default_value = 5.0
        fine.inputs["Roughness"].default_value = 0.60
        ramp = nt.nodes.new("ShaderNodeValToRGB")
        ramp.color_ramp.elements[0].position = 0.35
        ramp.color_ramp.elements[0].color = (max(0.02, rough * 0.85),) * 3 + (1.0,)
        ramp.color_ramp.elements[1].position = 0.68
        ramp.color_ramp.elements[1].color = (min(1.0, rough * 1.18),) * 3 + (1.0,)
        nt.links.new(fine.outputs["Fac"], ramp.inputs["Fac"])
        rough_out = ramp.outputs["Color"]
        if smudge > 0:
            nsm = nt.nodes.new("ShaderNodeTexNoise")
            nsm.inputs["Scale"].default_value = 8.0
            nsm.inputs["Detail"].default_value = 3.0
            nsm.inputs["Distortion"].default_value = 0.45
            rsm = nt.nodes.new("ShaderNodeValToRGB")
            rsm.color_ramp.elements[0].position = 0.32
            rsm.color_ramp.elements[0].color = (0.58,) * 3 + (1.0,)
            rsm.color_ramp.elements[1].position = 0.78
            rsm.color_ramp.elements[1].color = (1.0,) * 3 + (1.0,)
            nt.links.new(nsm.outputs["Fac"], rsm.inputs["Fac"])
            mixr = nt.nodes.new("ShaderNodeMixRGB")
            mixr.blend_type = 'MULTIPLY'
            mixr.inputs[0].default_value = smudge
            nt.links.new(ramp.outputs["Color"], mixr.inputs[1])
            nt.links.new(rsm.outputs["Color"], mixr.inputs[2])
            rough_out = mixr.outputs["Color"]
        nt.links.new(rough_out, bsdf.inputs["Roughness"])
        if bump > 0:
            bumpn = nt.nodes.new("ShaderNodeBump")
            bumpn.inputs["Strength"].default_value = bump
            bumpn.inputs["Distance"].default_value = 0.0009
            nt.links.new(fine.outputs["Fac"], bumpn.inputs["Height"])
            nt.links.new(bumpn.outputs["Normal"], bsdf.inputs["Normal"])
    if wear_edges > 0:
        # Desgaste localizado en bordes convexos (Pointiness): roce claro en aristas
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        ramp_e = nt.nodes.new("ShaderNodeValToRGB")
        ramp_e.color_ramp.elements[0].position = 0.55
        ramp_e.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
        ramp_e.color_ramp.elements[1].position = 0.85
        ramp_e.color_ramp.elements[1].color = (wear_edges,) * 3 + (1.0,)
        nt.links.new(geo.outputs["Pointiness"], ramp_e.inputs["Fac"])
        worn = tuple(min(1.0, c * 1.45 + 0.07) for c in color) + (1.0,)
        src_links = bsdf.inputs["Base Color"].links
        if src_links:
            src_sock = src_links[0].from_socket
        else:
            rgbn = nt.nodes.new("ShaderNodeRGB")
            rgbn.outputs[0].default_value = (*color, 1.0)
            src_sock = rgbn.outputs[0]
        mixe = nt.nodes.new("ShaderNodeMixRGB")
        mixe.blend_type = 'MIX'
        mixe.inputs[2].default_value = worn
        nt.links.new(ramp_e.outputs["Color"], mixe.inputs[0])
        nt.links.new(src_sock, mixe.inputs[1])
        nt.links.new(mixe.outputs["Color"], bsdf.inputs["Base Color"])
    return m

def textured_panel_mat(name, png_path, rough=0.44, bump=0.08, grain=750.0, smudge=0.22):
    """Material PBR de panel con serigrafía 4K en Albedo + micrograno plástico en Normal/Roughness."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(png_path), check_existing=True)
    tex.extension = 'EXTEND'
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    _set(bsdf, "Roughness", rough)
    _set(bsdf, "Coat Weight", 0.05)

    fine = nt.nodes.new("ShaderNodeTexNoise")
    fine.inputs["Scale"].default_value = grain
    fine.inputs["Detail"].default_value = 4.0
    fine.inputs["Roughness"].default_value = 0.58
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].position = 0.35
    ramp.color_ramp.elements[0].color = (rough * 0.85,) * 3 + (1.0,)
    ramp.color_ramp.elements[1].position = 0.70
    ramp.color_ramp.elements[1].color = (min(1.0, rough * 1.18),) * 3 + (1.0,)
    nt.links.new(fine.outputs["Fac"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Roughness"])

    bumpn = nt.nodes.new("ShaderNodeBump")
    bumpn.inputs["Strength"].default_value = bump
    bumpn.inputs["Distance"].default_value = 0.0006
    nt.links.new(fine.outputs["Fac"], bumpn.inputs["Height"])
    nt.links.new(bumpn.outputs["Normal"], bsdf.inputs["Normal"])
    return m

def glass_mat(name, rough=0.03, tint=(0.98, 0.99, 1.0), smudge=0.45):
    """Cristal LCD realista: transmisión limpia de la emisión + reflejo Fresnel de sala."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    mix = nt.nodes.new("ShaderNodeMixShader")
    tr = nt.nodes.new("ShaderNodeBsdfTransparent")
    tr.inputs["Color"].default_value = (*tint, 1.0)
    gl = nt.nodes.new("ShaderNodeBsdfGlossy")
    gl.inputs["Roughness"].default_value = rough
    gl.inputs["Color"].default_value = (1.0, 1.0, 1.0, 1.0)
    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.10
    ramp_f = nt.nodes.new("ShaderNodeValToRGB")
    ramp_f.color_ramp.elements[0].position = 0.0
    ramp_f.color_ramp.elements[0].color = (0.008, 0.008, 0.008, 1.0)  # s49/s53: esquinas foto med 29-37; reflejo rasante paso a paso
    ramp_f.color_ramp.elements[1].position = 1.0
    ramp_f.color_ramp.elements[1].color = (0.045, 0.045, 0.045, 1.0)
    nt.links.new(lw.outputs["Facing"], ramp_f.inputs["Fac"])
    nt.links.new(ramp_f.outputs["Color"], mix.inputs["Fac"])
    if smudge > 0:
        n = nt.nodes.new("ShaderNodeTexNoise")
        n.inputs["Scale"].default_value = 7.0
        n.inputs["Detail"].default_value = 3.0
        n.inputs["Distortion"].default_value = 0.5
        r = nt.nodes.new("ShaderNodeValToRGB")
        r.color_ramp.elements[0].position = 0.30
        # S47: smudge ahora escala el contraste de rugosidad (antes solo on/off)
        r.color_ramp.elements[0].color = (rough * (0.65 + 0.35 * smudge),) * 3 + (1.0,)
        r.color_ramp.elements[1].position = 0.82
        r.color_ramp.elements[1].color = (min(0.18, rough * (1.0 + 1.5 * smudge)),) * 3 + (1.0,)
        nt.links.new(n.outputs["Fac"], r.inputs["Fac"])
        nt.links.new(r.outputs["Color"], gl.inputs["Roughness"])
        # S50: arañazos (bandas ondeadas) y motas de polvo fino en la rugosidad.
        # Esquinas de foto: sigmaMAD 7.4-19.3; el ruido suave solo daba 1.5-4.5 (s49).
        wv = nt.nodes.new("ShaderNodeTexWave")
        wv.wave_type = 'BANDS'; wv.bands_direction = 'X'
        for _in_name, _val in (("Scale", 6.0), ("Distortion", 14.0), ("Detail", 2.0), ("Detail Scale", 1.0)):
            try:
                wv.inputs[_in_name].default_value = _val
            except Exception:
                pass
        rw = nt.nodes.new("ShaderNodeValToRGB")
        rw.color_ramp.elements[0].position = 0.72; rw.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
        rw.color_ramp.elements[1].position = 0.84
        _sv = min(0.40, rough * (1.5 + 2.0 * smudge)); rw.color_ramp.elements[1].color = (_sv,) * 3 + (1.0,)
        nt.links.new(wv.outputs["Fac"], rw.inputs["Fac"])
        fn = nt.nodes.new("ShaderNodeTexNoise")
        fn.inputs["Scale"].default_value = 55.0; fn.inputs["Detail"].default_value = 1.0
        rf = nt.nodes.new("ShaderNodeValToRGB")
        rf.color_ramp.elements[0].position = 0.78; rf.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
        rf.color_ramp.elements[1].position = 0.92
        _dv = min(0.32, rough * (1.2 + 1.6 * smudge)); rf.color_ramp.elements[1].color = (_dv,) * 3 + (1.0,)
        nt.links.new(fn.outputs["Fac"], rf.inputs["Fac"])
        mx1 = nt.nodes.new("ShaderNodeMath"); mx1.operation = 'MAXIMUM'
        nt.links.new(r.outputs["Color"], mx1.inputs[0]); nt.links.new(rw.outputs["Color"], mx1.inputs[1])
        mx2 = nt.nodes.new("ShaderNodeMath"); mx2.operation = 'MAXIMUM'
        nt.links.new(mx1.outputs["Value"], mx2.inputs[0]); nt.links.new(rf.outputs["Color"], mx2.inputs[1])
        nt.links.new(mx2.outputs["Value"], gl.inputs["Roughness"])
    nt.links.new(tr.outputs["BSDF"], mix.inputs[1])
    nt.links.new(gl.outputs["BSDF"], mix.inputs[2])
    nt.links.new(mix.outputs["Shader"], out.inputs["Surface"])
    return m

def dust_mat(name="polvo_superficie"):
    """Polvo acumulado: capa fina con alfa por ruido (parches tenues)."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.52, 0.50, 0.45, 1.0)
    bsdf.inputs["Roughness"].default_value = 1.0
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = 42.0
    noise.inputs["Detail"].default_value = 5.0
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].position = 0.60
    ramp.color_ramp.elements[0].color = (0, 0, 0, 1)
    ramp.color_ramp.elements[1].position = 0.90
    ramp.color_ramp.elements[1].color = (0.15, 0.15, 0.15, 1)
    nt.links.new(noise.outputs["Fac"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Alpha"])
    return m

def screen_mat(name, png_path, strength=1.55):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    _set(bsdf, "Base Color", (0.003, 0.004, 0.006, 1.0))
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(png_path), check_existing=True)
    if not _set(bsdf, "Emission Color", (0, 0, 0, 1)):
        pass
    try:
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])
    except KeyError:
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission"])
    _set(bsdf, "Emission Strength", strength)
    _set(bsdf, "Roughness", 0.18)
    return m

def finish(obj, mat=None, bevel=0.0):
    if mat:
        obj.data.materials.append(mat)
    if bevel > 0:
        mod = obj.modifiers.new("bev", 'BEVEL')
        mod.width = bevel
        mod.segments = 3
    return obj

def box(name, loc, dims, mat, bevel=0.0012, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=loc, rotation=rot)
    o = bpy.context.active_object
    o.name = name
    o.dimensions = dims
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(o, mat, bevel)

def front_panel_plate(name, cx, y, cz, w, h, depth, mat, bevel=0.0008):
    """Placa frontal con UV planas exactas en espacio local (-w/2..+w/2, -h/2..+h/2)."""
    o = box(name, (cx, y, cz), (w, depth, h), mat, bevel=bevel)
    me = o.data
    if not me.uv_layers:
        me.uv_layers.new(name="UVMap")
    uv = me.uv_layers.active.data
    hw, hh = max(1e-6, w * 0.5), max(1e-6, h * 0.5)
    for poly in me.polygons:
        for li in poly.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            uv[li].uv = ((co.x + hw) / (2.0 * hw), (co.z + hh) / (2.0 * hh))
    return o

def top_plate(name, cx, cy, z, w, d, h, mat, bevel=0.001):
    """Placa horizontal con UV planas exactas en espacio local (-w/2..+w/2, -d/2..+d/2)."""
    o = box(name, (cx, cy, z), (w, d, h), mat, bevel=bevel)
    me = o.data
    if not me.uv_layers:
        me.uv_layers.new(name="UVMap")
    uv = me.uv_layers.active.data
    hw, hd = max(1e-6, w * 0.5), max(1e-6, d * 0.5)
    for poly in me.polygons:
        for li in poly.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            uv[li].uv = ((co.x + hw) / (2.0 * hw), (co.y + hd) / (2.0 * hd))
    return o

def cyl_y(name, loc, r, depth, mat, verts=48, bevel=0.0):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=depth,
                                        location=loc, rotation=(math.pi / 2, 0, 0))
    o = bpy.context.active_object
    o.name = name
    return finish(o, mat, bevel)

def cyl_z(name, loc, r, depth, mat, verts=32, bevel=0.0):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=depth, location=loc)
    o = bpy.context.active_object
    o.name = name
    return finish(o, mat, bevel)

def text_decal(name, body, size, loc, mat, rot=(math.pi / 2, 0, 0), bold=False):
    """Leyenda plana sobre teclas (sin extrusión gruesa que arroje sombras falsas)."""
    cu = bpy.data.curves.new(name, 'FONT')
    cu.body = body
    cu.size = size
    cu.extrude = 0.0
    cu.align_x = 'CENTER'
    cu.align_y = 'CENTER'
    f = FONT_BOLD if bold else FONT
    if f:
        cu.font = f
    o = bpy.data.objects.new(name, cu)
    bpy.context.collection.objects.link(o)
    o.location = loc
    o.rotation_euler = rot
    if mat:
        cu.materials.append(mat)
    return o

def cable(name, pts, mat, radius=0.0017):
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions = '3D'
    cu.bevel_depth = radius
    cu.bevel_resolution = 4
    sp = cu.splines.new('BEZIER')
    sp.bezier_points.add(len(pts) - 1)
    for bp, co in zip(sp.bezier_points, pts):
        bp.co = co
        bp.handle_left_type = 'AUTO'
        bp.handle_right_type = 'AUTO'
    o = bpy.data.objects.new(name, cu)
    bpy.context.collection.objects.link(o)
    cu.materials.append(mat)
    return o

def fluted_knob(name, loc, r, depth, body_mat, cap_mat, mark_mat, fluting=64):
    """Perilla cónica suave con estriado fino, tapa central y línea indicadora."""
    piv = empty(name, loc)
    parts = []
    segs = max(48, fluting)
    k = cyl_y(name + "_cuerpo", loc, r, depth, body_mat, verts=segs, bevel=0.0007)
    for p in k.data.polygons:
        p.use_smooth = True
    zmin = min(v.co.z for v in k.data.vertices)
    zmax = max(v.co.z for v in k.data.vertices)
    amp = 0.012 if segs >= 48 else 0.020
    for v in k.data.vertices:
        t = (v.co.z - zmin) / max(1e-9, zmax - zmin)
        taper = 1.0 - 0.11 * t
        v.co.x *= taper
        v.co.y *= taper
        rr = math.hypot(v.co.x, v.co.y)
        if rr > 0.85 * r * taper:
            theta = math.atan2(v.co.y, v.co.x)
            s = 1.0 + amp * math.cos(fluting * theta)
            v.co.x *= s
            v.co.y *= s
    parts.append(k)
    cap = cyl_y(name + "_tapa", (loc[0], loc[1] - depth * 0.48, loc[2]), r * 0.64, 0.0022, cap_mat, verts=48, bevel=0.0004)
    parts.append(cap)
    notch = box(name + "_marca", (loc[0], loc[1] - depth * 0.54, loc[2] + r * 0.44),
                (0.0018, 0.0010, r * 0.46), mark_mat, bevel=0.0003)
    parts.append(notch)
    parent_children(piv, parts)
    return piv

def bnc_connector(name, loc, metal_mat, dark_mat):
    """Conector BNC metálico detallado: tuerca hexagonal, barril cromado, PTFE blanco, bayonetas y pin dorado."""
    ptfe_mat = bpy.data.materials.get("bnc_ptfe_white") or make_mat("bnc_ptfe_white", (0.92, 0.92, 0.90), 0.34)
    gold_mat = bpy.data.materials.get("bnc_gold_pin") or make_mat("bnc_gold_pin", (0.92, 0.72, 0.22), 0.18, metallic=1.0)
    parts = []
    parts.append(cyl_y(name + "_nut", (loc[0], loc[1] - 0.0015, loc[2]), 0.0086, 0.0030, metal_mat, verts=6))
    parts.append(cyl_y(name + "_washer", (loc[0], loc[1] - 0.0032, loc[2]), 0.0094, 0.0012, metal_mat, verts=36))
    parts.append(cyl_y(name + "_barrel", (loc[0], loc[1] - 0.0082, loc[2]), 0.0068, 0.0115, metal_mat, verts=40, bevel=0.0003))
    # Dos pines laterales de bayoneta reales
    for sx in (-1, 1):
        parts.append(box(f"{name}_bay{sx}", (loc[0] + sx * 0.0072, loc[1] - 0.0105, loc[2]),
                         (0.0016, 0.0018, 0.0018), metal_mat, bevel=0.0003))
    parts.append(cyl_y(name + "_ptfe", (loc[0], loc[1] - 0.0132, loc[2]), 0.0046, 0.0014, ptfe_mat, verts=28))
    parts.append(cyl_y(name + "_core", (loc[0], loc[1] - 0.0136, loc[2]), 0.0024, 0.0014, dark_mat, verts=20))
    parts.append(cyl_y(name + "_pin", (loc[0], loc[1] - 0.0140, loc[2]), 0.0012, 0.0020, gold_mat, verts=16))
    return parts

def parent_children(pivot, children):
    bpy.ops.object.select_all(action='DESELECT')
    for c in children:
        c.select_set(True)
    pivot.select_set(True)
    bpy.context.view_layer.objects.active = pivot
    bpy.ops.object.parent_set(type='OBJECT', keep_transform=True)

def empty(name, loc=(0, 0, 0)):
    o = bpy.data.objects.new(name, None)
    bpy.context.collection.objects.link(o)
    o.location = loc
    o.empty_display_size = 0.01
    return o

def look_at(obj, target):
    d = Vector(target) - obj.location
    obj.rotation_euler = d.to_track_quat('-Z', 'Y').to_euler()

def enable_gpu_cycles(scene, samples=96):
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.012
    scene.cycles.max_bounces = 8
    scene.cycles.diffuse_bounces = 4
    scene.cycles.glossy_bounces = 4
    scene.cycles.transmission_bounces = 6
    scene.cycles.transparent_max_bounces = 6
    scene.cycles.caustics_reflective = False
    scene.cycles.caustics_refractive = False
    scene.cycles.use_denoising = True
    try:
        scene.cycles.denoiser = 'OPENIMAGEDENOISE'
    except Exception:
        pass
    # Priorizar explícitamente AMD Radeon RX 9060 XT (HIP GPU)
    try:
        prefs = bpy.context.preferences.addons['cycles'].preferences
        prefs.compute_device_type = 'HIP'
        prefs.refresh_devices()
        hip_used = False
        for d in prefs.devices:
            d.use = (d.type == 'HIP')
            if d.use:
                hip_used = True
        scene.cycles.device = 'GPU' if hip_used else 'CPU'
        print("CYCLES_DEVICE:", scene.cycles.device, "HIP:", hip_used)
    except Exception as ex:
        print("CYCLES_GPU_FALLBACK:", ex)
        scene.cycles.device = 'CPU'
