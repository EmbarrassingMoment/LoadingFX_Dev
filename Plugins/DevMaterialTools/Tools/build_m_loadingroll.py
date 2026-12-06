"""
Rolling box -> M_LoadingRoll (Material Domain = UI, Translucent)

角丸の箱が右下の角を軸に 90° ずつ右へ転がり、着地で少しつぶれる。箱の下の点線の床が左へ流れるので、箱はその場で
転がり続けて見えるロードアイコン(1 色)。デザインは 2026-12-06 の 1.2.0 向けスピナー案の 7 番(ユーザーが採用)。
WebGL2 のスケッチ(Saved/Spinners12Harness/harness.html)で確かめてから組んだ。clamp(x, 0, 1) は Saturate で書く。
箱の距離関数は M_LoadingBoxes / M_LoadingMorph と同じ MF_SdRoundBox2D(build_m_loadingboxes.py が作る)。

  p     = MF_SpinnerCoords.P                        (中心 (0,0)、y 上向き、短辺が -1..1。非正方形でも中央に収まる)
  aa    = MF_SpinnerCoords.PixelSize                (1 ピクセルを p 単位で)
  k     = HalfSize - CornerRadius                   (角の丸みの中心までの半幅)
  dist  = 2k + CornerRadius * PI / 2                (1 回転がりで進む距離: 平らな辺 + 丸みの弧)
  時間側(ピクセルに依存しないスカラー計算):
    u  = fract(Time * Speed)                        (Speed は 1 秒あたりの転がる回数)
    e  = smoothstep(0, RollFraction, u)             (転がりの進み 0..1。残りは着地とつぶれ)
    c, s = cos / sin(e * 90°)                       (Sine / Cosine は period 4 = 入力 1 で 1/4 回転)
    sq = Squash * sin(PI * saturate((u - RollFraction) / ((1 - RollFraction) / 2)))
                                                    (着地後、残り時間の前半で つぶれて戻る。period 2)
  箱は右下の角の丸みの中心を軸に回り、その中心は床の上を丸みの弧の長さだけ進む(角の丸い箱がそのまま転がるので、
  浮きも沈みもしない)。画面は箱を追い、床が 1 回転がりぶん左へ戻る。箱の中心は
    ctr = (k * (1 - 2e + s - c),  Floor + CornerRadius + k * (s + c) - HalfSize * sq)
  q     = 回転(p - ctr)                             (c, s で逆向きに回す = 箱が時計回りに回る)
  d     = sdRoundBox(q, HalfSize * (1 - sq, 1 + sq / 2), CornerRadius)   (MF_SdRoundBox2D)
                                                    (つぶれるのは着地後 = 90° 回った後なので、箱の x が画面の高さ)
  床    = 1 回転がりに 2 本の丸端の点線: Pd = dist / 2,  xl = (fract((p.x + dist * e) / Pd) - 0.5) * Pd
          fr = FloorThickness / 2,  yF = Floor - FloorGap - fr
          dF = length((max(abs(xl) - (Pd / 4 - fr), 0), p.y - yF)) - fr
          fade = 1 - smoothstep(FloorHalfWidth / 2, FloorHalfWidth, abs(p.x))
  mask  = max(saturate(0.5 - d / aa), saturate(0.5 - dF / aa) * FloorOpacity * fade)

  デフォルトの外寸: 箱は 45° のとき角が 0.717、床の下端が -0.72(材質契約の基準正方形 0.72)。横は床の端が ±0.72 で消える。
  出力: FinalColor(Emissive) = PrimaryColor.rgb * VertexColor.rgb、
        Opacity = mask * PrimaryColor.a * VertexColor.a(UMG の ColorAndOpacity / RenderOpacity / フェードが乗る)。

  ScalarParameter / VectorParameter はグループ Appearance / Shape / Motion(PARAM_GROUPS、表示順は GROUP_ORDER)。
  ローカル変数 -> Named Reroute Declaration、再利用箇所 -> Usage。2 箇所以上で使うパラメータも Declaration 化。

実行例:
  python Tools/ue_exec.py Plugins/DevMaterialTools/Tools/build_m_loadingroll.py
"""
import unreal

