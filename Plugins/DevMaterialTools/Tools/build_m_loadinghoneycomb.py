"""
Honeycomb -> MF_SdHexagon2D + M_LoadingHoneycomb (Material Domain = UI, Translucent)

中央の六角形とその周りの 6 個がハニカムに並び、12 時から時計回りに 1 個ずつ少し大きめに弾んで現れ(中央が最後)、
全部そろうと同じ順に縮んで消えるロードアイコン(1 色)。デザインは 2026-12-06 の 1.2.0 向けスピナー案の 8 番(ユーザーが採用)。
WebGL2 のスケッチ(Saved/Spinners12Harness/harness.html)で全 7 個を毎ピクセル評価した版と比べてから組んだ。
六角形は iq の sdHexagon(上下が平らな向き、R は中心から辺までの距離)で、MF_SdHexagon2D として同じスクリプトが作る。
clamp(x, 0, 1) は Saturate で書く。

  p     = MF_SpinnerCoords.P                        (中心 (0,0)、y 上向き、短辺が -1..1。非正方形でも中央に収まる)
  aa    = MF_SpinnerCoords.PixelSize                (1 ピクセルを p 単位で)
  六角格子の最寄りの中心(格子の間隔 = Radius、隣は 30° / 90° / 150° ... の向き):
    cell = Radius * (sqrt(3), 1),  g = p / cell
    cA   = floor(g + 0.5) * cell                    (長方形格子)
    cB   = (floor(g) + 0.5) * cell                  (半セルずらした長方形格子)
    c    = lerp(cA, cB, step(|p - cB|^2, |p - cA|^2))   (近いほう = 六角格子の最寄りの中心)
  rc    = length(c)
  inF   = step(rc, 1.3 * Radius)                    (中央と周りの 6 個だけ。次の輪は sqrt(3) * Radius)
  isC   = step(rc, 0.5 * Radius)                    (中央のセル)
  idx   = lerp(floor(fract(atan2(c.x, c.y + isC) / TAU) * 6 + 0.5), 6, isC)
                                                    (12 時から時計回りに 0..5、中央は 6。+ isC で atan2(0, 0) を避ける)
  時間:
    u     = fract(Time * Speed)                     (Speed は 1 秒あたりのサイクル数)
    start = idx * Stagger
    xin   = saturate((u - start) / PopFraction)
    xout  = saturate((u - 0.5 - start) / PopFraction)
    grow  = 1 + (xin - 1)^2 * (xin * (Overshoot + 1) - 1)   (ease-out-back = 1 + (o+1) y^3 + o y^2, y = xin - 1)
    sc    = max(grow * (1 - smoothstep(0, 1, xout)), 0) * inF
  d     = sdHexagon(p - c, (HalfSize - CornerRadius) * sc) - CornerRadius * sc   (MF_SdHexagon2D、角を丸める)
  fade  = saturate(2 * HalfSize * sc / aa)          (幅が 1 ピクセル未満の六角形は、幅に比例して薄くする)
  mask  = saturate(0.5 - d / aa) * fade

  各ピクセルは自分のセルの六角形だけを描く。六角格子のセルは辺までの距離が Radius / 2 の六角形なので、
  HalfSize * grow の山(Overshoot 1.7 で 1.0998 倍)+ 半ピクセルが Radius / 2 に収まる間は全 7 個の max と同じ
  (デフォルトでは 0.2475 < 0.27、短辺 48 px 以上で一致。24〜40 px では弾む瞬間に縁が少し欠ける)。
  デフォルトの外寸: 周りの六角形の角が弾む山で 0.794(材質契約の基準円 0.8)。
  デフォルトのタイミング: 7 個そろうのが u = 0.469、消えきるのが 0.969。

  出力: FinalColor(Emissive) = PrimaryColor.rgb * VertexColor.rgb、
        Opacity = mask * PrimaryColor.a * VertexColor.a(UMG の ColorAndOpacity / RenderOpacity / フェードが乗る)。

  ScalarParameter / VectorParameter はグループ Appearance / Shape / Motion(PARAM_GROUPS、表示順は GROUP_ORDER)。
  ローカル変数 -> Named Reroute Declaration、再利用箇所 -> Usage。2 箇所以上で使うパラメータも Declaration 化。

実行例:
  python Tools/ue_exec.py Plugins/DevMaterialTools/Tools/build_m_loadinghoneycomb.py
"""
import unreal

# Commandlets start before the asset registry finishes its initial scan. Without a synchronous scan,
# does_asset_exist() misses existing assets and create_asset() opens an overwrite dialog (crashes headless).
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/LoadingFX"], True)

