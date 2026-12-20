# 静态场景的自检脚本（d12-apps.ps1 的 godot-fwd、godot-mobile 两项运行时加载）。
#
# 做法：等到第 120 帧，取主视口的图像，在固定的取样点上比颜色（每通道容差 TOL），
# 每个取样点打印一行 RKD12-GODOT px，最后打印 RKD12-GODOT RESULT pass，
# 或在第一个不符的点上打印 RKD12-GODOT RESULT fail <点> 后以退出码 1 结束；
# 全部符合时以退出码 0 结束。判定在 d12-apps.ps1 的 Get-D3d12GodotVerdict 里，
# 它只看这些行的文本。
#
# 取样点与期望值的来由：视口 640x360，正交相机 size=4 且 keep_aspect=KEEP_HEIGHT，
# 即视口高度对应 4 个世界单位，每世界单位 90 像素；相机在 (0,0,10) 看向 -Z，
# 三个 1x1x1 的色块中心在 x=-1.5、0、1.5、z=0，于是屏上的方块各占 90x90 像素：
# 红 x [140,230) y [135,225)、绿 x [275,365) y [135,225)、白 x [410,500) y [135,225)。
# 每块取中心与四个内角（离边缘 10 像素，避开边缘的抗锯齿与取整），背景取四角、
# 色块上方与下方、以及红块与绿块之间的空隙（x=252）。
#
# 画面完全静止：没有动画、没有相机运动，所以任意两次取样得到同一张图。
# --quit-after 300 是兜底：脚本没有走到第 120 帧时，Godot 到 300 帧自己退出，
# 那一次没有 RESULT 行，判定按失败记。
extends Node3D

const TARGET_FRAME := 120
const TOL := 2
const WANT_SIZE := Vector2i(640, 360)

# 取样点：x, y, 期望的 r, g, b（0 到 255）。
const POINTS := [
	[185, 180, 255, 0, 0], [150, 145, 255, 0, 0], [219, 145, 255, 0, 0],
	[150, 214, 255, 0, 0], [219, 214, 255, 0, 0],
	[320, 180, 0, 255, 0], [285, 145, 0, 255, 0], [354, 145, 0, 255, 0],
	[285, 214, 0, 255, 0], [354, 214, 0, 255, 0],
	[455, 180, 255, 255, 255], [420, 145, 255, 255, 255], [489, 145, 255, 255, 255],
	[420, 214, 255, 255, 255], [489, 214, 255, 255, 255],
	[20, 20, 0, 0, 0], [619, 20, 0, 0, 0], [20, 339, 0, 0, 0], [619, 339, 0, 0, 0],
	[320, 60, 0, 0, 0], [320, 300, 0, 0, 0], [252, 180, 0, 0, 0],
]

var _frames := 0


func _process(_delta: float) -> void:
	_frames += 1
	if _frames != TARGET_FRAME:
		return
	# 视口纹理在帧画完之后才可读；不等这一帧会在某些后端上取到空白图。
	await RenderingServer.frame_post_draw
	var img: Image = get_viewport().get_texture().get_image()
	if img == null:
		print("RKD12-GODOT RESULT fail no viewport image")
		_quit(1)
		return
	var size: Vector2i = img.get_size()
	print("RKD12-GODOT viewport %dx%d" % [size.x, size.y])
	if size != WANT_SIZE:
		print("RKD12-GODOT RESULT fail viewport %dx%d want %dx%d" % [size.x, size.y, WANT_SIZE.x, WANT_SIZE.y])
		_quit(1)
		return
	var first_bad := ""
	for p in POINTS:
		var c: Color = img.get_pixel(p[0], p[1])
		var r := int(roundf(c.r * 255.0))
		var g := int(roundf(c.g * 255.0))
		var b := int(roundf(c.b * 255.0))
		print("RKD12-GODOT px %d,%d got %d,%d,%d want %d,%d,%d" % [p[0], p[1], r, g, b, p[2], p[3], p[4]])
		if first_bad == "" and (abs(r - p[2]) > TOL or abs(g - p[3]) > TOL or abs(b - p[4]) > TOL):
			first_bad = "(%d,%d) got %d,%d,%d want %d,%d,%d" % [p[0], p[1], r, g, b, p[2], p[3], p[4]]
	if first_bad == "":
		print("RKD12-GODOT RESULT pass")
		_quit(0)
	else:
		print("RKD12-GODOT RESULT fail %s" % first_bad)
		_quit(1)


func _quit(code: int) -> void:
	set_process(false)
	get_tree().quit(code)