# Commandlets start before the asset registry finishes its initial scan. Without a synchronous scan,
# does_asset_exist() misses existing assets and create_asset() opens an overwrite dialog (crashes headless).
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/LoadingFX"], True)

ASSET_PATH = "/LoadingFX/Materials"
ASSET_NAME = "M_LoadingRoll"
FULL_PATH = f"{ASSET_PATH}/{ASSET_NAME}"
MF_COORDS_PATH = "/LoadingFX/MaterialFunctions/MF_SpinnerCoords"
MF_BOX_PATH = "/LoadingFX/MaterialFunctions/MF_SdRoundBox2D"
PI = 3.14159265359
# Parameter groups: sections in the material instance editor, in this order (Input only on determinate materials)
GROUP_ORDER = ["Input", "Appearance", "Shape", "Motion"]
PARAM_GROUPS = {  # every parameter of this material -> its group
    "PrimaryColor": "Appearance",
    "FloorOpacity": "Appearance",
    "HalfSize": "Shape",
    "CornerRadius": "Shape",
    "Floor": "Shape",
    "Squash": "Shape",
    "FloorGap": "Shape",
    "FloorThickness": "Shape",
    "FloorHalfWidth": "Shape",
    "Speed": "Motion",
    "RollFraction": "Motion",
}

mel = unreal.MaterialEditingLibrary
lib = unreal.EditorAssetLibrary
smt = unreal.DevMaterialTools
tools = unreal.AssetToolsHelpers.get_asset_tools()

C_UV  = unreal.LinearColor(1.0, 0.6, 0.1, 1.0)   # coordinates / rotation = orange
C_SDF = unreal.LinearColor(0.6, 1.0, 0.2, 1.0)   # SDF / AA = green
C_TM  = unreal.LinearColor(0.3, 0.8, 1.0, 1.0)   # time / roll progress = light blue
C_SC  = unreal.LinearColor(0.7, 0.7, 0.7, 1.0)   # params = gray
C_COL = unreal.LinearColor(1.0, 1.0, 1.0, 1.0)   # coverage / output = white

mf_coords = unreal.load_asset(MF_COORDS_PATH)
assert mf_coords, f"required Material Function not found: {MF_COORDS_PATH}"
mf_box = unreal.load_asset(MF_BOX_PATH)
assert mf_box, f"required Material Function not found: {MF_BOX_PATH} (run build_m_loadingboxes.py first)"

if lib.does_asset_exist(FULL_PATH):
    lib.delete_asset(FULL_PATH)

results = []
def _connect(frm, out_name, to, in_name):
    ok = mel.connect_material_expressions(frm, out_name, to, in_name)
    if not ok:
        print(f"[TEST] FAILED connect: {frm.get_class().get_name()}('{out_name}') -> "
              f"{to.get_class().get_name()}('{in_name}')")
    results.append(ok)
    return ok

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

def mask_x(x, y):
    return expr(unreal.MaterialExpressionComponentMask, x, y, r=True, g=False, b=False, a=False)

def mask_y(x, y):
    return expr(unreal.MaterialExpressionComponentMask, x, y, r=False, g=True, b=False, a=False)

def coverage(d, x, y):
    """saturate(0.5 - d / aa): a 1px-wide anti-aliased edge."""
    aa_u = use("aa", x, y + 100)
    div = binary(unreal.MaterialExpressionDivide, d, aa_u, x + 150, y)
    sub = expr(unreal.MaterialExpressionSubtract, x + 300, y, const_a=0.5)
    _connect(div, "", sub, "B")
    return unary(unreal.MaterialExpressionSaturate, sub, x + 450, y)

# ---- p = MF_SpinnerCoords.P, aa = MF_SpinnerCoords.PixelSize  (centered, y-up, shorter side = -1..1) ----
coords = expr(unreal.MaterialExpressionMaterialFunctionCall, -3600, -1100, material_function=mf_coords)
make_decl("p", coords, -3300, -1150, C_UV, "P")
make_decl("aa", coords, -3300, -1030, C_SDF, "PixelSize")

