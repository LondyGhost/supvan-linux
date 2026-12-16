// Package server 提供 HTTP API（打印/预览/状态），不含任何页面。
package server

import (
	"bytes"
	"crypto/subtle"
	"encoding/json"
	"fmt"
	"image/png"
	"log"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"sync"
	"time"

	"t50/internal/proto"
	"t50/internal/render"
)

var (
	printMu  sync.Mutex
	devPath  string
	authKey  string
	dry      bool
	histPath string
	histMu   sync.Mutex
	history  []JobRecord
)

// JobRecord 打印历史
type JobRecord struct {
	Time     string            `json:"time"`
	Template string            `json:"template"`
	Values   map[string]string `json:"values,omitempty"`
	Text     string            `json:"text,omitempty"`
	Copies   int               `json:"copies"`
	Label    string            `json:"label"`
	OK       bool              `json:"ok"`
	Error    string            `json:"error,omitempty"`
}

func loadHistory() {
	dir := os.Getenv("T50_DATA")
	if dir == "" {
		dir, _ = os.Getwd()
	}
	histPath = filepath.Join(dir, "history.json")
	b, err := os.ReadFile(histPath)
	if err != nil {
		return
	}
	var h []JobRecord
	if json.Unmarshal(b, &h) == nil {
		history = h
	}
}

func appendHistory(r JobRecord) {
	histMu.Lock()
	defer histMu.Unlock()
	history = append(history, r)
	if len(history) > 500 {
		history = history[len(history)-500:]
	}
	if b, err := json.MarshalIndent(history, "", " "); err == nil {
		os.WriteFile(histPath, b, 0644)
	}
}

// Run 启动服务
func Run(host string, port int, device string, auth string) error {
	return RunTLS(host, port, device, auth, "", "")
}

// RunTLS 启动服务；certFile/keyFile 非空则走 HTTPS。
//
// 走 Cloudflare Tunnel 时隧道在边缘终止 TLS，本地可以继续 HTTP（隧道->localhost 明文）
// 也可以本地 HTTPS 再交给隧道（加密到隧道进程），两种都支持。
func RunTLS(host string, port int, device string, auth, certFile, keyFile string) error {
	devPath = device
	authKey = auth
	loadHistory()
	// 模拟模式：T50_DRYRUN=1 或 device 为 "dryrun" 时不碰设备，
	// 只走渲染→分块→LZMA 全流程，用来在没接打印机时验证端到端链路。
	dry = device == "dryrun" || os.Getenv("T50_DRYRUN") == "1"
	if dry {
		log.Printf("模拟模式：不访问打印机，只校验渲染与协议数据")
	}
	mux := http.NewServeMux()
	mux.HandleFunc("/api/health", handleHealth)
	mux.HandleFunc("/api/templates", handleTemplates)
	mux.HandleFunc("/api/templates/", handleTemplate)
	mux.HandleFunc("/api/preview", handlePreview)
	mux.HandleFunc("/api/print", handlePrint)
	mux.HandleFunc("/api/print_text", handlePrint)
	mux.HandleFunc("/api/status", handleStatus)
	mux.HandleFunc("/api/groups", handleGroups)
	mux.HandleFunc("/api/thumb", handleThumb)
	mux.HandleFunc("/api/history", handleHistory)
	mux.HandleFunc("/api/preview_design", handlePreviewDesign)
	mux.HandleFunc("/api/print_design", handlePrintDesign)
	mux.HandleFunc("/api/preview_image", handleImagePreview)
	mux.HandleFunc("/api/print_image", handleImagePrint)
	// 根路径：GET 出个自述页，方便浏览器/健康检查
	mux.HandleFunc("/", handleRoot)

	addr := fmt.Sprintf("%s:%d", host, port)
	scheme := "http"
	if certFile != "" && keyFile != "" {
		scheme = "https"
	}
	log.Printf("硕方打印服务已启动: %s://%s", scheme, addr)
	var handler http.Handler = mux
	if authKey != "" {
		log.Printf("API 鉴权已开启（密钥长度 %d）", len(authKey))
		handler = withAuth(mux)
	}
	srv := &http.Server{Addr: addr, Handler: handler, ReadHeaderTimeout: 10 * time.Second}
	if scheme == "https" {
		return srv.ListenAndServeTLS(certFile, keyFile)
	}
	return srv.ListenAndServe()
}

