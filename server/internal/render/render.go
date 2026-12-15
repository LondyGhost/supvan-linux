// Package render 把模板 JSON + 字段值渲染成标签图。
//
// 坐标系：模板里的坐标是**视觉坐标**（和预览/纸张一致），
// 原点左上角，x 向右，y 向下，单位 mm。
//
//	width_mm  = 视觉宽度（打印头方向，最多 48mm / 384 点）
//	height_mm = 视觉高度（走纸方向）
package render

import (
	"encoding/json"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"os"
	"path/filepath"
	"sort"
	"strings"

	"t50"

	"golang.org/x/image/font"
	"golang.org/x/image/font/opentype"
	"golang.org/x/image/math/fixed"
)

const (
	DPI     = 8.0 // 203dpi = 8 点/mm
	HeadMax = 384 // 打印头方向最大点数
	PTToDot = 203.0 / 72.0
)

// Element 模板元素
type Element struct {
	Type    string  `json:"type"`
	Key     string  `json:"key"`
	Label   string  `json:"label"`
	Text    string  `json:"text"`
	X       float64 `json:"x"`
	Y       float64 `json:"y"`
	W       float64 `json:"w"`
	H       float64 `json:"h"`
	Size    float64 `json:"size"`
	Bold    bool    `json:"bold"`
	Align   string  `json:"align"`
	VAlign  string  `json:"valign"`
	Default string  `json:"default"`
	// Repeat 沿长度方向重复段数（02F=2、03F=3），0/1 表示不重复
	Repeat int `json:"repeat"`
	// RepeatGap 重复段之间的间隔 mm
	RepeatGap float64 `json:"repeat_gap"`

	// 以下为文字排版属性
	Italic        bool    `json:"italic"`         // 斜体
	Underline     bool    `json:"underline"`      // 下划线
	LetterSpacing float64 `json:"letter_spacing"` // 字间距 mm
	LineSpacing   float64 `json:"line_spacing"`   // 行距倍数，0 用默认 1.25
	Script        string  `json:"script"`         // ""/"super"/"sub" 上下标
	FontFamily    string  `json:"font_family"`    // 字体族，空=默认
	Color         string  `json:"color"`          // #RRGGBB，热敏按灰度
}

// Template 模板
type Template struct {
	ID       string  `json:"id"`
	Name     string  `json:"name"`
	Group    string  `json:"group"` // 分类：02F线缆标签、平面标签……
	Model    string  `json:"model"` // 官方型号：T53028
	WidthMM  float64 `json:"width_mm"`
	HeightMM float64 `json:"height_mm"`
	Border   bool    `json:"border"`
	// PaperDirection 纸张方向：1=常规（默认），0=反向。缺省按 1 处理
	PaperDirection *int `json:"paper_direction"`

	// Shape 标签形状：""=普通矩形，"flag"=旗型（可打印区 + 绕线尾）
	Shape string `json:"shape"`
	// TailMM 旗型尾巴长度 mm（不可打印，只绕线用）
	TailMM float64 `json:"tail_mm"`
	// TailWidthMM 尾巴宽度 mm
	TailWidthMM float64 `json:"tail_width_mm"`
	// Fold 是否对折（画对折虚线）
	Fold bool `json:"fold"`
	// Segments 沿长度方向的段数（02F=2、03F=3），决定对折线位置与内容重复段数
	Segments int       `json:"segments"`
	Elements []Element `json:"elements"`
}

// Segs 段数，缺省 1
func (t *Template) Segs() int {
	if t.Segments < 1 {
		return 1
	}
	return t.Segments
}

// Fields 返回可编辑字段
type Field struct {
	Key     string `json:"key"`
	Label   string `json:"label"`
	Default string `json:"default"`
}

// Direction 返回纸张方向，缺省为 1
func (t *Template) Direction() int {
	if t.PaperDirection == nil {
		return 1
	}
	return *t.PaperDirection
}

// Fields 模板的可编辑字段
func (t *Template) Fields() []Field {
	var out []Field
	for _, e := range t.Elements {
		if e.Type == "text" && e.Key != "" {
			out = append(out, Field{Key: e.Key, Label: orDefault(e.Label, e.Key), Default: e.Default})
		}
	}
	return out
}

