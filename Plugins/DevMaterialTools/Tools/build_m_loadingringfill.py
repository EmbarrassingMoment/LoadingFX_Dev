"""
Ring progress -> M_LoadingRingFill (Material Domain = UI, Translucent)

薄いトラックのリングを 12 時から時計回りに Progress(0..1)まで塗り、中央に floor(Progress * 100) を 7 セグメントの数字と
% 記号で出す、進捗連動(determinate)のリング。塗った部分の上を光の帯(シーン)が回る。デザインは 2026-12-06 の 1.2.0 向け
スピナー案の 1 番(ユーザーが採用)。WebGL2 のスケッチ(Saved/Spinners12Harness/harness.html)で確かめてから組んだ。
M_LoadingBarFill と同じく、ULoadingFXProgressBar が動的インスタンスの Progress を書く(材質契約の「進捗」の項)。
clamp(x, 0, 1) は Saturate で書く。

  p     = MF_SpinnerCoords.P                        (中心 (0,0)、y 上向き、短辺が -1..1。非正方形でも中央に収まる)
  aa    = MF_SpinnerCoords.PixelSize                (1 ピクセルを p 単位で)
  pr    = saturate(Progress)
  リング:
    dRing = abs(length(p) - Radius) - Thickness / 2
    track = saturate(0.5 - dRing / aa)
    c, s  = cos / sin(pr * PI)                      (Sine / Cosine は period 2。扇の中心の向きと半開き角が同じ角度)
    q     = (abs(dot(p, (c, -s))), dot(p, (s, c)))  (扇の中心が真上を向くよう回転し、左右を折り返す)
    rp    = Radius + Thickness                      (扇の半径。リングの外まで)
    dPie  = max(length(p) - rp, length(q - (s, c) * clamp(dot(q, (s, c)), 0, rp)) * sign(dot(q, (c, -s))))
                                                    (iq の sdPie。M_LoadingTimer と同じ)
    circ  = TAU * Radius / aa                       (リング 1 周のピクセル数)
    fade  = saturate(pr * circ),  full = saturate(1 - (1 - pr) * circ)
                                                    (1 ピクセルより細い塗りは薄くし、細いすき間は閉じる。Timer と同じ)
    fill  = lerp(saturate(0.5 - max(dRing, dPie) / aa), track, full) * fade
  シーン(M_LoadingBarFill と同じく、塗りの上だけ白へ寄せる):
    a     = fract(atan2(p.x, p.y) / TAU)            (12 時から時計回りの回転数 0..1)
    swt   = SheenWidth / (TAU * Radius)             (SheenWidth は弧の長さ、p 単位)
    sa    = lerp(-swt, 1 + swt, fract(Time * Speed))
    sheen = smoothstep(0, 1, saturate(1 - abs(a - sa) / swt)) * SheenStrength * fill
  数字(pt = p / ks、ks = PercentSize / 0.3。字形の定数は PercentSize 0.3 のときの p 単位):
    v     = floor(pr * 100 + 0.001)                 (0..100、切り捨て。100 % は Progress 1 のときだけ)
    n     = 1 + step(9.5, v) + step(99.5, v)        (桁数)
    j     = floor((pt.x - x0) / DP),  x0 = -(n + 1) * DP / 2      (列。0..n-1 が数字、n が %)
    qx, qy = pt.x - x0 - (j + 0.5) * DP,  pt.y      (列の中心からの位置)
    dv    = floor(v / 10^(n - 1 - clamp(j, 0, n)) + 0.005) mod 10   (その列の数字)
    on    = 2 * fract(floor(mask / 2^dv + 0.001) / 2)               (mask のビット dv = その数字でセグメントが点くか)
    7 セグメント: 横 a / g / d と縦 b / c / e / f を float4 で 4 本ずつ測り、消えたセグメントは 10 遠ざける。
    % 記号: 上の輪と、点対称に折り返した下の輪、斜線(iq の sdSegment = MF_SdSegment2D)。
    dText = lerp(dDigit, dPercent, isPct) * ks + 10 * (1 - valid)  (valid = 0..n の列だけ)
    text  = saturate(0.5 - dText / aa) * PercentOpacity
  mask  = max(track * TrackOpacity, fill, text)
  割り算の後の + 0.001 / + 0.005 / + 0.05 は、GPU の割り算の丸め誤差で floor が 1 つ下へずれないための余裕
  (正しい値の小数部は 1/512 以上なので、どれもその半分より小さい)。

  出力: FinalColor(Emissive) = lerp(PrimaryColor.rgb, 1, sheen) * VertexColor.rgb、
        Opacity = mask * PrimaryColor.a * VertexColor.a(UMG の ColorAndOpacity / RenderOpacity / フェードが乗る)。
  デフォルト値は Radius + Thickness / 2 = 0.8(材質契約の基準円)。Progress のアセット既定値は 0.65(サムネイル用)。

  ScalarParameter / VectorParameter はグループ Input / Appearance / Shape / Motion(PARAM_GROUPS、表示順は GROUP_ORDER)。
  ローカル変数 -> Named Reroute Declaration、再利用箇所 -> Usage。2 箇所以上で使うパラメータも Declaration 化。
  コメントの枠は、そのグループのノードの位置から計算する(ノードがはみ出さない)。

実行例:
  python Tools/ue_exec.py Plugins/DevMaterialTools/Tools/build_m_loadingringfill.py
"""
import math
import unreal

# Commandlets start before the asset registry finishes its initial scan. Without a synchronous scan,
# does_asset_exist() misses existing assets and create_asset() opens an overwrite dialog (crashes headless).
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/LoadingFX"], True)