ASSET_PATH = "/LoadingFX/Materials"
ASSET_NAME = "M_LoadingHoneycomb"
MF_NAME = "MF_SdHexagon2D"
FULL_PATH = f"{ASSET_PATH}/{ASSET_NAME}"
MF_PATH = "/LoadingFX/MaterialFunctions"
MF_FULL_PATH = f"{MF_PATH}/{MF_NAME}"
MF_COORDS_PATH = "/LoadingFX/MaterialFunctions/MF_SpinnerCoords"
TAU = 6.28318530718
# Parameter groups: sections in the material instance editor, in this order (Input only on determinate materials)
GROUP_ORDER = ["Input", "Appearance", "Shape", "Motion"]
PARAM_GROUPS = {  # every parameter of this material -> its group
    "PrimaryColor": "Appearance",
    "Radius": "Shape",
    "HalfSize": "Shape",
    "CornerRadius": "Shape",
    "Speed": "Motion",
    "Stagger": "Motion",
    "PopFraction": "Motion",
    "Overshoot": "Motion",
}

mel = unreal.MaterialEditingLibrary
lib = unreal.EditorAssetLibrary
smt = unreal.DevMaterialTools
tools = unreal.AssetToolsHelpers.get_asset_tools()

C_UV  = unreal.LinearColor(1.0, 0.6, 0.1, 1.0)   # coordinates / grid = orange
C_SDF = unreal.LinearColor(0.6, 1.0, 0.2, 1.0)   # SDF / AA = green
C_TM  = unreal.LinearColor(0.3, 0.8, 1.0, 1.0)   # time / scale = light blue
C_SC  = unreal.LinearColor(0.7, 0.7, 0.7, 1.0)   # params / MF inputs = gray
C_COL = unreal.LinearColor(1.0, 1.0, 1.0, 1.0)   # coverage / output = white

mf_coords = unreal.load_asset(MF_COORDS_PATH)
assert mf_coords, f"required Material Function not found: {MF_COORDS_PATH}"

# The material references the MF, so delete it first.
for path in (FULL_PATH, MF_FULL_PATH):
    if lib.does_asset_exist(path):
        lib.delete_asset(path)

results = []
def _connect(frm, out_name, to, in_name):
    ok = mel.connect_material_expressions(frm, out_name, to, in_name)
    if not ok:
        print(f"[TEST] FAILED connect: {frm.get_class().get_name()}('{out_name}') -> "
              f"{to.get_class().get_name()}('{in_name}')")
    results.append(ok)
    return ok

def vec4(x, y, z, w):
    v = unreal.Vector4f()
    v.set_editor_properties({"x": x, "y": y, "z": z, "w": w})
    return v

def mask_x(new, x, y):
    return new(unreal.MaterialExpressionComponentMask, x, y, r=True, g=False, b=False, a=False)

def mask_y(new, x, y):
    return new(unreal.MaterialExpressionComponentMask, x, y, r=False, g=True, b=False, a=False)

# ============================================================
#  MF_SdHexagon2D  (iq's sdHexagon)
#    float sdHexagon(in vec2 p, in float r) {
#        const vec3 k = vec3(-0.866025404, 0.5, 0.577350269);
#        p = abs(p);
#        p -= 2.0 * min(dot(k.xy, p), 0.0) * k.xy;
#        p -= vec2(clamp(p.x, -k.z * r, k.z * r), r);
#        return length(p) * sign(p.y);
#    }
# ============================================================
fn = tools.create_asset(MF_NAME, MF_PATH, unreal.MaterialFunction, unreal.MaterialFunctionFactoryNew())
fn.set_editor_property("description",
    "Hexagon SDF with flat top and bottom edges (iq's sdHexagon). P = point relative to the center, "
    "R = distance from the center to the middle of an edge. Negative inside, positive outside. "
    "For rounded corners pass R - r and subtract r from the result.")
fn.set_editor_property("expose_to_library", True)

def fnode(cls, x, y, **props):
    n = mel.create_material_expression_in_function(fn, cls, x, y)
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n

fdecls = {}
def fdecl(name, src, x, y, color):
    dcl = fnode(unreal.MaterialExpressionNamedRerouteDeclaration, x, y, name=name, node_color=color)
    _connect(src, "", dcl, "")
    fdecls[name] = dcl
    return dcl

def fuse(name, x, y):
    return smt.create_named_reroute_usage_in_function(fn, fdecls[name], x, y)