// Defaults 默认值
func (t *Template) Defaults() map[string]string {
	m := map[string]string{}
	for _, f := range t.Fields() {
		m[f.Key] = f.Default
	}
	return m
}

func orDefault(s, d string) string {
	if s == "" {
		return d
	}
	return s
}

// List 列出全部模板（内嵌 + 磁盘覆盖）
func List() ([]*Template, error) {
	seen := map[string]*Template{}

	entries, err := t50.Templates.ReadDir("templates")
	if err == nil {
		for _, e := range entries {
			if !strings.HasSuffix(e.Name(), ".json") {
				continue
			}
			b, err := t50.Templates.ReadFile("templates/" + e.Name())
			if err != nil {
				continue
			}
			var t Template
			if json.Unmarshal(b, &t) == nil && t.ID != "" {
				seen[t.ID] = &t
			}
		}
	}

	// 外部目录里的模板覆盖内嵌的，方便用户自己加
	if dir := os.Getenv("T50_TEMPLATES"); dir != "" {
		files, _ := filepath.Glob(filepath.Join(dir, "*.json"))
		for _, f := range files {
			b, err := os.ReadFile(f)
			if err != nil {
				continue
			}
			var t Template
			if json.Unmarshal(b, &t) == nil && t.ID != "" {
				seen[t.ID] = &t
			}
		}
	}

	out := make([]*Template, 0, len(seen))
	for _, t := range seen {
		out = append(out, t)
	}
	sort.Slice(out, func(i, j int) bool { return out[i].ID < out[j].ID })
	return out, nil
}

// Get 按 ID 取模板
func Get(id string) (*Template, error) {
	all, err := List()
	if err != nil {
		return nil, err
	}
	for _, t := range all {
		if t.ID == id {
			return t, nil
		}
	}
	return nil, fmt.Errorf("模板不存在: %s", id)
}

// ---------------------------------------------------------------- 字体

var fontPaths = []string{
	`C:\Windows\Fonts\msyh.ttc`,
	`C:\Windows\Fonts\simhei.ttf`,
	`C:\Windows\Fonts\simsun.ttc`,
	"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
	// Arch / CatOS 的 noto-fonts-cjk 装在这里（实测 2026-12-10）
	"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
	"/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
	"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
	"/usr/share/fonts/truetype/arphic/uming.ttc",
	"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
}

// FontPath 返回可用字体文件；T50_FONT 环境变量优先
func FontPath() (string, error) {
	if p := os.Getenv("T50_FONT"); p != "" {
		if _, err := os.Stat(p); err == nil {
			return p, nil
		}
	}
	for _, p := range fontPaths {
		if _, err := os.Stat(p); err == nil {
			return p, nil
		}
	}
	// 兜底：扫 /usr/share/fonts
	var found string
	filepath.Walk("/usr/share/fonts", func(p string, info os.FileInfo, err error) error {
		if err != nil || info.IsDir() || found != "" {
			return nil
		}
		l := strings.ToLower(p)
		if strings.HasSuffix(l, ".ttf") || strings.HasSuffix(l, ".ttc") || strings.HasSuffix(l, ".otf") {
			found = p
		}
		return nil
	})
	if found != "" {
		return found, nil
	}
	return "", fmt.Errorf("找不到可用字体，请设置 T50_FONT")
}

type faceCache struct {
	path  string
	fonts []*opentype.Font
}

var cache faceCache

func loadFonts() error {
	p, err := FontPath()
	if err != nil {
		return err
	}
	if cache.path == p && len(cache.fonts) > 0 {
		return nil
	}
	data, err := os.ReadFile(p)
	if err != nil {
		return err
	}
	// 先按单字体解析，失败再按字体集合（.ttc）
	if f, err := opentype.Parse(data); err == nil {
		cache = faceCache{path: p, fonts: []*opentype.Font{f}}
		return nil
	}
	coll, err := opentype.ParseCollection(data)
	if err != nil {
		return fmt.Errorf("字体解析失败 %s: %w", p, err)
	}
	var fs []*opentype.Font
	for i := 0; i < coll.NumFonts(); i++ {
		if f, err := coll.Font(i); err == nil {
			fs = append(fs, f)
		}
	}
	if len(fs) == 0 {
		return fmt.Errorf("字体集合为空: %s", p)
	}
	cache = faceCache{path: p, fonts: fs}
	return nil
}