ASSET_PATH = "/LoadingFX/Materials"
ASSET_NAME = "M_LoadingRingFill"
FULL_PATH = f"{ASSET_PATH}/{ASSET_NAME}"
MF_COORDS_PATH = "/LoadingFX/MaterialFunctions/MF_SpinnerCoords"
MF_SEG_PATH = "/LoadingFX/MaterialFunctions/MF_SdSegment2D"
TAU = 6.28318530718
# Glyph geometry at PercentSize 0.3, in P units
DP = 0.22                # column pitch
HW, HH = 0.072, 0.15     # half width of a digit, half height (the middle of the top / bottom segment)
G, W = 0.026, 0.02       # gap at the segment ends, half the stroke width
HX, HY = HW - G, HH / 2 - G   # half length of a horizontal / vertical segment
# Bit d of a mask is set when the segment is lit for digit d
SEG_H = (1005.0, 892.0, 877.0, 0.0)      # a (top), g (middle), d (bottom), unused (never lit)
SEG_V = (927.0, 1019.0, 325.0, 881.0)    # b (upper right), c (lower right), e (lower left), f (upper left)
# Parameter groups: sections in the material instance editor, in this order (Input only on determinate materials)
GROUP_ORDER = ["Input", "Appearance", "Shape", "Motion"]
PARAM_GROUPS = {  # every parameter of this material -> its group
    "Progress": "Input",
    "PrimaryColor": "Appearance",
    "TrackOpacity": "Appearance",
    "PercentOpacity": "Appearance",
    "SheenWidth": "Appearance",
    "SheenStrength": "Appearance",
    "Radius": "Shape",
    "Thickness": "Shape",
    "PercentSize": "Shape",
    "Speed": "Motion",
}

mel = unreal.MaterialEditingLibrary
lib = unreal.EditorAssetLibrary
smt = unreal.DevMaterialTools
tools = unreal.AssetToolsHelpers.get_asset_tools()

C_UV  = unreal.LinearColor(1.0, 0.6, 0.1, 1.0)   # coordinates / glyph layout = orange
C_SDF = unreal.LinearColor(0.6, 1.0, 0.2, 1.0)   # SDF / AA = green
C_TM  = unreal.LinearColor(0.3, 0.8, 1.0, 1.0)   # time / sheen / digits = light blue
C_SC  = unreal.LinearColor(0.7, 0.7, 0.7, 1.0)   # params = gray
C_COL = unreal.LinearColor(1.0, 1.0, 1.0, 1.0)   # coverage / output = white

mf_coords = unreal.load_asset(MF_COORDS_PATH)
assert mf_coords, f"required Material Function not found: {MF_COORDS_PATH}"
mf_seg = unreal.load_asset(MF_SEG_PATH)
assert mf_seg, f"required Material Function not found: {MF_SEG_PATH} (run build_m_loadinghourglass.py first)"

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

# Node positions per comment group, so each comment box is sized to hold its nodes
region = None
region_pos = {}
def _track(x, y):
    if region:
        region_pos.setdefault(region, []).append((x, y))

def expr(cls, x, y, **props):
    _track(x, y)
    n = mel.create_material_expression(mat, cls, x, y)
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n

decls = {}
use_count = {}
def make_decl(name, src, x, y, color, out_name=""):
    dcl = expr(unreal.MaterialExpressionNamedRerouteDeclaration, x, y, name=name, node_color=color)
    _connect(src, out_name, dcl, "")
    decls[name] = dcl
    return dcl

def use(name, x, y):
    _track(x, y)
    use_count[name] = use_count.get(name, 0) + 1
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

def const_op(cls, a, x, y, **props):
    """A binary node whose B (or A) is a constant property: const_b= / const_a=."""
    n = expr(cls, x, y, **props)
    _connect(a, "", n, "B" if "const_a" in props else "A")
    return n

def channel(ch, x, y):
    flags = {c: c == ch for c in "rgba"}
    return expr(unreal.MaterialExpressionComponentMask, x, y, **flags)

def step(edge, value, x, y):
    """GLSL step(edge, value) = value >= edge ? 1 : 0 (the Step node's Y is the edge, X the value)."""
    n = expr(unreal.MaterialExpressionStep, x, y)
    _connect(edge, "", n, "Y")
    _connect(value, "", n, "X")
    return n

def step_const_edge(edge, value, x, y):
    n = expr(unreal.MaterialExpressionStep, x, y, const_y=edge)
    _connect(value, "", n, "X")
    return n

def coverage(d, x, y):
    """saturate(0.5 - d / aa): a 1px-wide anti-aliased edge."""
    aa_u = use("aa", x, y + 100)
    div = binary(unreal.MaterialExpressionDivide, d, aa_u, x + 150, y)
    sub = const_op(unreal.MaterialExpressionSubtract, div, x + 300, y, const_a=0.5)
    return unary(unreal.MaterialExpressionSaturate, sub, x + 450, y)

def vec4c(values, x, y):
    return expr(unreal.MaterialExpressionConstant4Vector, x, y, constant=unreal.LinearColor(*values))

def vec2c(vx, vy, x, y):
    return expr(unreal.MaterialExpressionConstant2Vector, x, y, r=vx, g=vy)

# ---- p = MF_SpinnerCoords.P, aa = MF_SpinnerCoords.PixelSize  (centered, y-up, shorter side = -1..1) ----
coords = expr(unreal.MaterialExpressionMaterialFunctionCall, -4750, -2300, material_function=mf_coords)
make_decl("p", coords, -4450, -2350, C_UV, "P")
make_decl("aa", coords, -4450, -2230, C_SDF, "PixelSize")

