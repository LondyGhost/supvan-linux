package server

// image.go 图片打印：手机拍照/相册 → PNG → 缩放进标签画布 → 打印或预览。

import (
	"bytes"
	"errors"
	"image"
	"image/color"
	"image/draw"
	_ "image/gif"
	_ "image/jpeg"
	"image/png"
	"io"
	"net/http"
	"net/url"
	"strconv"
	"strings"

	"t50/internal/proto"
	"t50/internal/render"
)

var errBadImageSize = errors.New("标签尺寸非法")

// 单张标签最长 1m；超过这个范围通常是参数错误或恶意请求。
const maxLabelHeightMM = 1000

// composeImage 把上传图片按 contain/cover/stretch 放进 width×height(mm) 的白底画布。
func composeImage(src image.Image, wMM, hMM float64, fit string) *image.Gray {
	w := int(wMM*render.DPI + 0.5)
	h := int(hMM*render.DPI + 0.5)
	if w > render.HeadMax {
		w = render.HeadMax
	}
	if w <= 0 || h <= 0 || hMM > maxLabelHeightMM {
		return nil
	}
	canvas := image.NewRGBA(image.Rect(0, 0, w, h))
	draw.Draw(canvas, canvas.Bounds(), &image.Uniform{color.White}, image.Point{}, draw.Src)

	sb := src.Bounds()
	sw, sh := float64(sb.Dx()), float64(sb.Dy())
	if sw <= 0 || sh <= 0 {
		return nil
	}
	var dw, dh float64
	switch fit {
	case "stretch":
		dw, dh = float64(w), float64(h)
	case "cover":
		s := max2(float64(w)/sw, float64(h)/sh)
		dw, dh = sw*s, sh*s
	default: // contain
		s := min2(float64(w)/sw, float64(h)/sh)
		dw, dh = sw*s, sh*s
	}
	dx := (float64(w) - dw) / 2
	dy := (float64(h) - dh) / 2
	drawScaled(canvas, src, dx, dy, dw, dh)

	gray := image.NewGray(canvas.Bounds())
	draw.Draw(gray, gray.Bounds(), canvas, image.Point{}, draw.Src)
	return gray
}

// drawScaled 最近邻缩放绘制（标签点阵足够，省依赖）
func drawScaled(dst *image.RGBA, src image.Image, x, y, w, h float64) {
	sb := src.Bounds()
	sw, sh := float64(sb.Dx()), float64(sb.Dy())
	if w <= 0 || h <= 0 || sw <= 0 || sh <= 0 {
		return
	}
	db := dst.Bounds()
	for py := int(y); py < int(y+h); py++ {
		if py < db.Min.Y || py >= db.Max.Y {
			continue
		}
		sy := sb.Min.Y + int((float64(py)-y)/h*sh)
		if sy >= sb.Max.Y {
			sy = sb.Max.Y - 1
		}
		for px := int(x); px < int(x+w); px++ {
			if px < db.Min.X || px >= db.Max.X {
				continue
			}
			sx := sb.Min.X + int((float64(px)-x)/w*sw)
			if sx >= sb.Max.X {
				sx = sb.Max.X - 1
			}
			r, g, b, a := src.At(sx, sy).RGBA()
			if a == 0 {
				continue
			}
			dst.Set(px, py, color.RGBA{uint8(r >> 8), uint8(g >> 8), uint8(b >> 8), 0xff})
		}
	}
}

func qFloat(r *http.Request, key string, def float64) float64 {
	if v, err := strconv.ParseFloat(r.URL.Query().Get(key), 64); err == nil && v > 0 {
		return v
	}
	return def
}

// handleImagePreview POST /api/preview_image?width=50&height=30&fit=contain
// body = 原始图片字节（PNG/JPEG，服务端按 Content-Type 解）
func handleImagePreview(w http.ResponseWriter, r *http.Request) {
	img, err := decodeBodyImage(r)
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	wMM := qFloat(r, "width", 50)
	hMM := qFloat(r, "height", 30)
	g := composeImage(img, wMM, hMM, r.URL.Query().Get("fit"))
	if g == nil {
		writeErr(w, 400, errBadImageSize)
		return
	}
	var buf bytes.Buffer
	if err := png.Encode(&buf, g); err != nil {
		writeErr(w, 500, err)
		return
	}
	w.Header().Set("Content-Type", "image/png")
	w.Header().Set("Cache-Control", "no-store")
	w.Write(buf.Bytes())
}