// NewFace 按磅值创建字体 Face（供应用图标等使用）
func NewFace(sizePt float64) (font.Face, error) { return newFace(sizePt) }

func newFace(sizePt float64) (font.Face, error) {
	if err := loadFonts(); err != nil {
		return nil, err
	}
	px := sizePt * PTToDot
	if px < 6 {
		px = 6
	}
	return opentype.NewFace(cache.fonts[0], &opentype.FaceOptions{
		Size: px, DPI: 72, Hinting: font.HintingFull,
	})
}

// ---------------------------------------------------------------- 渲染

// Render 返回视觉方向的标签图
func Render(t *Template, values map[string]string) (*image.Gray, error) {
	W := int(t.WidthMM*DPI + 0.5)
	H := int(t.HeightMM*DPI + 0.5)
	// 384 点（48mm）是打印头方向的上限，作用在视觉宽度上
	if W > HeadMax {
		W = HeadMax
	}
	if W <= 0 || H <= 0 {
		return nil, fmt.Errorf("模板尺寸非法: %.1f×%.1fmm", t.WidthMM, t.HeightMM)
	}

	img := image.NewGray(image.Rect(0, 0, W, H))
	draw.Draw(img, img.Bounds(), &image.Uniform{color.White}, image.Point{}, draw.Src)

	if t.Border {
		bw := int(DPI * 0.25)
		if bw < 1 {
			bw = 1
		}
		for i := 0; i < bw; i++ {
			drawBorder(img, i)
		}
	}

	for _, e := range t.Elements {
		if e.Type != "text" {
			continue
		}
		text := e.Text
		if e.Key != "" {
			if v, ok := values[e.Key]; ok {
				text = v
			} else {
				text = e.Default
			}
		}
		if strings.TrimSpace(text) == "" {
			continue
		}
		if err := drawText(img, t, e, text); err != nil {
			return nil, err
		}
	}
	return img, nil
}

func drawBorder(img *image.Gray, inset int) {
	b := img.Bounds()
	minX, minY := b.Min.X+inset, b.Min.Y+inset
	maxX, maxY := b.Max.X-1-inset, b.Max.Y-1-inset
	for x := minX; x <= maxX; x++ {
		img.SetGray(x, minY, color.Gray{Y: 0})
		img.SetGray(x, maxY, color.Gray{Y: 0})
	}
	for y := minY; y <= maxY; y++ {
		img.SetGray(minX, y, color.Gray{Y: 0})
		img.SetGray(maxX, y, color.Gray{Y: 0})
	}
}

func drawText(dst *image.Gray, t *Template, e Element, text string) error {
	x := e.X * DPI
	y := e.Y * DPI
	w := e.W * DPI
	h := e.H * DPI
	if w <= 0 {
		w = float64(dst.Bounds().Dx()) - 2*x
	}

	// 上下标：字号缩小，基线偏移
	size := e.Size
	if e.Script != "" {
		size = e.Size * 0.62
	}

	// 沿长度方向重复（02F = 2 段、03F = 3 段）
	repeat := e.Repeat
	if repeat < 1 {
		repeat = 1
	}
	segW := w / float64(repeat)
	if repeat > 1 && e.RepeatGap > 0 {
		segW = (w - e.RepeatGap*DPI*float64(repeat-1)) / float64(repeat)
	}

	spacing := e.LetterSpacing * DPI // 字间距（像素）

	// 字号自适应：整段放不下时等比缩小
	fit := autoFitSizeFor(e.FontFamily, size, text, segW-spacing*float64(len([]rune(text))-1))
	face, err := NewFaceFor(e.FontFamily, fit)
	if err != nil {
		return err
	}
	defer face.Close()

	metrics := face.Metrics()
	baseLineH := float64(metrics.Height) / 64.0
	if baseLineH < 1 {
		baseLineH = 1
	}
	factor := 1.25
	if e.LineSpacing > 0 {
		factor = e.LineSpacing
	}
	lineH := baseLineH * factor
	ascent := float64(metrics.Ascent) / 64.0

	lines := wrapTextSpaced(face, text, segW, spacing)
	totalH := lineH * float64(len(lines))

	var startY float64
	switch e.VAlign {
	case "middle":
		startY = y + (h-totalH)/2
	case "bottom":
		startY = y + h - totalH
	default:
		startY = y
	}
	if startY < 0 {
		startY = 0
	}

	col := image.Black
	if g, ok := parseGray(e.Color); ok {
		col = &image.Uniform{C: g}
	}

	for seg := 0; seg < repeat; seg++ {
		segX := x + float64(seg)*(segW+e.RepeatGap*DPI)

		for i, ln := range lines {
			tw := measureSpaced(face, ln, spacing)
			var tx float64
			switch e.Align {
			case "center":
				tx = segX + (segW-tw)/2
			case "right":
				tx = segX + segW - tw
			case "justify":
				tx = segX // 两端对齐：行内拉伸，见 drawLineSpaced
			default:
				tx = segX
			}
			if tx < 0 {
				tx = 0
			}
			baseline := startY + float64(i)*lineH + ascent
			if e.Script == "super" {
				baseline -= ascent * 0.42
			} else if e.Script == "sub" {
				baseline += ascent * 0.28
			}

			extra := 0.0
			if e.Align == "justify" && len([]rune(ln)) > 1 && i < len(lines)-1 {
				extra = (segW - tw) / float64(len([]rune(ln))-1)
			}

			drawLineSpaced(dst, face, ln, tx, baseline, spacing+extra, col, e.Bold, e.Italic)

			if e.Underline {
				uw := tw
				if extra > 0 {
					uw = segW
				}
				uy := int(baseline + 2)
				drawHLine(dst, int(tx), int(tx+uw), uy, col)
			}
		}
	}
	return nil
}