def finput(name, itype, sort, preview, x, y):
    n = fnode(unreal.MaterialExpressionFunctionInput, x, y,
              input_name=name, input_type=itype, sort_priority=sort, preview_value=preview)
    fdecl(name, n, x + 200, y, C_SC)
    return n

finput("P", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR2, 0, vec4(0.0, 0.0, 0.0, 0.0), -1600, -200)
finput("R", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, 1, vec4(0.5, 0.0, 0.0, 0.0), -1600, 200)

# q = abs(P);  q -= 2 * min(dot(k.xy, q), 0) * k.xy   (fold onto one sector: one edge is left to measure)
p_fu = fuse("P", -1150, -250)
abs_p = fnode(unreal.MaterialExpressionAbs, -1000, -250)
_connect(p_fu, "", abs_p, "")
kxy_c = fnode(unreal.MaterialExpressionConstant2Vector, -1150, -100, r=-0.866025404, g=0.5)
k_dot = fnode(unreal.MaterialExpressionDotProduct, -850, -200)
_connect(kxy_c, "", k_dot, "A")
_connect(abs_p, "", k_dot, "B")
k_min = fnode(unreal.MaterialExpressionMin, -700, -200, const_b=0.0)
_connect(k_dot, "", k_min, "A")
k_twice = fnode(unreal.MaterialExpressionMultiply, -550, -200, const_b=2.0)
_connect(k_min, "", k_twice, "A")
refl = fnode(unreal.MaterialExpressionMultiply, -400, -150)
_connect(kxy_c, "", refl, "A")
_connect(k_twice, "", refl, "B")
q_sub = fnode(unreal.MaterialExpressionSubtract, -250, -250)
_connect(abs_p, "", q_sub, "A")
_connect(refl, "", q_sub, "B")
fdecl("q", q_sub, -100, -250, C_SDF)

# kr = k.z * R;  d = q - (clamp(q.x, -kr, kr), R)
r_fu1 = fuse("R", -1150, 150)
kr_v = fnode(unreal.MaterialExpressionMultiply, -1000, 150, const_b=0.577350269)
_connect(r_fu1, "", kr_v, "A")
fdecl("kr", kr_v, -850, 150, C_SC)
q_fu1 = fuse("q", 50, -50)
q_x = mask_x(fnode, 200, -50)
_connect(q_fu1, "", q_x, "")
kr_fu1 = fuse("kr", 50, 50)
kr_neg = fnode(unreal.MaterialExpressionMultiply, 200, 50, const_b=-1.0)
_connect(kr_fu1, "", kr_neg, "A")
kr_fu2 = fuse("kr", 200, 150)
x_cl = fnode(unreal.MaterialExpressionClamp, 350, 0)
_connect(q_x, "", x_cl, "")   # the main pin of Clamp is unnamed (GetShortenPinName drops "Input")
_connect(kr_neg, "", x_cl, "Min")
_connect(kr_fu2, "", x_cl, "Max")
r_fu2 = fuse("R", 350, 150)
edge_pt = fnode(unreal.MaterialExpressionAppendVector, 500, 50)
_connect(x_cl, "", edge_pt, "A")
_connect(r_fu2, "", edge_pt, "B")
q_fu2 = fuse("q", 500, -100)
d_sub = fnode(unreal.MaterialExpressionSubtract, 650, -50)
_connect(q_fu2, "", d_sub, "A")
_connect(edge_pt, "", d_sub, "B")
fdecl("d", d_sub, 800, -50, C_SDF)

# Result = length(d) * sign(d.y)
d_fu1 = fuse("d", 950, -150)
d_len = fnode(unreal.MaterialExpressionLength, 1100, -150)
_connect(d_fu1, "", d_len, "")
d_fu2 = fuse("d", 950, 0)
d_y = mask_y(fnode, 1100, 0)
_connect(d_fu2, "", d_y, "")
d_sign = fnode(unreal.MaterialExpressionSign, 1250, 0)
_connect(d_y, "", d_sign, "")
res_n = fnode(unreal.MaterialExpressionMultiply, 1400, -100)
_connect(d_len, "", res_n, "A")
_connect(d_sign, "", res_n, "B")
f_out = fnode(unreal.MaterialExpressionFunctionOutput, 1550, -100, output_name="Result")
_connect(res_n, "", f_out, "")

smt.create_comment_in_function(
    fn, "sdHexagon (iq)\n"
        "R is the distance from the center to the middle of an edge. Folding by symmetry leaves one edge, the top "
        "one, to measure; the sign of d.y says which side of it P is on.",
    -1650, -420, 3400, 760, C_SDF)

mel.update_material_function(fn)
mf_saved = lib.save_asset(MF_FULL_PATH)
print(f"[TEST] Saved: {MF_FULL_PATH} -> {mf_saved}")