# ---- Shape parameters;  k = HalfSize - CornerRadius;  dist = 2k + CornerRadius * PI / 2 ----
# Footprint (material contract): at 45 degrees the box's corner reaches 0.717 and the floor's lower edge is at -0.72.
half_p = scalar_param("HalfSize", 0.5, 0, "Half width of the box (half the shorter widget side = 1.0)", -3600, -700)
make_decl("HalfSize", half_p, -3350, -700, C_SC)
corner_p = scalar_param("CornerRadius", 0.08, 1,
                        "Corner radius of the box. The box rolls on its rounded corners, so it never lifts or sinks",
                        -3600, -580)
make_decl("CornerRadius", corner_p, -3350, -580, C_SC)
floor_p = scalar_param("Floor", -0.63, 2, "Height of the floor the box rests on (y, center = 0, up is positive)",
                       -3600, -460)
make_decl("Floor", floor_p, -3350, -460, C_SC)
half_u1 = use("HalfSize", -3100, -700)
corner_u1 = use("CornerRadius", -3100, -600)
k_v = binary(unreal.MaterialExpressionSubtract, half_u1, corner_u1, -2950, -650)
make_decl("k", k_v, -2800, -650, C_SC)
k_u1 = use("k", -3100, -480)
k2_v = expr(unreal.MaterialExpressionMultiply, -2950, -480, const_b=2.0)
_connect(k_u1, "", k2_v, "A")
corner_u2 = use("CornerRadius", -3100, -380)
arc_v = expr(unreal.MaterialExpressionMultiply, -2950, -380, const_b=PI / 2.0)
_connect(corner_u2, "", arc_v, "A")
roll_p = binary(unreal.MaterialExpressionAdd, k2_v, arc_v, -2800, -430)
make_decl("dist", roll_p, -2650, -430, C_SC)

# ---- u = fract(Time * Speed);  e = smoothstep(0, RollFraction, u) ----
time_n = expr(unreal.MaterialExpressionTime, -3600, 700)
# Ignore Pause -> View.RealTime (FPlatformTime at draw time). The default GameTime is FApp::CurrentTime,
# which only the game thread advances, so it freezes during blocking loads even while MoviePlayer keeps drawing.
time_n.set_editor_property("ignore_pause", True)
speed_p = scalar_param("Speed", 0.7, 0, "Rolls per second (a quarter turn each). Positive = to the right", -3600, 820)
t_speed = binary(unreal.MaterialExpressionMultiply, time_n, speed_p, -3400, 750)
u_frac = unary(unreal.MaterialExpressionFrac, t_speed, -3250, 750)
make_decl("u", u_frac, -3100, 750, C_TM)
rollf_p = scalar_param("RollFraction", 0.6, 1,
                       "Share of a cycle spent rolling; the box lands and squashes in the rest (above 0, below 1)",
                       -3600, 960)
make_decl("RollFraction", rollf_p, -3350, 960, C_SC)
u_u1 = use("u", -2900, 700)
rollf_u1 = use("RollFraction", -2900, 800)
e_ss = expr(unreal.MaterialExpressionSmoothStep, -2750, 730, const_min=0.0)
_connect(u_u1, "", e_ss, "Value")
_connect(rollf_u1, "", e_ss, "Max")
make_decl("e", e_ss, -2600, 730, C_TM)

# ---- sq = Squash * sin(PI * saturate((u - RollFraction) / ((1 - RollFraction) / 2)))  (Sine Period 2) ----
u_u2 = use("u", -2900, 1000)
rollf_u2 = use("RollFraction", -2900, 1100)
since_v = binary(unreal.MaterialExpressionSubtract, u_u2, rollf_u2, -2750, 1050)
rollf_u3 = use("RollFraction", -2900, 1200)
rest_v = unary(unreal.MaterialExpressionOneMinus, rollf_u3, -2750, 1200)
rest_half = expr(unreal.MaterialExpressionMultiply, -2600, 1200, const_b=0.5)
_connect(rest_v, "", rest_half, "A")
sq_div = binary(unreal.MaterialExpressionDivide, since_v, rest_half, -2450, 1100)
sq_sat = unary(unreal.MaterialExpressionSaturate, sq_div, -2300, 1100)
sq_sin = unary(unreal.MaterialExpressionSine, sq_sat, -2150, 1100, period=2.0)
squash_p = scalar_param("Squash", 0.12, 3,
                        "How much the box flattens when it lands (0 = not at all; 0.12 = 12 % lower)", -2150, 1220)