# ---- Shape: Radius, Thickness  (Radius + Thickness / 2 = 0.8, the reference circle) ----
region = "defaults"
radius_p = scalar_param("Radius", 0.74, 0,
                        "Distance from the center to the middle of the ring (half the shorter widget side = 1.0)",
                        -4750, -1700)
make_decl("Radius", radius_p, -4450, -1700, C_SC)
thick_p = scalar_param("Thickness", 0.12, 1, "Stroke width of the ring", -4750, -1550)
make_decl("Thickness", thick_p, -4450, -1550, C_SC)

# ============================================================
#  Fill: the ring cut by a pie from 12 o'clock
# ============================================================
region = "fill"
progress_p = scalar_param("Progress", 0.65, 0,
                          "Filled fraction of the ring, 0 to 1, clockwise from 12 o'clock. ULoadingFXProgressBar writes "
                          "it on a dynamic instance; the asset default only shows the shape", -3850, -1850)
pr_sat = unary(unreal.MaterialExpressionSaturate, progress_p, -3600, -1850)
make_decl("pr", pr_sat, -3450, -1850, C_TM)

# r = length(p);  dRing = abs(r - Radius) - Thickness / 2;  track = saturate(0.5 - dRing / aa)
p_u = use("p", -3850, -1650)
r_len = unary(unreal.MaterialExpressionLength, p_u, -3700, -1650)
make_decl("r", r_len, -3550, -1650, C_SDF)
r_u = use("r", -3850, -1450)
rad_u = use("Radius", -3850, -1350)
ring_sub = binary(unreal.MaterialExpressionSubtract, r_u, rad_u, -3700, -1400)
ring_abs = unary(unreal.MaterialExpressionAbs, ring_sub, -3550, -1400)
th_u = use("Thickness", -3550, -1300)
th_half = const_op(unreal.MaterialExpressionMultiply, th_u, -3400, -1300, const_b=0.5)
dring_v = binary(unreal.MaterialExpressionSubtract, ring_abs, th_half, -3250, -1350)
make_decl("dRing", dring_v, -3100, -1350, C_SDF)
dring_u = use("dRing", -2900, -1550)
track_cov = coverage(dring_u, -2750, -1550)
make_decl("track", track_cov, -2150, -1550, C_COL)

# c, s = cos / sin(pr * PI)  (Period 2);  cs = (c, -s),  sc = (s, c)
pr_u = use("pr", -3850, -1050)
c_cos = unary(unreal.MaterialExpressionCosine, pr_u, -3700, -1100, period=2.0)
s_sin = unary(unreal.MaterialExpressionSine, pr_u, -3700, -950, period=2.0)
s_neg = const_op(unreal.MaterialExpressionMultiply, s_sin, -3550, -950, const_b=-1.0)
cs_v = binary(unreal.MaterialExpressionAppendVector, c_cos, s_neg, -3400, -1050)
make_decl("cs", cs_v, -3250, -1050, C_UV)
sc_v = binary(unreal.MaterialExpressionAppendVector, s_sin, c_cos, -3400, -900)
make_decl("sc", sc_v, -3250, -900, C_UV)

# q = (abs(dot(p, cs)), dot(p, sc))  (the pie's middle now points up; fold the left half)
p_u = use("p", -3050, -1150)
cs_u = use("cs", -3050, -1050)
qx_dot = binary(unreal.MaterialExpressionDotProduct, p_u, cs_u, -2900, -1100)
qx_abs = unary(unreal.MaterialExpressionAbs, qx_dot, -2750, -1100)
p_u = use("p", -3050, -900)
sc_u = use("sc", -3050, -800)
qy_dot = binary(unreal.MaterialExpressionDotProduct, p_u, sc_u, -2900, -850)
q_v = binary(unreal.MaterialExpressionAppendVector, qx_abs, qy_dot, -2600, -950)
make_decl("q", q_v, -2450, -950, C_UV)

# rp = Radius + Thickness  (the pie reaches past the ring)
rad_u = use("Radius", -3850, -650)
th_u = use("Thickness", -3850, -550)
rp_v = binary(unreal.MaterialExpressionAdd, rad_u, th_u, -3700, -600)
make_decl("rp", rp_v, -3550, -600, C_SC)

# dPie = max(r - rp, length(q - sc * clamp(dot(q, sc), 0, rp)) * sign(dot(q, cs)))  (iq's sdPie)
q_u = use("q", -2250, -1100)
sc_u = use("sc", -2250, -1000)
qsc_dot = binary(unreal.MaterialExpressionDotProduct, q_u, sc_u, -2100, -1050)
rp_u = use("rp", -2100, -950)
proj = expr(unreal.MaterialExpressionClamp, -1950, -1050, min_default=0.0)
_connect(qsc_dot, "", proj, "")   # the main pin of Clamp is unnamed (GetShortenPinName drops "Input")
_connect(rp_u, "", proj, "Max")
sc_u = use("sc", -1950, -900)
edge_pt = binary(unreal.MaterialExpressionMultiply, sc_u, proj, -1800, -950)
q_u = use("q", -1800, -1100)
to_edge = binary(unreal.MaterialExpressionSubtract, q_u, edge_pt, -1650, -1050)
m_len = unary(unreal.MaterialExpressionLength, to_edge, -1500, -1050)
q_u = use("q", -2250, -750)
cs_u = use("cs", -2250, -650)
side_dot = binary(unreal.MaterialExpressionDotProduct, q_u, cs_u, -2100, -700)
side_sign = unary(unreal.MaterialExpressionSign, side_dot, -1950, -700)   # +1 past the pie's straight edges
m_signed = binary(unreal.MaterialExpressionMultiply, m_len, side_sign, -1350, -900)
r_u = use("r", -1500, -600)
rp_u = use("rp", -1500, -500)
disc_v = binary(unreal.MaterialExpressionSubtract, r_u, rp_u, -1350, -550)
dpie_v = binary(unreal.MaterialExpressionMax, disc_v, m_signed, -1200, -750)
dring_u = use("dRing", -1200, -900)
cut_v = binary(unreal.MaterialExpressionMax, dring_u, dpie_v, -1050, -800)
arc_cov = coverage(cut_v, -900, -800)