# ============================================================
#  M_LoadingHoneycomb
# ============================================================
mat = tools.create_asset(ASSET_NAME, ASSET_PATH, unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("material_domain", unreal.MaterialDomain.MD_UI)
mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
print(f"[TEST] Created material: {FULL_PATH} (UI / Translucent)")

def expr(cls, x, y, **props):
    n = mel.create_material_expression(mat, cls, x, y)
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n

decls = {}
def make_decl(name, src, x, y, color, out_name=""):
    dcl = expr(unreal.MaterialExpressionNamedRerouteDeclaration, x, y, name=name, node_color=color)
    _connect(src, out_name, dcl, "")
    decls[name] = dcl
    return dcl

def use(name, x, y):
    return smt.create_named_reroute_usage(mat, decls[name], x, y)

def scalar_param(name, default, sort, desc, x, y):
    return expr(unreal.MaterialExpressionScalarParameter, x, y,
                parameter_name=name, default_value=default, group=PARAM_GROUPS[name],
                sort_priority=sort, desc=desc)

def binary(cls, a, b, x, y):
    n = expr(cls, x, y)
    _connect(a, "", n, "A")
    _connect(b, "", n, "B")
    return n

def unary(cls, a, x, y, **props):
    n = expr(cls, x, y, **props)
    _connect(a, "", n, "")
    return n

def step(edge, value, x, y):
    """GLSL step(edge, value) = value >= edge ? 1 : 0 (the Step node's Y is the edge, X the value)."""
    n = expr(unreal.MaterialExpressionStep, x, y)
    _connect(edge, "", n, "Y")
    _connect(value, "", n, "X")
    return n

mf_hex = fn

# ---- p = MF_SpinnerCoords.P, aa = MF_SpinnerCoords.PixelSize  (centered, y-up, shorter side = -1..1) ----
coords = expr(unreal.MaterialExpressionMaterialFunctionCall, -4250, -1250, material_function=mf_coords)
make_decl("p", coords, -3950, -1300, C_UV, "P")
make_decl("aa", coords, -3950, -1180, C_SDF, "PixelSize")

# ---- Shape parameters ----
radius_p = scalar_param("Radius", 0.54, 0,
                        "Distance from the center hexagon to the middle of each outer one (half the shorter widget "
                        "side = 1.0)", -4250, -450)
make_decl("Radius", radius_p, -3950, -450, C_SC)
half_p = scalar_param("HalfSize", 0.225, 1,
                      "Distance from a hexagon's center to the middle of its edges, at rest", -4250, -320)
make_decl("HalfSize", half_p, -3950, -320, C_SC)
corner_p = scalar_param("CornerRadius", 0.04, 2, "Corner radius of the hexagons", -4250, -190)
make_decl("CornerRadius", corner_p, -3950, -190, C_SC)

# ---- Nearest hexagonal grid center: the nearer of two rectangular grids, offset by half a cell ----
rad_u1 = use("Radius", -3600, -1250)
cellk_c = expr(unreal.MaterialExpressionConstant2Vector, -3600, -1150, r=1.7320508, g=1.0)
cell_v = binary(unreal.MaterialExpressionMultiply, cellk_c, rad_u1, -3450, -1200)
make_decl("cell", cell_v, -3300, -1200, C_UV)
p_u1 = use("p", -3600, -1000)
cell_u1 = use("cell", -3600, -900)
g_v = binary(unreal.MaterialExpressionDivide, p_u1, cell_u1, -3450, -950)
make_decl("g", g_v, -3300, -950, C_UV)
# cA = floor(g + 0.5) * cell
g_u1 = use("g", -3150, -1250)
ga_v = expr(unreal.MaterialExpressionAdd, -3000, -1250, const_b=0.5)
_connect(g_u1, "", ga_v, "A")
ga_fl = unary(unreal.MaterialExpressionFloor, ga_v, -2850, -1250)
cell_u2 = use("cell", -2850, -1150)
ca_v = binary(unreal.MaterialExpressionMultiply, ga_fl, cell_u2, -2700, -1200)
make_decl("cA", ca_v, -2550, -1200, C_UV)
# cB = (floor(g) + 0.5) * cell
g_u2 = use("g", -3150, -950)
gb_fl = unary(unreal.MaterialExpressionFloor, g_u2, -3000, -950)
gb_v = expr(unreal.MaterialExpressionAdd, -2850, -950, const_b=0.5)
_connect(gb_fl, "", gb_v, "A")
cell_u3 = use("cell", -2850, -850)
cb_v = binary(unreal.MaterialExpressionMultiply, gb_v, cell_u3, -2700, -900)
make_decl("cB", cb_v, -2550, -900, C_UV)
# c = lerp(cA, cB, step(|p - cB|^2, |p - cA|^2))
p_u2 = use("p", -2400, -1250)
ca_u1 = use("cA", -2400, -1150)
da_v = binary(unreal.MaterialExpressionSubtract, p_u2, ca_u1, -2250, -1200)
da2_v = binary(unreal.MaterialExpressionDotProduct, da_v, da_v, -2100, -1200)
p_u3 = use("p", -2400, -950)
cb_u1 = use("cB", -2400, -850)
db_v = binary(unreal.MaterialExpressionSubtract, p_u3, cb_u1, -2250, -900)
db2_v = binary(unreal.MaterialExpressionDotProduct, db_v, db_v, -2100, -900)
pick_v = step(db2_v, da2_v, -1950, -1050)   # 1 when cB is nearer
ca_u2 = use("cA", -1950, -750)
cb_u2 = use("cB", -1950, -650)
c_v = expr(unreal.MaterialExpressionLinearInterpolate, -1800, -720)
_connect(ca_u2, "", c_v, "A")
_connect(cb_u2, "", c_v, "B")
_connect(pick_v, "", c_v, "Alpha")
make_decl("c", c_v, -1650, -720, C_UV)

# ---- rc = length(c);  inF = step(rc, 1.3 * Radius);  isC = step(rc, 0.5 * Radius) ----
c_u1 = use("c", -1300, -1250)
rc_v = unary(unreal.MaterialExpressionLength, c_u1, -1150, -1250)
make_decl("rc", rc_v, -1000, -1250, C_UV)
rad_u2 = use("Radius", -1300, -1100)
r13_v = expr(unreal.MaterialExpressionMultiply, -1150, -1100, const_b=1.3)
_connect(rad_u2, "", r13_v, "A")
rc_u1 = use("rc", -1000, -1130)
inf_v = step(rc_u1, r13_v, -850, -1110)
make_decl("inF", inf_v, -700, -1110, C_SC)
rad_u3 = use("Radius", -1300, -950)
r05_v = expr(unreal.MaterialExpressionMultiply, -1150, -950, const_b=0.5)
_connect(rad_u3, "", r05_v, "A")
rc_u2 = use("rc", -1000, -980)
isc_v = step(rc_u2, r05_v, -850, -960)
make_decl("isC", isc_v, -700, -960, C_SC)

# ---- idx = lerp(floor(fract(atan2(c.x, c.y + isC) / TAU) * 6 + 0.5), 6, isC) ----
c_u2 = use("c", -550, -1250)
c_x = mask_x(expr, -400, -1280)
_connect(c_u2, "", c_x, "")
c_y = mask_y(expr, -400, -1150)
_connect(c_u2, "", c_y, "")
isc_u1 = use("isC", -400, -1030)
cy_safe = binary(unreal.MaterialExpressionAdd, c_y, isc_u1, -250, -1100)
a_atan = expr(unreal.MaterialExpressionArctangent2, -100, -1200)   # atan2(Y, X) = GLSL atan(y, x)
_connect(c_x, "", a_atan, "Y")
_connect(cy_safe, "", a_atan, "X")
a_turn = expr(unreal.MaterialExpressionMultiply, 50, -1200, const_b=1.0 / TAU)
_connect(a_atan, "", a_turn, "A")
a_frac = unary(unreal.MaterialExpressionFrac, a_turn, 200, -1200)
k_six = expr(unreal.MaterialExpressionMultiply, 350, -1200, const_b=6.0)
_connect(a_frac, "", k_six, "A")
k_half = expr(unreal.MaterialExpressionAdd, 500, -1200, const_b=0.5)
_connect(k_six, "", k_half, "A")
k_fl = unary(unreal.MaterialExpressionFloor, k_half, -100, -900)
isc_u2 = use("isC", -100, -800)
idx_v = expr(unreal.MaterialExpressionLinearInterpolate, 50, -870, const_b=6.0)
_connect(k_fl, "", idx_v, "A")
_connect(isc_u2, "", idx_v, "Alpha")

# ---- u = fract(Time * Speed);  start = idx * Stagger ----
time_n = expr(unreal.MaterialExpressionTime, -4250, 400)
# Ignore Pause -> View.RealTime (FPlatformTime at draw time). The default GameTime is FApp::CurrentTime,
# which only the game thread advances, so it freezes during blocking loads even while MoviePlayer keeps drawing.
time_n.set_editor_property("ignore_pause", True)
speed_p = scalar_param("Speed", 0.42, 0, "Cycles per second (all hexagons pop in, then drain)", -4250, 520)
t_speed = binary(unreal.MaterialExpressionMultiply, time_n, speed_p, -4000, 450)
u_frac = unary(unreal.MaterialExpressionFrac, t_speed, -3850, 450)
make_decl("u", u_frac, -3700, 450, C_TM)
stagger_p = scalar_param("Stagger", 0.0625, 1, "Delay from one hexagon to the next, as a fraction of a cycle",
                         -4250, 700)
start_v = binary(unreal.MaterialExpressionMultiply, idx_v, stagger_p, -4000, 720)
make_decl("start", start_v, -3850, 720, C_TM)
pf_p = scalar_param("PopFraction", 0.094, 2, "Time a hexagon takes to pop in or to shrink away, as a fraction "
                    "of a cycle", -4250, 900)
make_decl("PopFraction", pf_p, -3950, 900, C_TM)

# ---- xin = saturate((u - start) / PopFraction);  xout = saturate((u - 0.5 - start) / PopFraction) ----
u_u1 = use("u", -3550, 400)
start_u1 = use("start", -3550, 500)
in_sub = binary(unreal.MaterialExpressionSubtract, u_u1, start_u1, -3400, 450)
pf_u1 = use("PopFraction", -3400, 550)
in_div = binary(unreal.MaterialExpressionDivide, in_sub, pf_u1, -3250, 480)
xin_v = unary(unreal.MaterialExpressionSaturate, in_div, -3100, 480)
make_decl("xin", xin_v, -2950, 480, C_TM)
u_u2 = use("u", -3550, 800)
u_half = expr(unreal.MaterialExpressionSubtract, -3400, 800, const_b=0.5)
_connect(u_u2, "", u_half, "A")
start_u2 = use("start", -3400, 900)
out_sub = binary(unreal.MaterialExpressionSubtract, u_half, start_u2, -3250, 850)
pf_u2 = use("PopFraction", -3250, 950)
out_div = binary(unreal.MaterialExpressionDivide, out_sub, pf_u2, -3100, 880)
xout_v = unary(unreal.MaterialExpressionSaturate, out_div, -2950, 880)

# ---- grow = 1 + (xin - 1)^2 * (xin * (Overshoot + 1) - 1)  (ease-out-back) ----
xin_u1 = use("xin", -2700, 350)
y_v = expr(unreal.MaterialExpressionSubtract, -2550, 350, const_b=1.0)
_connect(xin_u1, "", y_v, "A")
y2_v = binary(unreal.MaterialExpressionMultiply, y_v, y_v, -2400, 350)
over_p = scalar_param("Overshoot", 1.7, 3, "How far a hexagon overshoots as it pops in (0 = none; 1.7 = 10 % larger "
                      "at the peak)", -2850, 650)
over1_v = expr(unreal.MaterialExpressionAdd, -2550, 650, const_b=1.0)
_connect(over_p, "", over1_v, "A")
xin_u2 = use("xin", -2700, 520)
xo_v = binary(unreal.MaterialExpressionMultiply, xin_u2, over1_v, -2400, 560)
inner_v = expr(unreal.MaterialExpressionSubtract, -2250, 560, const_b=1.0)
_connect(xo_v, "", inner_v, "A")
bo_v = binary(unreal.MaterialExpressionMultiply, y2_v, inner_v, -2100, 450)
grow_v = expr(unreal.MaterialExpressionAdd, -1950, 450, const_b=1.0)
_connect(bo_v, "", grow_v, "A")

# ---- sc = max(grow * (1 - smoothstep(0, 1, xout)), 0) * inF ----
out_ss = expr(unreal.MaterialExpressionSmoothStep, -2700, 880, const_min=0.0, const_max=1.0)
_connect(xout_v, "", out_ss, "Value")
shrink_v = unary(unreal.MaterialExpressionOneMinus, out_ss, -2550, 880)
gs_v = binary(unreal.MaterialExpressionMultiply, grow_v, shrink_v, -1800, 600)
gs_max = expr(unreal.MaterialExpressionMax, -1650, 600, const_b=0.0)
_connect(gs_v, "", gs_max, "A")
inf_u1 = use("inF", -1650, 720)
sc_v = binary(unreal.MaterialExpressionMultiply, gs_max, inf_u1, -1500, 650)
make_decl("sc", sc_v, -1350, 650, C_TM)

# ---- d = sdHexagon(p - c, (HalfSize - CornerRadius) * sc) - CornerRadius * sc ----
p_u4 = use("p", -1050, -100)
c_u4 = use("c", -1050, 0)
local_v = binary(unreal.MaterialExpressionSubtract, p_u4, c_u4, -900, -50)
half_u1 = use("HalfSize", -1050, 150)
corner_u1 = use("CornerRadius", -1050, 250)
hc_v = binary(unreal.MaterialExpressionSubtract, half_u1, corner_u1, -900, 200)
sc_u1 = use("sc", -900, 300)
hr_v = binary(unreal.MaterialExpressionMultiply, hc_v, sc_u1, -750, 250)
hex_call = expr(unreal.MaterialExpressionMaterialFunctionCall, -600, 50, material_function=mf_hex)
_connect(local_v, "", hex_call, "P")
_connect(hr_v, "", hex_call, "R")
corner_u2 = use("CornerRadius", -600, 300)
sc_u2 = use("sc", -600, 400)
cs_v = binary(unreal.MaterialExpressionMultiply, corner_u2, sc_u2, -450, 350)
d_v = binary(unreal.MaterialExpressionSubtract, hex_call, cs_v, -300, 100)

# ---- mask = saturate(0.5 - d / aa) * saturate(2 * HalfSize * sc / aa) ----
aa_u1 = use("aa", -150, 200)
d_div = binary(unreal.MaterialExpressionDivide, d_v, aa_u1, -150, 100)
d_half = expr(unreal.MaterialExpressionSubtract, 0, 100, const_a=0.5)
_connect(d_div, "", d_half, "B")
cov_v = unary(unreal.MaterialExpressionSaturate, d_half, 150, 100)
half_u2 = use("HalfSize", -150, 500)
sc_u3 = use("sc", -150, 600)
hs_v = binary(unreal.MaterialExpressionMultiply, half_u2, sc_u3, 0, 550)
hs2_v = expr(unreal.MaterialExpressionMultiply, 150, 550, const_b=2.0)
_connect(hs_v, "", hs2_v, "A")
aa_u2 = use("aa", 150, 650)
fade_div = binary(unreal.MaterialExpressionDivide, hs2_v, aa_u2, 300, 580)
fade_v = unary(unreal.MaterialExpressionSaturate, fade_div, 450, 580)
mask_v = binary(unreal.MaterialExpressionMultiply, cov_v, fade_v, 700, 200)
make_decl("mask", mask_v, 850, 200, C_COL)

# ---- Output: FinalColor = PrimaryColor.rgb * VertexColor.rgb, Opacity = mask * PrimaryColor.a * VertexColor.a ----
primary_p = expr(unreal.MaterialExpressionVectorParameter, 1050, 0,
                 parameter_name="PrimaryColor", default_value=unreal.LinearColor(1.0, 1.0, 1.0, 1.0),
                 group=PARAM_GROUPS["PrimaryColor"], sort_priority=0,
                 desc="Color of the hexagons (alpha scales the opacity)")
vcolor = expr(unreal.MaterialExpressionVertexColor, 1050, 250)
emissive = binary(unreal.MaterialExpressionMultiply, primary_p, vcolor, 1300, 50)
results.append(mel.connect_material_property(emissive, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR))
mask_u1 = use("mask", 1050, 450)
cov_a = expr(unreal.MaterialExpressionMultiply, 1300, 400)
_connect(mask_u1, "", cov_a, "A")
_connect(primary_p, "A", cov_a, "B")
opacity = expr(unreal.MaterialExpressionMultiply, 1450, 350)
_connect(cov_a, "", opacity, "A")
_connect(vcolor, "A", opacity, "B")
results.append(mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY))