// handleImagePrint POST /api/print_image?width=50&height=30&fit=contain&copies=1&deepness=4&speed=60
// 可选：paper=gap|continuous，连续纸支持 gap（毫米）及 more=1（还有后续批次）。
func handleImagePrint(w http.ResponseWriter, r *http.Request) {
	img, err := decodeBodyImage(r)
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	wMM := qFloat(r, "width", 50)
	hMM := qFloat(r, "height", 30)
	g := composeImage(img, wMM, hMM, r.URL.Query().Get("fit"))
	if g == nil {
		writeErr(w, 400, errBadImageSize)
		return
	}
	copies := 1
	if v, err := strconv.Atoi(r.URL.Query().Get("copies")); err == nil {
		copies = clampCopies(v)
	}
	q := r.URL.Query()
	opts, more, err := imageMedia(q)
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	if v, err := strconv.Atoi(q.Get("deepness")); err == nil && v >= 1 && v <= 8 {
		opts.Deepness = v
	}
	if v, err := strconv.Atoi(q.Get("speed")); err == nil && v >= 20 && v <= 60 {
		opts.Speed = v
	}
	batch, err := imageBatch(g, opts, copies, more)
	if err != nil {
		writeErr(w, 500, err)
		return
	}

	printMu.Lock()
	defer printMu.Unlock()

	label := strconv.Itoa(g.Bounds().Dx()) + "x" + strconv.Itoa(g.Bounds().Dy())
	record := JobRecord{Time: nowString(), Text: "[image]", Copies: copies, Label: label}
	if dry {
		record.OK = true
		appendHistory(record)
		writePrintResult(w, copies, label, len(batch[0]), true)
		return
	}

	path := devPath
	if path == "" {
		if path, err = proto.Find(); err != nil {
			writeErr(w, 503, err)
			return
		}
	}
	dev, err := proto.Open(path)
	if err != nil {
		writeErr(w, 503, err)
		return
	}
	defer dev.Close()

	for i, blocks := range batch {
		opts.Rehome = i == 0 && opts.PaperType != 0
		job := &proto.Job{Dev: dev, Blocks: blocks, Opts: opts}
		if err := job.Run(); err != nil {
			record.Error = err.Error()
			appendHistory(record)
			writeErr(w, 500, err)
			return
		}
	}
	record.OK = true
	appendHistory(record)
	writePrintResult(w, copies, label, len(batch[0]), false)
}

func imageMedia(q url.Values) (proto.Options, bool, error) {
	opts := proto.DefaultOptions()
	if len(q["paper"]) > 1 || len(q["gap"]) > 1 || len(q["more"]) > 1 {
		return opts, false, errors.New("耗材参数不能重复")
	}
	if q.Has("paper") {
		switch strings.ToLower(q.Get("paper")) {
		case "continuous":
			opts.PaperType = 0
		case "gap":
			opts.PaperType = 1
		case "blackmark":
			return opts, false, errors.New("T50Pro 暂不支持黑标定位")
		default:
			return opts, false, errors.New("耗材类型仅支持 gap 或 continuous")
		}
		opts.SetMat = true
		opts.MatCode = proto.MaterialCode(opts.PaperType)
		opts.StartParam = opts.MatCode
	}
	if q.Has("gap") {
		gap, err := strconv.Atoi(q.Get("gap"))
		if err != nil || gap < 0 || gap > 100 {
			return opts, false, errors.New("间隙间隔应为 0–100 的整数，单位毫米")
		}
		opts.GapMM = gap
	}
	if q.Has("more") && q.Get("more") != "0" && q.Get("more") != "1" {
		return opts, false, errors.New("more 仅支持 0 或 1")
	}
	more := q.Get("more") == "1"
	if opts.PaperType != 0 && (opts.GapMM > 0 || more) {
		return opts, false, errors.New("只有连续纸支持手动间隔，间隙纸由设备定位")
	}
	return opts, more, nil
}

// 同批共用点阵，只在任务末张去掉补白。分批处和不同标签之间都只留一次间隔。
func imageBatch(g *image.Gray, opts proto.Options, copies int, more bool) ([][][]byte, error) {
	if copies == 1 && !more {
		opts.GapMM = 0
	}
	blocks, err := proto.BuildLabelBlocks(g, opts)
	if err != nil {
		return nil, err
	}
	batch := make([][][]byte, copies)
	for i := range batch {
		batch[i] = blocks
	}
	if opts.GapMM > 0 && !more {
		opts.GapMM = 0
		batch[copies-1], err = proto.BuildLabelBlocks(g, opts)
	}
	return batch, err
}

func decodeBodyImage(r *http.Request) (image.Image, error) {
	const maxImageBytes = 64 << 20
	data, err := io.ReadAll(io.LimitReader(r.Body, maxImageBytes+1))
	if err != nil {
		return nil, err
	}
	if len(data) > maxImageBytes {
		return nil, errors.New("图片超过 64MB")
	}
	cfg, _, err := image.DecodeConfig(bytes.NewReader(data))
	if err != nil {
		return nil, err
	}
	if cfg.Width <= 0 || cfg.Height <= 0 {
		return nil, errors.New("图片尺寸非法")
	}
	if int64(cfg.Width)*int64(cfg.Height) > 40_000_000 {
		return nil, errors.New("图片像素过大")
	}
	img, _, err := image.Decode(bytes.NewReader(data))
	return img, err
}

func min2(a, b float64) float64 {
	if a < b {
		return a
	}
	return b
}

func max2(a, b float64) float64 {
	if a > b {
		return a
	}
	return b
}