# circ = TAU * Radius / aa;  fade = saturate(pr * circ);  full = saturate(1 - (1 - pr) * circ)
rad_u = use("Radius", -3850, -350)
circ_len = const_op(unreal.MaterialExpressionMultiply, rad_u, -3700, -350, const_b=TAU)
aa_u = use("aa", -3700, -250)
circ_v = binary(unreal.MaterialExpressionDivide, circ_len, aa_u, -3550, -300)
make_decl("circ", circ_v, -3400, -300, C_SDF)
pr_u = use("pr", -3200, -450)
circ_u = use("circ", -3200, -350)
fade_m = binary(unreal.MaterialExpressionMultiply, pr_u, circ_u, -3050, -400)
fade_v = unary(unreal.MaterialExpressionSaturate, fade_m, -2900, -400)
pr_u = use("pr", -3200, -250)
pr_om = unary(unreal.MaterialExpressionOneMinus, pr_u, -3050, -250)
circ_u = use("circ", -3050, -150)
gap_m = binary(unreal.MaterialExpressionMultiply, pr_om, circ_u, -2900, -200)
full_om = unary(unreal.MaterialExpressionOneMinus, gap_m, -2750, -200)
full_v = unary(unreal.MaterialExpressionSaturate, full_om, -2600, -200)

# fill = lerp(arc, track, full) * fade
track_u = use("track", -450, -650)
fill_l = expr(unreal.MaterialExpressionLinearInterpolate, -300, -750)
_connect(arc_cov, "", fill_l, "A")
_connect(track_u, "", fill_l, "B")
_connect(full_v, "", fill_l, "Alpha")
fill_v = binary(unreal.MaterialExpressionMultiply, fill_l, fade_v, -150, -600)
make_decl("fill", fill_v, 0, -600, C_COL)

# ============================================================
#  Sheen: sheen = smoothstep(0, 1, saturate(1 - abs(a - sa) / swt)) * SheenStrength * fill
# ============================================================
region = "sheen"
p_u = use("p", -3850, 300)
p_x = channel("r", -3700, 250)
_connect(p_u, "", p_x, "")
p_y = channel("g", -3700, 400)
_connect(p_u, "", p_y, "")
a_atan = expr(unreal.MaterialExpressionArctangent2, -3550, 300)   # atan2(Y, X) = GLSL atan(y, x)
_connect(p_x, "", a_atan, "Y")
_connect(p_y, "", a_atan, "X")
a_turn = const_op(unreal.MaterialExpressionMultiply, a_atan, -3400, 300, const_b=1.0 / TAU)
a_frac = unary(unreal.MaterialExpressionFrac, a_turn, -3250, 300)

sw_p = scalar_param("SheenWidth", 0.6, 3,
                    "Half length of the sheen along the ring (half the shorter widget side = 1.0)", -3850, 600)
rad_u = use("Radius", -3850, 750)
rim_v = const_op(unreal.MaterialExpressionMultiply, rad_u, -3700, 750, const_b=TAU)
swt_v = binary(unreal.MaterialExpressionDivide, sw_p, rim_v, -3550, 650)
make_decl("swt", swt_v, -3400, 650, C_TM)

time_n = expr(unreal.MaterialExpressionTime, -3850, 950)
# Ignore Pause -> View.RealTime (FPlatformTime at draw time). The default GameTime is FApp::CurrentTime,
# which only the game thread advances, so it freezes during blocking loads even while MoviePlayer keeps drawing.
time_n.set_editor_property("ignore_pause", True)
speed_p = scalar_param("Speed", 0.5, 0, "Sheen sweeps per second around the ring. Positive = clockwise, 0 = none",
                       -3850, 1100)
t_speed = binary(unreal.MaterialExpressionMultiply, time_n, speed_p, -3650, 1000)
u_frac = unary(unreal.MaterialExpressionFrac, t_speed, -3500, 1000)
swt_u = use("swt", -3200, 650)
swt_neg = const_op(unreal.MaterialExpressionMultiply, swt_u, -3050, 650, const_b=-1.0)
swt_u = use("swt", -3200, 800)
swt_end = const_op(unreal.MaterialExpressionAdd, swt_u, -3050, 800, const_b=1.0)
sa_v = expr(unreal.MaterialExpressionLinearInterpolate, -2850, 800)
_connect(swt_neg, "", sa_v, "A")
_connect(swt_end, "", sa_v, "B")
_connect(u_frac, "", sa_v, "Alpha")