smt.set_material_root_position(mat, 1700, 100)

# ---- Comments (English) ----
smt.create_comment_in_material(
    mat, "Defaults: the outer corners reach 0.794 at the overshoot's peak. A hexagon is drawn only in its own "
         "cell, so keep HalfSize * 1.1 below Radius / 2.",
    -4300, -700, 650, 650, C_SC)
smt.create_comment_in_material(
    mat, "Hexagonal grid\n"
         "The nearer of two rectangular grids, one offset by half a cell, gives the nearest center of a "
         "hexagonal grid. Each pixel draws only the hexagon of its own cell.",
    -3650, -1460, 2250, 1000, C_UV)
smt.create_comment_in_material(
    mat, "Order\n"
         "Outer hexagons count clockwise from 12 o'clock and the center comes last; cells further out are "
         "hidden. Adding isC to X keeps atan2 off (0, 0) in the center cell.",
    -1350, -1460, 2050, 800, C_UV)
smt.create_comment_in_material(
    mat, "Pop and drain\n"
         "Each hexagon pops in with an ease-out-back overshoot and shrinks away half a cycle later, in the same "
         "order.\n"
         "Time has Ignore Pause on (real time), so the hexagons keep moving while the game thread is blocked.",
    -4300, 160, 3200, 1000, C_TM)