// drawLineSpaced 逐字绘制，支持字间距、加粗、斜体（剪切模拟）
func drawLineSpaced(dst *image.Gray, face font.Face, s string, x, baseline, spacing float64,
	src image.Image, bold, italic bool) {
	if spacing == 0 && !italic {
		d := font.Drawer{Dst: dst, Src: src, Face: face,
			Dot: fixed.Point26_6{X: fixed.Int26_6(x * 64), Y: fixed.Int26_6(baseline * 64)}}
		start := d.Dot
		d.DrawString(s)
		if bold {
			d.Dot = fixed.Point26_6{X: start.X + 64, Y: start.Y}
			d.DrawString(s)
		}
		return
	}

	cx := x
	for _, r := range s {
		part := string(r)
		pw := measure(face, part)
		if italic {
			drawSheared(dst, face, part, cx, baseline, src, bold)
		} else {
			d := font.Drawer{Dst: dst, Src: src, Face: face,
				Dot: fixed.Point26_6{X: fixed.Int26_6(cx * 64), Y: fixed.Int26_6(baseline * 64)}}
			start := d.Dot
			d.DrawString(part)
			if bold {
				d.Dot = fixed.Point26_6{X: start.X + 64, Y: start.Y}
				d.DrawString(part)
			}
		}
		cx += pw + spacing
	}
}

// drawSheared 把单字画到临时图再按行错位，模拟斜体
func drawSheared(dst *image.Gray, face font.Face, s string, x, baseline float64,
	src image.Image, bold bool) {
	m := face.Metrics()
	tw := int(measure(face, s)) + 4
	th := int(m.Height/64) + 4
	if tw <= 4 || th <= 4 {
		return
	}
	tmp := image.NewGray(image.Rect(0, 0, tw, th))
	for i := range tmp.Pix {
		tmp.Pix[i] = 255
	}
	d := font.Drawer{Dst: tmp, Src: src, Face: face,
		Dot: fixed.Point26_6{X: 0, Y: fixed.Int26_6(float64(m.Ascent))}}
	d.DrawString(s)
	if bold {
		d.Dot = fixed.Point26_6{X: 64, Y: fixed.Int26_6(float64(m.Ascent))}
		d.DrawString(s)
	}

	const shear = 0.20
	top := int(baseline-float64(m.Ascent/64)) - 2
	for yy := 0; yy < th; yy++ {
		dx := int(float64(th-1-yy) * shear)
		for xx := 0; xx < tw; xx++ {
			v := tmp.GrayAt(xx, yy).Y
			if v > 200 {
				continue
			}
			px, py := int(x)+xx+dx, top+yy
			if image.Pt(px, py).In(dst.Bounds()) {
				dst.SetGray(px, py, color.Gray{Y: v})
			}
		}
	}
}