da_v = binary(unreal.MaterialExpressionSubtract, a_frac, sa_v, -2650, 450)
da_abs = unary(unreal.MaterialExpressionAbs, da_v, -2500, 450)
swt_u = use("swt", -2500, 550)
da_div = binary(unreal.MaterialExpressionDivide, da_abs, swt_u, -2350, 500)
da_om = unary(unreal.MaterialExpressionOneMinus, da_div, -2200, 500)
da_sat = unary(unreal.MaterialExpressionSaturate, da_om, -2050, 500)
sheen_ss = expr(unreal.MaterialExpressionSmoothStep, -1900, 500, const_min=0.0, const_max=1.0)
_connect(da_sat, "", sheen_ss, "Value")
sheens_p = scalar_param("SheenStrength", 0.5, 4,
                        "How far the sheen pushes the fill toward white (0 = no sheen). Invisible on a white PrimaryColor",
                        -1900, 700)
sheen_amt = binary(unreal.MaterialExpressionMultiply, sheen_ss, sheens_p, -1700, 550)
fill_u = use("fill", -1700, 700)
sheen_v = binary(unreal.MaterialExpressionMultiply, sheen_amt, fill_u, -1550, 600)
make_decl("sheen", sheen_v, -1400, 600, C_TM)

# ============================================================
#  Percentage: which glyph this pixel's column holds, and the digit there
# ============================================================
region = "text"
# v = floor(pr * 100 + 0.001);  n = 1 + step(9.5, v) + step(99.5, v)
pr_u = use("pr", -3850, 1750)
v_mul = const_op(unreal.MaterialExpressionMultiply, pr_u, -3700, 1750, const_b=100.0)
v_add = const_op(unreal.MaterialExpressionAdd, v_mul, -3550, 1750, const_b=0.001)
v_fl = unary(unreal.MaterialExpressionFloor, v_add, -3400, 1750)
make_decl("v", v_fl, -3250, 1750, C_TM)
v_u = use("v", -3850, 1950)
n10 = step_const_edge(9.5, v_u, -3700, 1950)
v_u = use("v", -3850, 2100)
n100 = step_const_edge(99.5, v_u, -3700, 2100)
n_sum = binary(unreal.MaterialExpressionAdd, n10, n100, -3550, 2000)
n_v = const_op(unreal.MaterialExpressionAdd, n_sum, -3400, 2000, const_b=1.0)
make_decl("n", n_v, -3250, 2000, C_TM)

# ks = PercentSize / 0.3;  pt = p / ks
ps_p = scalar_param("PercentSize", 0.3, 2, "Height of the percentage text (0.3 = 0.3 of half the shorter widget side)",
                    -3850, 2300)
ks_v = const_op(unreal.MaterialExpressionMultiply, ps_p, -3600, 2300, const_b=1.0 / 0.3)
make_decl("ks", ks_v, -3450, 2300, C_SC)
p_u = use("p", -3850, 2500)
ks_u = use("ks", -3850, 2600)
pt_v = binary(unreal.MaterialExpressionDivide, p_u, ks_u, -3700, 2550)
pt_x = channel("r", -3550, 2500)
_connect(pt_v, "", pt_x, "")
pt_y = channel("g", -3550, 2650)
_connect(pt_v, "", pt_y, "")
make_decl("qy", pt_y, -3400, 2650, C_UV)

# gx = pt.x - x0,  x0 = -(n + 1) * DP / 2;  j = floor(gx / DP);  qx = gx - (j + 0.5) * DP
n_u = use("n", -3400, 2450)
x0n = const_op(unreal.MaterialExpressionAdd, n_u, -3250, 2450, const_b=1.0)
x0_v = const_op(unreal.MaterialExpressionMultiply, x0n, -3100, 2450, const_b=-DP / 2.0)
gx_v = binary(unreal.MaterialExpressionSubtract, pt_x, x0_v, -2950, 2500)
make_decl("gx", gx_v, -2800, 2500, C_UV)
gx_u = use("gx", -2650, 2400)
j_div = const_op(unreal.MaterialExpressionDivide, gx_u, -2500, 2400, const_b=DP)
j_fl = unary(unreal.MaterialExpressionFloor, j_div, -2350, 2400)
make_decl("j", j_fl, -2200, 2400, C_UV)
j_u = use("j", -2650, 2600)
jm_v = const_op(unreal.MaterialExpressionAdd, j_u, -2500, 2600, const_b=0.5)
jdp_v = const_op(unreal.MaterialExpressionMultiply, jm_v, -2350, 2600, const_b=DP)
gx_u = use("gx", -2350, 2700)
qx_v = binary(unreal.MaterialExpressionSubtract, gx_u, jdp_v, -2200, 2650)
make_decl("qx", qx_v, -2050, 2650, C_UV)

# valid = step(-0.5, j) * step(j, n + 0.5);  isPct = step(n - 0.5, j)
j_u = use("j", -1850, 1750)
val_lo = step_const_edge(-0.5, j_u, -1700, 1750)
n_u = use("n", -1850, 1900)
n_hi = const_op(unreal.MaterialExpressionAdd, n_u, -1700, 1900, const_b=0.5)
j_u = use("j", -1700, 2000)
val_hi = step(j_u, n_hi, -1550, 1950)
valid_v = binary(unreal.MaterialExpressionMultiply, val_lo, val_hi, -1400, 1850)
make_decl("valid", valid_v, -1250, 1850, C_UV)
n_u = use("n", -1850, 2150)
n_lo = const_op(unreal.MaterialExpressionSubtract, n_u, -1700, 2150, const_b=0.5)
j_u = use("j", -1700, 2250)
ispct_v = step(n_lo, j_u, -1550, 2200)
make_decl("isPct", ispct_v, -1400, 2200, C_UV)