smt.create_comment_in_material(
    mat, "A hexagon narrower than a pixel fades out: anti-aliasing would draw it at half coverage.",
    -200, 380, 850, 400, C_SDF)

used_groups = [g for g in GROUP_ORDER if g in PARAM_GROUPS.values()]
smt.set_parameter_group_sort_priorities(mat, used_groups, list(range(len(used_groups))))

mel.recompile_material(mat)
saved = lib.save_asset(FULL_PATH)
print(f"[TEST] Saved: {FULL_PATH} -> {saved}")

# ---- Verification ----
def audit(exprs):
    decl_names, usage_count, params, param_groups, mf_calls = [], {}, [], {}, 0
    for e in exprs:
        if isinstance(e, unreal.MaterialExpressionNamedRerouteDeclaration):
            decl_names.append(str(e.get_editor_property("name")))
        elif isinstance(e, unreal.MaterialExpressionNamedRerouteUsage):
            nm = smt.get_named_reroute_usage_display_name(e)
            usage_count[nm] = usage_count.get(nm, 0) + 1
        elif isinstance(e, (unreal.MaterialExpressionScalarParameter,
                            unreal.MaterialExpressionVectorParameter)):
            name = str(e.get_editor_property("parameter_name"))
            params.append(name)
            param_groups[name] = str(e.get_editor_property("group"))
        elif isinstance(e, unreal.MaterialExpressionMaterialFunctionCall):
            mf_calls += 1
    return sorted(decl_names), dict(sorted(usage_count.items())), sorted(params), param_groups, mf_calls