// drawHLine 画一条水平线（下划线用）
func drawHLine(dst *image.Gray, x0, x1, y int, src image.Image) {
	if y < 0 || y >= dst.Bounds().Dy() {
		return
	}
	g, _, _, _ := src.At(0, 0).RGBA()
	for x := x0; x < x1; x++ {
		if x >= 0 && x < dst.Bounds().Dx() {
			dst.SetGray(x, y, color.Gray{Y: uint8(g >> 8)})
		}
	}
}

// parseGray 把 #RRGGBB 转成灰度；热敏打印机只能打黑白，深色统一按黑处理
func parseGray(hex string) (color.Gray, bool) {
	if len(hex) != 7 || hex[0] != '#' {
		return color.Gray{}, false
	}
	var r, g, b int
	if _, err := fmt.Sscanf(hex[1:], "%02x%02x%02x", &r, &g, &b); err != nil {
		return color.Gray{}, false
	}
	lum := 0.299*float64(r) + 0.587*float64(g) + 0.114*float64(b)
	if lum < 96 {
		return color.Gray{Y: 0}, true
	}
	return color.Gray{Y: uint8(lum)}, true
}

// wrapTextSpaced 按宽度折行，考虑字间距
func wrapTextSpaced(face font.Face, text string, maxW, spacing float64) []string {
	if spacing == 0 {
		return wrapText(face, text, maxW)
	}
	var lines []string
	for _, para := range strings.Split(text, "\n") {
		var cur []rune
		for _, r := range para {
			cur = append(cur, r)
			if measureSpaced(face, string(cur), spacing) > maxW && len(cur) > 1 {
				lines = append(lines, string(cur[:len(cur)-1]))
				cur = []rune{r}
			}
		}
		lines = append(lines, string(cur))
	}
	if len(lines) == 0 {
		lines = []string{""}
	}
	return lines
}

// measureSpaced 计算带字间距的文本宽度
func measureSpaced(face font.Face, s string, spacing float64) float64 {
	n := len([]rune(s))
	if n == 0 {
		return 0
	}
	return measure(face, s) + spacing*float64(n-1)
}

// autoFitSizeFor 按字体族计算能整行放下的字号
func autoFitSizeFor(family string, sizePt float64, text string, maxW float64) float64 {
	const minPt = 5.0
	for sizePt > minPt {
		f, err := NewFaceFor(family, sizePt)
		if err != nil {
			return sizePt
		}
		w := measure(f, text)
		f.Close()
		if w <= maxW {
			return sizePt
		}
		next := sizePt * maxW / w * 0.96
		if next >= sizePt-0.05 {
			break
		}
		sizePt = next
	}
	if sizePt < minPt {
		return minPt
	}
	return sizePt
}

func measure(f font.Face, s string) float64 {
	var w fixed.Int26_6
	for _, r := range s {
		a, _ := f.GlyphAdvance(r)
		w += a
	}
	return float64(w) / 64.0
}

// autoFitSize 计算能整行放进 maxW 的字号（最小 6 磅）
func autoFitSize(sizePt float64, text string, maxW float64) float64 {
	const minPt = 6.0
	for sizePt > minPt {
		f, err := newFace(sizePt)
		if err != nil {
			return sizePt
		}
		w := measure(f, text)
		f.Close()
		if w <= maxW {
			return sizePt
		}
		next := sizePt * maxW / w * 0.96
		if next >= sizePt-0.05 {
			break
		}
		sizePt = next
	}
	if sizePt < minPt {
		return minPt
	}
	return sizePt
}

// wrapText 按像素宽度折行，中英文都按字符切
func wrapText(f font.Face, text string, maxW float64) []string {
	var lines []string
	for _, para := range strings.Split(text, "\n") {
		if para == "" {
			lines = append(lines, "")
			continue
		}
		var cur strings.Builder
		curW := 0.0
		for _, r := range para {
			a, _ := f.GlyphAdvance(r)
			aw := float64(a) / 64.0
			if curW+aw > maxW && cur.Len() > 0 {
				lines = append(lines, cur.String())
				cur.Reset()
				curW = 0
			}
			cur.WriteRune(r)
			curW += aw
		}
		lines = append(lines, cur.String())
	}
	return lines
}