# vd = floor(v / 10^(n - 1 - clamp(j, 0, n)) + 0.005);  dv = vd - 10 * floor(vd / 10 + 0.05);  pw = 2^dv
j_u = use("j", -1850, 2450)
n_u = use("n", -1850, 2550)
jc_v = expr(unreal.MaterialExpressionClamp, -1700, 2450, min_default=0.0)
_connect(j_u, "", jc_v, "")
_connect(n_u, "", jc_v, "Max")
n_u = use("n", -1700, 2650)
e_sub = binary(unreal.MaterialExpressionSubtract, n_u, jc_v, -1550, 2550)
e_v = const_op(unreal.MaterialExpressionSubtract, e_sub, -1400, 2550, const_b=1.0)
ten_c = expr(unreal.MaterialExpressionConstant, -1400, 2450, r=10.0)
p10_v = expr(unreal.MaterialExpressionPower, -1250, 2500)
_connect(ten_c, "", p10_v, "Base")
_connect(e_v, "", p10_v, "Exp")
v_u = use("v", -1250, 2650)
vd_div = binary(unreal.MaterialExpressionDivide, v_u, p10_v, -1100, 2550)
vd_add = const_op(unreal.MaterialExpressionAdd, vd_div, -950, 2550, const_b=0.005)
vd_fl = unary(unreal.MaterialExpressionFloor, vd_add, -800, 2550)
make_decl("vd", vd_fl, -650, 2550, C_TM)
vd_u = use("vd", -500, 2450)
q10 = const_op(unreal.MaterialExpressionMultiply, vd_u, -350, 2450, const_b=0.1)
q10a = const_op(unreal.MaterialExpressionAdd, q10, -200, 2450, const_b=0.05)
q10f = unary(unreal.MaterialExpressionFloor, q10a, -50, 2450)
q10m = const_op(unreal.MaterialExpressionMultiply, q10f, 100, 2450, const_b=10.0)
vd_u = use("vd", 100, 2600)
dv_v = binary(unreal.MaterialExpressionSubtract, vd_u, q10m, 250, 2500)
two_c = expr(unreal.MaterialExpressionConstant, 250, 2650, r=2.0)
pw_v = expr(unreal.MaterialExpressionPower, 400, 2550)
_connect(two_c, "", pw_v, "Base")
_connect(dv_v, "", pw_v, "Exp")
make_decl("pw", pw_v, 550, 2550, C_TM)

# ============================================================
#  Seven segments, four at a time
# ============================================================
region = "seg"
def penalty(masks, x, y):
    """10 * (1 - on) per segment: on = 2 * fract(floor(mask / pw + 0.001) / 2), bit dv of the mask."""
    mc = vec4c(masks, x, y)
    pw_u = use("pw", x, y + 150)
    bits = binary(unreal.MaterialExpressionDivide, mc, pw_u, x + 150, y + 50)
    bits_a = const_op(unreal.MaterialExpressionAdd, bits, x + 300, y + 50, const_b=0.001)
    bits_f = unary(unreal.MaterialExpressionFloor, bits_a, x + 450, y + 50)
    half_v = const_op(unreal.MaterialExpressionMultiply, bits_f, x + 600, y + 50, const_b=0.5)
    odd_v = unary(unreal.MaterialExpressionFrac, half_v, x + 750, y + 50)
    pen_m = const_op(unreal.MaterialExpressionMultiply, odd_v, x + 900, y + 50, const_b=-20.0)
    return const_op(unreal.MaterialExpressionAdd, pen_m, x + 1050, y + 50, const_b=10.0)

# a, g, d (and an unused fourth): length((max(abs(qx) - HX, 0), qy - (HH, 0, -HH, 0)))
qx_u = use("qx", -3850, 3300)
ax_abs = unary(unreal.MaterialExpressionAbs, qx_u, -3700, 3300)
ax_sub = const_op(unreal.MaterialExpressionSubtract, ax_abs, -3550, 3300, const_b=HX)
ox_v = const_op(unreal.MaterialExpressionMax, ax_sub, -3400, 3300, const_b=0.0)
ox2_v = binary(unreal.MaterialExpressionMultiply, ox_v, ox_v, -3250, 3300)
qy_u = use("qy", -3850, 3500)
off_h = vec4c((HH, 0.0, -HH, 0.0), -3850, 3600)
oy_v = binary(unreal.MaterialExpressionSubtract, qy_u, off_h, -3700, 3550)
oy2_v = binary(unreal.MaterialExpressionMultiply, oy_v, oy_v, -3550, 3550)
h_sum = binary(unreal.MaterialExpressionAdd, ox2_v, oy2_v, -3100, 3450)
h_len = unary(unreal.MaterialExpressionSquareRoot, h_sum, -2950, 3450)
pen_h = penalty(SEG_H, -3850, 3800)
dh_v = binary(unreal.MaterialExpressionAdd, h_len, pen_h, -2650, 3500)

# b, c, e, f: length((qx - (HW, HW, -HW, -HW), max(abs(qy - (HH, -HH, -HH, HH) / 2) - HY, 0)))
qx_u = use("qx", -2400, 3300)
off_vx = vec4c((HW, HW, -HW, -HW), -2400, 3400)
vx_v = binary(unreal.MaterialExpressionSubtract, qx_u, off_vx, -2250, 3350)
vx2_v = binary(unreal.MaterialExpressionMultiply, vx_v, vx_v, -2100, 3350)
qy_u = use("qy", -2400, 3550)
off_vy = vec4c((HH / 2.0, -HH / 2.0, -HH / 2.0, HH / 2.0), -2400, 3650)
vy_v = binary(unreal.MaterialExpressionSubtract, qy_u, off_vy, -2250, 3600)
vy_abs = unary(unreal.MaterialExpressionAbs, vy_v, -2100, 3600)
vy_sub = const_op(unreal.MaterialExpressionSubtract, vy_abs, -1950, 3600, const_b=HY)
vy_max = const_op(unreal.MaterialExpressionMax, vy_sub, -1800, 3600, const_b=0.0)
vy2_v = binary(unreal.MaterialExpressionMultiply, vy_max, vy_max, -1650, 3600)
v_sum = binary(unreal.MaterialExpressionAdd, vx2_v, vy2_v, -1500, 3450)
v_len = unary(unreal.MaterialExpressionSquareRoot, v_sum, -1350, 3450)
pen_v = penalty(SEG_V, -2400, 3800)
dv4_v = binary(unreal.MaterialExpressionAdd, v_len, pen_v, -1200, 3500)