sq_v = binary(unreal.MaterialExpressionMultiply, sq_sin, squash_p, -2000, 1150)
make_decl("sq", sq_v, -1850, 1150, C_TM)

# ---- c, s = cos / sin(e * 90 degrees)  (period 4: an input of 1 is a quarter turn) ----
e_u1 = use("e", -2000, -500)
c_cos = unary(unreal.MaterialExpressionCosine, e_u1, -1850, -550, period=4.0)
make_decl("c", c_cos, -1700, -550, C_UV)
s_sin = unary(unreal.MaterialExpressionSine, e_u1, -1850, -430, period=4.0)
make_decl("s", s_sin, -1700, -430, C_UV)

# ---- ctr = (k * (1 - 2e + s - c),  Floor + CornerRadius + k * (s + c) - HalfSize * sq) ----
e_u2 = use("e", -1500, -700)
e2_v = expr(unreal.MaterialExpressionMultiply, -1350, -700, const_b=-2.0)
_connect(e_u2, "", e2_v, "A")
one_m2e = expr(unreal.MaterialExpressionAdd, -1200, -700, const_b=1.0)
_connect(e2_v, "", one_m2e, "A")
s_u1 = use("s", -1350, -580)
c_u1 = use("c", -1350, -480)
s_mc = binary(unreal.MaterialExpressionSubtract, s_u1, c_u1, -1200, -530)
cx_sum = binary(unreal.MaterialExpressionAdd, one_m2e, s_mc, -1050, -620)
k_u2 = use("k", -1050, -500)
cx_v = binary(unreal.MaterialExpressionMultiply, cx_sum, k_u2, -900, -570)
s_u2 = use("s", -1350, -330)
c_u2 = use("c", -1350, -230)
s_pc = binary(unreal.MaterialExpressionAdd, s_u2, c_u2, -1200, -280)
k_u3 = use("k", -1200, -160)
ky_v = binary(unreal.MaterialExpressionMultiply, s_pc, k_u3, -1050, -230)
floor_u1 = use("Floor", -1200, -60)
corner_u3 = use("CornerRadius", -1200, 40)
base_y = binary(unreal.MaterialExpressionAdd, floor_u1, corner_u3, -1050, -10)
cy_sum = binary(unreal.MaterialExpressionAdd, base_y, ky_v, -900, -120)
half_u2 = use("HalfSize", -1050, 120)
sq_u1 = use("sq", -1050, 220)
sq_drop = binary(unreal.MaterialExpressionMultiply, half_u2, sq_u1, -900, 170)
cy_v = binary(unreal.MaterialExpressionSubtract, cy_sum, sq_drop, -750, 0)
ctr_v = binary(unreal.MaterialExpressionAppendVector, cx_v, cy_v, -600, -300)

# ---- q = (c * d.x - s * d.y, s * d.x + c * d.y),  d = p - ctr  (the pixel turns the other way = the box turns clockwise) ----
p_u1 = use("p", -600, -500)
d0_v = binary(unreal.MaterialExpressionSubtract, p_u1, ctr_v, -450, -400)
d0_x = mask_x(-300, -450)
_connect(d0_v, "", d0_x, "")
d0_y = mask_y(-300, -350)
_connect(d0_v, "", d0_y, "")
c_u3 = use("c", -300, -250)
s_u3 = use("s", -300, -150)
cdx = binary(unreal.MaterialExpressionMultiply, c_u3, d0_x, -150, -450)
sdy = binary(unreal.MaterialExpressionMultiply, s_u3, d0_y, -150, -350)
qx_v = binary(unreal.MaterialExpressionSubtract, cdx, sdy, 0, -400)
s_u4 = use("s", -300, -50)
c_u4 = use("c", -300, 50)
sdx = binary(unreal.MaterialExpressionMultiply, s_u4, d0_x, -150, -50)
cdy = binary(unreal.MaterialExpressionMultiply, c_u4, d0_y, -150, 50)
qy_v = binary(unreal.MaterialExpressionAdd, sdx, cdy, 0, 0)
q_v = binary(unreal.MaterialExpressionAppendVector, qx_v, qy_v, 150, -200)