// handleRoot 自述页：部署后浏览器一眼看到服务和打印机状态
func handleRoot(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	dev := devPath
	online := false
	if dry {
		dev = "dryrun"
	} else if p, err := proto.Find(); err == nil {
		dev = p
		if d, err := proto.Open(p); err == nil {
			online = true
			d.Close()
		}
	}
	writeJSON(w, 200, map[string]any{
		"service": "t50", "version": 2,
		"device": dev, "printer_online": online, "dry_run": dry,
		"api": []string{"/api/health", "/api/status", "/api/groups", "/api/templates",
			"/api/templates/<id>", "/api/thumb?id=", "/api/preview", "/api/print",
			"/api/print_text", "/api/print_design", "/api/preview_design",
			"/api/preview_image", "/api/print_image", "/api/history"},
		"auth": authKey != "",
	})
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Access-Control-Allow-Origin", "*")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(v)
}

// maxJSONBody 限制 JSON 请求体，避免超大排版数据占满内存。
const maxJSONBody = 4 << 20

func decodeJSON(w http.ResponseWriter, r *http.Request, v any) error {
	r.Body = http.MaxBytesReader(w, r.Body, maxJSONBody)
	return json.NewDecoder(r.Body).Decode(v)
}

// clampCopies 把份数限制在 1–99，防止单次请求无限连打。
func clampCopies(n int) int {
	if n < 1 {
		return 1
	}
	if n > 99 {
		return 99
	}
	return n
}

func writeErr(w http.ResponseWriter, code int, err error) {
	writeJSON(w, code, map[string]any{
		"ok": false, "status": "failed", "printed": false, "error": err.Error(), "message": err.Error(),
	})
}

// writeAuthErr 鉴权失败时同样带上打印结果字段，方便客户端统一提示。
func writeAuthErr(w http.ResponseWriter, code int, msg string) {
	writeJSON(w, code, map[string]any{
		"ok": false, "status": "failed", "printed": false, "error": msg, "message": msg,
	})
}

// writePrintResult 在打印任务结束后返回明确的结果，供客户端提示用户。
// printed=true 表示所有协议块已发送、设备回读空闲且无故障；不表示有纸张传感器级证明。
func writePrintResult(w http.ResponseWriter, copies int, label string, blocks int, dryRun bool) {
	status := "completed"
	printed := true
	message := "打印成功"
	if copies > 1 {
		message = fmt.Sprintf("打印成功，共 %d 张", copies)
	}
	if dryRun {
		status = "dry_run"
		printed = false
		message = "模拟模式：数据已生成，未实际打印"
	}
	writeJSON(w, 200, map[string]any{
		"ok": true, "status": status, "printed": printed, "dry_run": dryRun,
		"copies": copies, "label": label, "blocks": blocks, "message": message,
	})
}

func handleHealth(w http.ResponseWriter, r *http.Request) {
	writeJSON(w, 200, map[string]any{"ok": true, "service": "t50", "version": 2})
}

type tplInfo struct {
	ID          string         `json:"id"`
	Name        string         `json:"name"`
	Group       string         `json:"group"`
	Model       string         `json:"model"`
	WidthMM     float64        `json:"width_mm"`
	HeightMM    float64        `json:"height_mm"`
	Fields      []render.Field `json:"fields"`
	Shape       string         `json:"shape"`
	TailMM      float64        `json:"tail_mm"`
	TailWidthMM float64        `json:"tail_width_mm"`
	Fold        bool           `json:"fold"`
	Segments    int            `json:"segments"`
}

func handleTemplates(w http.ResponseWriter, r *http.Request) {
	list, err := render.List()
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	out := make([]tplInfo, 0, len(list))
	for _, t := range list {
		out = append(out, tplInfo{ID: t.ID, Name: t.Name, Group: t.Group, Model: t.Model,
			WidthMM: t.WidthMM, HeightMM: t.HeightMM, Fields: t.Fields(),
			Shape: t.Shape, TailMM: t.TailMM, TailWidthMM: t.TailWidthMM, Fold: t.Fold,
			Segments: t.Segs()})
	}
	writeJSON(w, 200, out)
}

func handleTemplate(w http.ResponseWriter, r *http.Request) {
	id := r.URL.Path[len("/api/templates/"):]
	t, err := render.Get(id)
	if err != nil {
		writeErr(w, 404, err)
		return
	}
	writeJSON(w, 200, tplInfo{ID: t.ID, Name: t.Name, Group: t.Group, Model: t.Model,
		WidthMM: t.WidthMM, HeightMM: t.HeightMM, Fields: t.Fields(),
		Shape: t.Shape, TailMM: t.TailMM, TailWidthMM: t.TailWidthMM, Fold: t.Fold,
		Segments: t.Segs()})
}