# dDigit = min over all eight - W
mn4 = binary(unreal.MaterialExpressionMin, dh_v, dv4_v, -1050, 3450)
mn_r = channel("r", -900, 3300)
_connect(mn4, "", mn_r, "")
mn_g = channel("g", -900, 3400)
_connect(mn4, "", mn_g, "")
mn_b = channel("b", -900, 3500)
_connect(mn4, "", mn_b, "")
mn_a = channel("a", -900, 3600)
_connect(mn4, "", mn_a, "")
mn_rg = binary(unreal.MaterialExpressionMin, mn_r, mn_g, -750, 3350)
mn_ba = binary(unreal.MaterialExpressionMin, mn_b, mn_a, -750, 3550)
mn_all = binary(unreal.MaterialExpressionMin, mn_rg, mn_ba, -600, 3450)
ddig_v = const_op(unreal.MaterialExpressionSubtract, mn_all, -450, 3450, const_b=W)

# ============================================================
#  Percent sign: two rings and a slash
# ============================================================
region = "pct"
qx_u = use("qx", -3850, 4500)
qy_u = use("qy", -3850, 4600)
qc_v = binary(unreal.MaterialExpressionAppendVector, qx_u, qy_u, -3700, 4550)
make_decl("qc", qc_v, -3550, 4550, C_UV)
# qs = qc * (step(0, qy) * 2 - 1);  dRings = abs(length(qs - (-0.04, 0.09)) - 0.034) - 0.016
qy_u = use("qy", -3400, 4750)
up_v = step_const_edge(0.0, qy_u, -3250, 4750)
up2_v = const_op(unreal.MaterialExpressionMultiply, up_v, -3100, 4750, const_b=2.0)
flip_v = const_op(unreal.MaterialExpressionSubtract, up2_v, -2950, 4750, const_b=1.0)
qc_u = use("qc", -2950, 4600)
qs_v = binary(unreal.MaterialExpressionMultiply, qc_u, flip_v, -2800, 4650)
ring_c = vec2c(-0.04, 0.09, -2800, 4800)
qs_rel = binary(unreal.MaterialExpressionSubtract, qs_v, ring_c, -2650, 4700)
qs_len = unary(unreal.MaterialExpressionLength, qs_rel, -2500, 4700)
qs_r = const_op(unreal.MaterialExpressionSubtract, qs_len, -2350, 4700, const_b=0.034)
qs_abs = unary(unreal.MaterialExpressionAbs, qs_r, -2200, 4700)
drings_v = const_op(unreal.MaterialExpressionSubtract, qs_abs, -2050, 4700, const_b=0.016)
# dSlash = sdSegment(qc, (-0.055, -0.14), (0.055, 0.14)) - 0.016
qc_u = use("qc", -2350, 4950)
sa_c = vec2c(-0.055, -0.14, -2350, 5050)
sb_c = vec2c(0.055, 0.14, -2350, 5150)
seg_call = expr(unreal.MaterialExpressionMaterialFunctionCall, -2150, 5000, material_function=mf_seg)
_connect(qc_u, "", seg_call, "P")
_connect(sa_c, "", seg_call, "A")
_connect(sb_c, "", seg_call, "B")
dslash_v = const_op(unreal.MaterialExpressionSubtract, seg_call, -1900, 5000, const_b=0.016)
dpct_v = binary(unreal.MaterialExpressionMin, drings_v, dslash_v, -1750, 4850)

# ---- dText = lerp(dDigit, dPercent, isPct) * ks + 10 * (1 - valid);  text = saturate(0.5 - dText / aa) * PercentOpacity ----
region = None
ispct_u = use("isPct", 0, 3700)
dsel_v = expr(unreal.MaterialExpressionLinearInterpolate, 150, 3600)
_connect(ddig_v, "", dsel_v, "A")
_connect(dpct_v, "", dsel_v, "B")
_connect(ispct_u, "", dsel_v, "Alpha")
ks_u = use("ks", 150, 3750)
dks_v = binary(unreal.MaterialExpressionMultiply, dsel_v, ks_u, 300, 3650)
valid_u = use("valid", 300, 3800)
inval_v = unary(unreal.MaterialExpressionOneMinus, valid_u, 450, 3800)
inval10 = const_op(unreal.MaterialExpressionMultiply, inval_v, 600, 3800, const_b=10.0)
dtext_v = binary(unreal.MaterialExpressionAdd, dks_v, inval10, 750, 3700)
text_cov = coverage(dtext_v, 900, 3700)
pop_p = scalar_param("PercentOpacity", 1.0, 2, "Opacity of the percentage text (0 hides it)", 1350, 3850)
text_v = binary(unreal.MaterialExpressionMultiply, text_cov, pop_p, 1600, 3750)
make_decl("text", text_v, 1750, 3750, C_COL)