f_decls, f_usages, _, _, _ = audit(smt.get_material_function_expressions(fn))
print(f"[TEST] {MF_NAME} decls: {f_decls}")
print(f"[TEST] {MF_NAME} usages: {f_usages}")
mf_ok = (f_decls == ["P", "R", "d", "kr", "q"]
         and f_usages == {"P": 1, "R": 2, "d": 2, "kr": 2, "q": 2}
         and len(smt.get_function_comment_texts(fn)) == 1
         and mf_saved)

m_decls, m_usages, m_params, m_groups, m_calls = audit(smt.get_material_expressions(mat))
group_prios = dict(smt.get_parameter_group_sort_priorities(mat))
expected_prios = {g: i for i, g in enumerate(used_groups)}
print(f"[TEST] {ASSET_NAME} decls: {m_decls}")
print(f"[TEST] {ASSET_NAME} usages: {m_usages}")
print(f"[TEST] {ASSET_NAME} params: {m_params}")
print(f"[TEST] {ASSET_NAME} groups: {m_groups} order: {group_prios}")
print(f"[TEST] {ASSET_NAME} MF calls: {m_calls}")
expected_decls = sorted(["p", "aa", "Radius", "HalfSize", "CornerRadius", "cell", "g", "cA", "cB", "c", "rc", "inF",
                         "isC", "u", "start", "PopFraction", "xin", "sc", "mask"])
