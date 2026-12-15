package server

// design.go 画布编辑器提交的排版数据 → 渲染模板 → 打印/预览

import (
	"bytes"
	"fmt"
	"image/png"
	"net/http"

	"t50/internal/proto"
	"t50/internal/render"
)

// DesignObj 画布上的一个对象
type DesignObj struct {
	Text      string  `json:"text"`
	X         float64 `json:"x"`
	Y         float64 `json:"y"`
	W         float64 `json:"w"`
	H         float64 `json:"h"`
	Size      float64 `json:"size"`
	Bold      bool    `json:"bold"`
	Italic    bool    `json:"italic"`
	Underline bool    `json:"underline"`
	Align     string  `json:"align"`
	Letter    float64 `json:"letter"`
	Line      float64 `json:"line"`
	Script    string  `json:"script"`
	Font      string  `json:"font"`
	Color     string  `json:"color"`
}

// DesignReq 编辑器请求体
type DesignReq struct {
	Template string      `json:"template"`
	Media    string      `json:"media"`
	Objects  []DesignObj `json:"objects"`
	Copies   int         `json:"copies"`
}

// toTemplate 把编辑器排版转成渲染模板
func (d *DesignReq) toTemplate() (*render.Template, error) {
	t, err := render.Get(d.Template)
	if err != nil {
		return nil, fmt.Errorf("模板不存在: %s", d.Template)
	}
	nt := *t
	nt.Elements = nil
	for _, o := range d.Objects {
		if o.Text == "" {
			continue
		}
		nt.Elements = append(nt.Elements, render.Element{
			Type: "text", Text: o.Text,
			X: o.X, Y: o.Y, W: o.W, H: o.H,
			Size: o.Size, Bold: o.Bold, Align: o.Align, VAlign: "middle",
			Italic: o.Italic, Underline: o.Underline,
			LetterSpacing: o.Letter, LineSpacing: o.Line,
			Script: o.Script, FontFamily: o.Font, Color: o.Color,
		})
	}
	return &nt, nil
}

// handlePreviewDesign 返回渲染后的 PNG
func handlePreviewDesign(w http.ResponseWriter, r *http.Request) {
	var q DesignReq
	if err := decodeJSON(w, r, &q); err != nil {
		writeErr(w, 400, err)
		return
	}
	t, err := q.toTemplate()
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	img, err := render.Render(t, nil)
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	var buf bytes.Buffer
	png.Encode(&buf, img) //nolint:errcheck
	w.Header().Set("Content-Type", "image/png")
	w.Write(buf.Bytes())
}

// handlePrintDesign 打印编辑器排版
func handlePrintDesign(w http.ResponseWriter, r *http.Request) {
	var q DesignReq
	if err := decodeJSON(w, r, &q); err != nil {
		writeErr(w, 400, err)
		return
	}
	t, err := q.toTemplate()
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	img, err := render.Render(t, nil)
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	opts := proto.DefaultOptions()
	blocks, err := proto.BuildLabelBlocks(img, opts)
	if err != nil {
		writeErr(w, 500, err)
		return
	}

	copies := clampCopies(q.Copies)

	printMu.Lock()
	defer printMu.Unlock()

	record := JobRecord{Time: nowString(), Template: q.Template, Copies: copies}
	if dry {
		record.OK = true
		record.Label = fmt.Sprintf("%dx%d", img.Bounds().Dx(), img.Bounds().Dy())
		appendHistory(record)
		writePrintResult(w, copies, record.Label, len(blocks), true)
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

	for i := 0; i < copies; i++ {
		opts.Rehome = i == 0
		job := &proto.Job{Dev: dev, Blocks: blocks, Opts: opts}
		if err := job.Run(); err != nil {
			record.Error = err.Error()
			appendHistory(record)
			writeErr(w, 500, err)
			return
		}
	}
	record.OK = true
	record.Label = fmt.Sprintf("%dx%d", img.Bounds().Dx(), img.Bounds().Dy())
	appendHistory(record)
	writePrintResult(w, copies, record.Label, len(blocks), false)
}