# ---- d = sdRoundBox(q, HalfSize * (1 - sq, 1 + sq / 2), CornerRadius)  (MF_SdRoundBox2D) ----
sq_u2 = use("sq", 0, 500)
b_x = unary(unreal.MaterialExpressionOneMinus, sq_u2, 150, 450)
b_yh = expr(unreal.MaterialExpressionMultiply, 150, 550, const_b=0.5)
_connect(sq_u2, "", b_yh, "A")
b_y = expr(unreal.MaterialExpressionAdd, 300, 550, const_b=1.0)
_connect(b_yh, "", b_y, "A")
b_xy = binary(unreal.MaterialExpressionAppendVector, b_x, b_y, 450, 500)
half_u3 = use("HalfSize", 450, 620)
b_v = binary(unreal.MaterialExpressionMultiply, b_xy, half_u3, 600, 550)
corner_u4 = use("CornerRadius", 650, 0)
box_call = expr(unreal.MaterialExpressionMaterialFunctionCall, 800, -100, material_function=mf_box)
_connect(q_v, "", box_call, "P")
_connect(b_v, "", box_call, "B")
_connect(corner_u4, "", box_call, "R")
box_cov = coverage(box_call, 1050, -100)
make_decl("box", box_cov, 1650, -100, C_COL)

# ---- Floor: two rounded dashes per roll, scrolling back one roll as the box rolls ----
# Pd = dist / 2;  xl = (fract((p.x + dist * e) / Pd) - 0.5) * Pd;  fr = FloorThickness / 2
p_u2 = use("p", -1500, 1300)
p_x1 = mask_x(-1350, 1250)
_connect(p_u2, "", p_x1, "")
p_y1 = mask_y(-1350, 1550)
_connect(p_u2, "", p_y1, "")
rp_u1 = use("dist", -1500, 1400)
e_u3 = use("e", -1500, 1500)
scroll_v = binary(unreal.MaterialExpressionMultiply, rp_u1, e_u3, -1350, 1430)
xw_v = binary(unreal.MaterialExpressionAdd, p_x1, scroll_v, -1200, 1300)
rp_u2 = use("dist", -1350, 1150)
pd_v = expr(unreal.MaterialExpressionMultiply, -1200, 1150, const_b=0.5)
_connect(rp_u2, "", pd_v, "A")
make_decl("Pd", pd_v, -1050, 1150, C_SDF)
pd_u1 = use("Pd", -1050, 1300)
xw_div = binary(unreal.MaterialExpressionDivide, xw_v, pd_u1, -900, 1300)
xw_frac = unary(unreal.MaterialExpressionFrac, xw_div, -750, 1300)
xw_c = expr(unreal.MaterialExpressionSubtract, -600, 1300, const_b=0.5)
_connect(xw_frac, "", xw_c, "A")
pd_u2 = use("Pd", -600, 1420)
xl_v = binary(unreal.MaterialExpressionMultiply, xw_c, pd_u2, -450, 1350)
fth_p = scalar_param("FloorThickness", 0.04, 5, "Thickness of the dashed floor line", -1500, 1700)
fr_v = expr(unreal.MaterialExpressionMultiply, -1350, 1700, const_b=0.5)
_connect(fth_p, "", fr_v, "A")
make_decl("fr", fr_v, -1200, 1700, C_SDF)

# dash half length a = Pd / 4 - fr;  dx = max(abs(xl) - a, 0)
pd_u3 = use("Pd", -450, 1150)
quarter = expr(unreal.MaterialExpressionMultiply, -300, 1150, const_b=0.25)
_connect(pd_u3, "", quarter, "A")
fr_u1 = use("fr", -300, 1250)
dash_a = binary(unreal.MaterialExpressionSubtract, quarter, fr_u1, -150, 1200)
xl_abs = unary(unreal.MaterialExpressionAbs, xl_v, -300, 1350)
dx_sub = binary(unreal.MaterialExpressionSubtract, xl_abs, dash_a, 0, 1300)
dx_v = expr(unreal.MaterialExpressionMax, 150, 1300, const_b=0.0)
_connect(dx_sub, "", dx_v, "A")