# ---- mask = max(track * TrackOpacity, fill, text) ----
track_u = use("track", 1500, -300)
top_p = scalar_param("TrackOpacity", 0.25, 1, "Opacity of the unfilled part of the ring (0 hides it)", 1500, -200)
track_dim = binary(unreal.MaterialExpressionMultiply, track_u, top_p, 1750, -250)
fill_u = use("fill", 1750, -100)
m1_v = binary(unreal.MaterialExpressionMax, track_dim, fill_u, 1900, -200)
text_u = use("text", 1900, -50)
m2_v = binary(unreal.MaterialExpressionMax, m1_v, text_u, 2050, -150)
make_decl("mask", m2_v, 2200, -150, C_COL)

# ---- Output: FinalColor = lerp(PrimaryColor.rgb, 1, sheen) * VertexColor.rgb, Opacity = mask * PrimaryColor.a * VertexColor.a ----
primary_p = expr(unreal.MaterialExpressionVectorParameter, 2400, -750,
                 parameter_name="PrimaryColor", default_value=unreal.LinearColor(1.0, 1.0, 1.0, 1.0),
                 group=PARAM_GROUPS["PrimaryColor"], sort_priority=0,
                 desc="Color of the ring and the text (alpha scales the opacity)")
white_c = expr(unreal.MaterialExpressionConstant3Vector, 2400, -550, constant=unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
sheen_u = use("sheen", 2400, -450)
rgb_v = expr(unreal.MaterialExpressionLinearInterpolate, 2650, -600)
_connect(primary_p, "", rgb_v, "A")
_connect(white_c, "", rgb_v, "B")
_connect(sheen_u, "", rgb_v, "Alpha")
vcolor = expr(unreal.MaterialExpressionVertexColor, 2650, -350)
emissive = binary(unreal.MaterialExpressionMultiply, rgb_v, vcolor, 2850, -500)
results.append(mel.connect_material_property(emissive, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR))
mask_u = use("mask", 2650, -150)
cov_a = expr(unreal.MaterialExpressionMultiply, 2850, -150)
_connect(mask_u, "", cov_a, "A")
_connect(primary_p, "A", cov_a, "B")
opacity = expr(unreal.MaterialExpressionMultiply, 3000, -200)
_connect(cov_a, "", opacity, "A")
_connect(vcolor, "A", opacity, "B")
results.append(mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY))

smt.set_material_root_position(mat, 3250, -400)

# ---- Comments (English), each box sized to hold its group's nodes ----
NODE_W, NODE_H = 330, 170       # room for the widest node right of / below its position
CHAR_W, LINE_H = 10, 32         # comment text at 1:1
def comment(group, text, color):
    xs = [x for x, _ in region_pos[group]]
    ys = [y for _, y in region_pos[group]]
    x0 = min(xs) - 60
    w = max(xs) + NODE_W - x0
    per_line = max(1, (w - 40) // CHAR_W)
    lines = sum(max(1, math.ceil(len(par) / per_line)) for par in text.split("\n"))
    y0 = min(ys) - (lines * LINE_H + 90)
    h = max(ys) + NODE_H - y0
    smt.create_comment_in_material(mat, text, x0, y0, w, h, color)

comment("defaults", "Radius + Thickness / 2 = 0.8 by default: the outer size shared by the ring spinners.", C_SC)
comment("fill",
        "Fill\n"
        "ULoadingFXProgressBar writes Progress on a dynamic instance. The ring is cut by a pie from 12 o'clock "
        "(iq's sdPie); Sine and Cosine have Period 2 here, so the pie's half angle is Progress * PI.\n"
        "A fill or a gap narrower than a pixel fades out or closes: anti-aliasing would draw it at half coverage.",
        C_COL)
comment("sheen",
        "Sheen\n"
        "A highlight sweeps around the ring through the fill, so that coarse loader progress still shows motion. "
        "Only the fill brightens, so it does not show while PrimaryColor is white.\n"
        "Time has Ignore Pause on (real time), so the sheen keeps moving while the game thread is blocked.",
        C_TM)
comment("text",
        "Percentage\n"
        "floor(Progress * 100) in one to three digits and a percent sign, centered. Each pixel draws only the glyph "
        "of its own column. The small numbers added before each Floor keep it from dropping a step on a division's "
        "rounding error.",
        C_UV)
comment("seg",
        "Seven segments\n"
        "Bit d of each mask is set where the segment is lit for digit d. The horizontal segments (top, middle, "
        "bottom and one never lit) and the vertical ones are measured four at a time; an unlit segment is pushed "
        "10 away.",
        C_SDF)
comment("pct",
        "Percent sign\n"
        "The lower ring is the upper one turned half way round, so one ring serves both.",
        C_SDF)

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
unused = sorted(n for n in decls if n not in use_count)
if unused:
    print(f"[TEST] declarations never used: {unused}")
mat_ok = (decl_names == sorted(decls) and usage_count == dict(sorted(use_count.items())) and not unused
          and params == sorted(PARAM_GROUPS) and mf_calls == 2
          and param_groups == PARAM_GROUPS and group_prios == expected_prios
          and len(smt.get_material_comment_texts(mat)) == 6
          and mat.get_editor_property("material_domain") == unreal.MaterialDomain.MD_UI
          and mat.get_editor_property("blend_mode") == unreal.BlendMode.BLEND_TRANSLUCENT
          and saved)

print(f"[TEST] Connections: {sum(results)}/{len(results)} succeeded")
print(f"[TEST] {ASSET_NAME}: {'OK' if mat_ok else 'NG'}")
print("[TEST] RESULT: " + ("PASS" if all(results) and mat_ok else "FAIL"))