type printReq struct {
	Template string            `json:"template"`
	Values   map[string]string `json:"values"`
	Text     string            `json:"text"`
	Width    float64           `json:"width"`
	Height   float64           `json:"height"`
	Size     float64           `json:"size"`
	Align    string            `json:"align"`
	Bold     *bool             `json:"bold"`
	Border   bool              `json:"border"`
	Copies   int               `json:"copies"`
	Deepness int               `json:"deepness"`
	Speed    int               `json:"speed"`
}

func (q *printReq) template() (*render.Template, map[string]string, error) {
	if q.Template != "" {
		t, err := render.Get(q.Template)
		if err != nil {
			return nil, nil, err
		}
		vals := t.Defaults()
		for k, v := range q.Values {
			vals[k] = v
		}
		return t, vals, nil
	}
	if q.Width <= 0 {
		q.Width = 50
	}
	if q.Height <= 0 {
		q.Height = 30
	}
	if q.Size <= 0 {
		q.Size = 14
	}
	if q.Align == "" {
		q.Align = "center"
	}
	bold := true
	if q.Bold != nil {
		bold = *q.Bold
	}
	t := &render.Template{
		ID: "free", Name: "自由输入", WidthMM: q.Width, HeightMM: q.Height, Border: q.Border,
		Elements: []render.Element{{
			Type: "text", Text: q.Text,
			X: 2, Y: 2, W: q.Width - 4, H: q.Height - 4,
			Size: q.Size, Bold: bold, Align: q.Align, VAlign: "middle",
		}},
	}
	return t, map[string]string{}, nil
}

func handlePreview(w http.ResponseWriter, r *http.Request) {
	var q printReq
	if err := decodeJSON(w, r, &q); err != nil {
		writeErr(w, 400, err)
		return
	}
	t, vals, err := q.template()
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	img, err := render.Render(t, vals)
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	var buf bytes.Buffer
	if err := png.Encode(&buf, img); err != nil {
		writeErr(w, 500, err)
		return
	}
	w.Header().Set("Content-Type", "image/png")
	w.Header().Set("Access-Control-Allow-Origin", "*")
	w.Header().Set("Cache-Control", "no-store")
	w.Write(buf.Bytes())
}

func handlePrint(w http.ResponseWriter, r *http.Request) {
	var q printReq
	if err := decodeJSON(w, r, &q); err != nil {
		writeErr(w, 400, err)
		return
	}
	t, vals, err := q.template()
	if err != nil {
		writeErr(w, 400, err)
		return
	}
	img, err := render.Render(t, vals)
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	opts := proto.DefaultOptions()
	if q.Deepness >= 1 && q.Deepness <= 8 {
		opts.Deepness = q.Deepness
	}
	if q.Speed >= 20 && q.Speed <= 60 {
		opts.Speed = q.Speed
	}
	blocks, err := proto.BuildLabelBlocks(img, opts)
	if err != nil {
		writeErr(w, 500, err)
		return
	}

	printMu.Lock()
	defer printMu.Unlock()

	copies := clampCopies(q.Copies)
	record := JobRecord{Time: time.Now().Format("2006-01-02 15:04:05"),
		Template: q.Template, Values: q.Values, Text: q.Text, Copies: copies}
	if dry {
		record.OK = true
		record.Label = strconv.Itoa(img.Bounds().Dx()) + "x" + strconv.Itoa(img.Bounds().Dy())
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
		job := &proto.Job{Dev: dev, Blocks: blocks, Opts: opts, Log: func(s string) { log.Println(s) }}
		if err := job.Run(); err != nil {
			record.Error = err.Error()
			appendHistory(record)
			writeErr(w, 500, err)
			return
		}
		if i+1 < copies {
			time.Sleep(800 * time.Millisecond)
		}
	}
	record.OK = true
	record.Label = strconv.Itoa(img.Bounds().Dx()) + "x" + strconv.Itoa(img.Bounds().Dy())
	appendHistory(record)
	writePrintResult(w, copies, record.Label, len(blocks), false)
}