# yF = Floor - FloorGap - fr;  dF = length((dx, p.y - yF)) - fr
floor_u2 = use("Floor", -1050, 1550)
gap_p = scalar_param("FloorGap", 0.05, 4, "Space between the box and the dashed floor line", -1050, 1650)
yf_a = binary(unreal.MaterialExpressionSubtract, floor_u2, gap_p, -900, 1600)
fr_u2 = use("fr", -900, 1720)
yf_v = binary(unreal.MaterialExpressionSubtract, yf_a, fr_u2, -750, 1650)
dy_v = binary(unreal.MaterialExpressionSubtract, p_y1, yf_v, -600, 1600)
dxy_v = binary(unreal.MaterialExpressionAppendVector, dx_v, dy_v, 300, 1450)
dxy_len = unary(unreal.MaterialExpressionLength, dxy_v, 450, 1450)
fr_u3 = use("fr", 450, 1570)
df_v = binary(unreal.MaterialExpressionSubtract, dxy_len, fr_u3, 600, 1500)
floor_cov = coverage(df_v, 750, 1500)

# fade = 1 - smoothstep(FloorHalfWidth / 2, FloorHalfWidth, abs(p.x));  floor = coverage * FloorOpacity * fade
fhw_p = scalar_param("FloorHalfWidth", 0.72, 6, "Half width of the dashed floor; the dashes fade out toward its ends",
                     -600, 1850)
make_decl("FloorHalfWidth", fhw_p, -350, 1850, C_SC)
fhw_u1 = use("FloorHalfWidth", -300, 1800)
fhw_half = expr(unreal.MaterialExpressionMultiply, -150, 1800, const_b=0.5)
_connect(fhw_u1, "", fhw_half, "A")
fhw_u2 = use("FloorHalfWidth", -150, 1900)
px_abs = unary(unreal.MaterialExpressionAbs, p_x1, -150, 2000)
fade_ss = expr(unreal.MaterialExpressionSmoothStep, 0, 1880)
_connect(fhw_half, "", fade_ss, "Min")
_connect(fhw_u2, "", fade_ss, "Max")
_connect(px_abs, "", fade_ss, "Value")
fade_v = unary(unreal.MaterialExpressionOneMinus, fade_ss, 150, 1880)
fop_p = scalar_param("FloorOpacity", 0.5, 1, "Opacity of the dashed floor (0 hides it)", 1050, 1650)
floor_dim = binary(unreal.MaterialExpressionMultiply, floor_cov, fop_p, 1350, 1550)
floor_v = binary(unreal.MaterialExpressionMultiply, floor_dim, fade_v, 1500, 1650)

# ---- mask = max(box, floor) ----
box_u1 = use("box", 1700, 300)
mask_v = binary(unreal.MaterialExpressionMax, box_u1, floor_v, 1850, 400)
make_decl("mask", mask_v, 2000, 400, C_COL)

# ---- Output: FinalColor = PrimaryColor.rgb * VertexColor.rgb, Opacity = mask * PrimaryColor.a * VertexColor.a ----
primary_p = expr(unreal.MaterialExpressionVectorParameter, 2250, 250,
                 parameter_name="PrimaryColor", default_value=unreal.LinearColor(1.0, 1.0, 1.0, 1.0),
                 group=PARAM_GROUPS["PrimaryColor"], sort_priority=0,
                 desc="Color of the box and the floor (alpha scales the opacity)")
vcolor = expr(unreal.MaterialExpressionVertexColor, 2250, 500)
emissive = binary(unreal.MaterialExpressionMultiply, primary_p, vcolor, 2500, 300)
results.append(mel.connect_material_property(emissive, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR))
mask_u1 = use("mask", 2250, 700)
cov_a = expr(unreal.MaterialExpressionMultiply, 2500, 650)
_connect(mask_u1, "", cov_a, "A")
_connect(primary_p, "A", cov_a, "B")
opacity = expr(unreal.MaterialExpressionMultiply, 2650, 600)
_connect(cov_a, "", opacity, "A")
_connect(vcolor, "A", opacity, "B")
results.append(mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY))

smt.set_material_root_position(mat, 2900, 280)

# ---- Comments (English) ----
smt.create_comment_in_material(
    mat, "Defaults: at 45 degrees the box's corner reaches 0.717, and the floor's lower edge is at -0.72.",
    -3650, -820, 520, 520, C_SC)