expected_usages = {"p": 4, "aa": 2, "Radius": 3, "HalfSize": 2, "CornerRadius": 2, "cell": 3, "g": 2, "cA": 2,
                   "cB": 2, "c": 3, "rc": 2, "inF": 1, "isC": 2, "u": 2, "start": 2, "PopFraction": 2, "xin": 2,
                   "sc": 3, "mask": 1}
mat_ok = (m_decls == expected_decls and m_usages == dict(sorted(expected_usages.items()))
          and m_params == sorted(PARAM_GROUPS.keys()) and m_calls == 2
          and m_groups == PARAM_GROUPS and group_prios == expected_prios
          and len(smt.get_material_comment_texts(mat)) == 5
          and mat.get_editor_property("material_domain") == unreal.MaterialDomain.MD_UI
          and mat.get_editor_property("blend_mode") == unreal.BlendMode.BLEND_TRANSLUCENT
          and saved)

print(f"[TEST] Connections: {sum(results)}/{len(results)} succeeded")
print(f"[TEST] {MF_NAME}: {'OK' if mf_ok else 'NG'} / {ASSET_NAME}: {'OK' if mat_ok else 'NG'}")
print("[TEST] RESULT: " + ("PASS" if all(results) and mf_ok and mat_ok else "FAIL"))