// handleGroups 返回分类列表与每类数量
func handleGroups(w http.ResponseWriter, r *http.Request) {
	list, err := render.List()
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	type g struct {
		Name  string `json:"name"`
		Count int    `json:"count"`
	}
	seen := map[string]int{}
	var order []string
	for _, t := range list {
		if _, ok := seen[t.Group]; !ok {
			order = append(order, t.Group)
		}
		seen[t.Group]++
	}
	out := make([]g, 0, len(order))
	for _, name := range order {
		out = append(out, g{name, seen[name]})
	}
	writeJSON(w, 200, out)
}

// handleThumb 单个模板的缩略图
func handleThumb(w http.ResponseWriter, r *http.Request) {
	id := r.URL.Query().Get("id")
	t, err := render.Get(id)
	if err != nil {
		writeErr(w, 404, err)
		return
	}
	img, err := render.Render(t, t.Defaults())
	if err != nil {
		writeErr(w, 500, err)
		return
	}
	var buf bytes.Buffer
	png.Encode(&buf, img)
	w.Header().Set("Content-Type", "image/png")
	w.Header().Set("Cache-Control", "max-age=86400")
	w.Write(buf.Bytes())
}

func handleStatus(w http.ResponseWriter, r *http.Request) {
	if dry {
		writeJSON(w, 200, map[string]any{"online": false, "dry_run": true, "image_media": true,
			"error": "模拟模式：打印机未接入"})
		return
	}
	printMu.Lock()
	defer printMu.Unlock()
	path := devPath
	if path == "" {
		var err error
		if path, err = proto.Find(); err != nil {
			writeJSON(w, 200, map[string]any{"online": false, "error": err.Error()})
			return
		}
	}
	dev, err := proto.Open(path)
	if err != nil {
		writeJSON(w, 200, map[string]any{"online": false, "error": err.Error()})
		return
	}
	defer dev.Close()
	resp, err := dev.Cmd(proto.CmdInquirySta, 0, 0, false)
	if err != nil || len(resp) < 4 {
		writeJSON(w, 200, map[string]any{"online": false, "error": "打印机状态无应答"})
		return
	}
	st := proto.ParseStatus(resp)
	out := map[string]any{"online": true, "raw": fmt.Sprintf("%x", resp), "image_media": true}
	b, _ := json.Marshal(st)
	var m map[string]any
	json.Unmarshal(b, &m)
	for k, v := range m {
		out[k] = v
	}
	state, message := statusSummary(st)
	out["state"], out["message"] = state, message
	writeJSON(w, 200, out)
}

// withAuth API 鉴权：除自述页和健康检查外都要带 X-API-Key。
// 不接受 URL 查询参数传密钥，避免密钥进入访问日志和浏览器历史。
func withAuth(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		open := map[string]bool{"/": true, "/api/health": true}
		if open[r.URL.Path] {
			next.ServeHTTP(w, r)
			return
		}
		key := r.Header.Get("X-API-Key")
		if subtle.ConstantTimeCompare([]byte(key), []byte(authKey)) != 1 {
			writeAuthErr(w, 401, "需要 API 密钥")
			return
		}
		next.ServeHTTP(w, r)
	})
}

// handleHistory 打印历史
func handleHistory(w http.ResponseWriter, r *http.Request) {
	histMu.Lock()
	defer histMu.Unlock()
	limit := 50
	if v, err := strconv.Atoi(r.URL.Query().Get("limit")); err == nil && v > 0 {
		limit = v
	}
	start := len(history) - limit
	if start < 0 {
		start = 0
	}
	out := make([]JobRecord, 0, len(history)-start)
	for i := len(history) - 1; i >= start; i-- {
		out = append(out, history[i])
	}
	writeJSON(w, 200, out)
}

// nowString 当前时间字符串
func nowString() string { return time.Now().Format("2006-01-02 15:04:05") }

// statusSummary 把设备状态位翻译成客户端可直接显示的结果。
func statusSummary(st proto.Status) (string, string) {
	switch {
	case st.LoamCakeOpen:
		return "cover_open", "打印机仓盖打开"
	case st.HeadTempHigh:
		return "head_hot", "打印头过热"
	case st.LabelNoMore:
		return "label_empty", "耗材已用完"
	case st.LabelNotInstalled:
		return "label_not_installed", "未装耗材或标签纸"
	case st.LabelReadWriteErr || st.LabelModeError || st.LabelTECOError:
		return "label_error", "标签耗材异常"
	default:
		return "ready", "打印机就绪"
	}
}