smt.create_comment_in_material(
    mat, "Timing\n"
         "The box lands and squashes in the first half of the rest of the cycle (this Sine has Period 2).\n"
         "Time has Ignore Pause on (real time), so the box keeps rolling while the game thread is blocked.",
    -3650, 540, 2000, 820, C_TM)
smt.create_comment_in_material(
    mat, "Roll\n"
         "The box turns about the center of its corner's rounding, which moves along the floor by the rounding's "
         "arc, so it rolls without lifting or sinking. The view follows the box. Sine and Cosine have Period 4 "
         "here: an input of 1 is a quarter turn.",
    -2050, -840, 2350, 1160, C_UV)
smt.create_comment_in_material(
    mat, "Squashed only after landing, a quarter turn on: the box's x is the screen's height then.",
    -50, 330, 870, 450, C_SDF)
smt.create_comment_in_material(
    mat, "Floor\n"
         "Two dashes per roll, so the floor scrolls back one roll without a jump.",
    -1550, 1000, 3250, 1130, C_SDF)

used_groups = [g for g in GROUP_ORDER if g in PARAM_GROUPS.values()]
smt.set_parameter_group_sort_priorities(mat, used_groups, list(range(len(used_groups))))

mel.recompile_material(mat)
saved = lib.save_asset(FULL_PATH)
print(f"[TEST] Saved: {FULL_PATH} -> {saved}")

# ---- Verification ----
decl_names, usage_count, params, param_groups, mf_calls = [], {}, [], {}, 0
for e in smt.get_material_expressions(mat):
    if isinstance(e, unreal.MaterialExpressionNamedRerouteDeclaration):
        decl_names.append(str(e.get_editor_property("name")))
    elif isinstance(e, unreal.MaterialExpressionNamedRerouteUsage):
        nm = smt.get_named_reroute_usage_display_name(e)
        usage_count[nm] = usage_count.get(nm, 0) + 1
    elif isinstance(e, (unreal.MaterialExpressionScalarParameter, unreal.MaterialExpressionVectorParameter)):
        params.append(str(e.get_editor_property("parameter_name")))
        param_groups[params[-1]] = str(e.get_editor_property("group"))
    elif isinstance(e, unreal.MaterialExpressionMaterialFunctionCall):
        mf_calls += 1
decl_names.sort()
usage_count = dict(sorted(usage_count.items()))
params.sort()
group_prios = dict(smt.get_parameter_group_sort_priorities(mat))
expected_prios = {g: i for i, g in enumerate(used_groups)}
print(f"[TEST] {ASSET_NAME} decls: {decl_names}")
print(f"[TEST] {ASSET_NAME} usages: {usage_count}")
print(f"[TEST] {ASSET_NAME} params: {params}")
print(f"[TEST] {ASSET_NAME} groups: {param_groups} order: {group_prios}")
print(f"[TEST] {ASSET_NAME} MF calls: {mf_calls}")
expected_decls = sorted(["p", "aa", "HalfSize", "CornerRadius", "Floor", "k", "dist", "u", "RollFraction", "e", "sq",
                         "c", "s", "box", "Pd", "fr", "FloorHalfWidth", "mask"])
expected_usages = {"p": 2, "aa": 2, "HalfSize": 3, "CornerRadius": 4, "Floor": 2, "k": 3, "dist": 2, "u": 2,
                   "RollFraction": 3, "e": 3, "sq": 2, "c": 4, "s": 4, "box": 1, "Pd": 3, "fr": 3, "FloorHalfWidth": 2, "mask": 1}
expected_params = sorted(PARAM_GROUPS.keys())
mat_ok = (decl_names == expected_decls and usage_count == dict(sorted(expected_usages.items()))
          and params == expected_params and mf_calls == 2
          and param_groups == PARAM_GROUPS and group_prios == expected_prios
          and len(smt.get_material_comment_texts(mat)) == 5
          and mat.get_editor_property("material_domain") == unreal.MaterialDomain.MD_UI
          and mat.get_editor_property("blend_mode") == unreal.BlendMode.BLEND_TRANSLUCENT
          and saved)

print(f"[TEST] Connections: {sum(results)}/{len(results)} succeeded")
print(f"[TEST] {ASSET_NAME}: {'OK' if mat_ok else 'NG'}")
print("[TEST] RESULT: " + ("PASS" if all(results) and mat_ok else "FAIL"))
