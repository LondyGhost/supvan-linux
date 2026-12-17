// supvan-server：硕方 T50Pro 本地 / 远程打印服务
//
//	supvan-server list                                列出模板
//	supvan-server show <id>                           查看模板字段
//	supvan-server print --template <id> --set k=v     按模板打印
//	supvan-server print --text "文字" --width 50 --height 30
//	supvan-server preview --template <id> --out p.png 只出预览图
//	supvan-server status                              打印机状态
//	supvan-server serve --port 8848                   启动 HTTP 服务（手机端接入）
//	supvan-server gui                                 启动服务并打开浏览器
package main

import (
	"encoding/json"
	"flag"
	"fmt"
	"image"
	"image/png"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"t50/internal/config"
	"t50/internal/proto"
	"t50/internal/render"
	"t50/internal/server"
)

const version = "2.0.0"

func main() {
	// 不带参数（双击运行时）打印用法
	if len(os.Args) < 2 {
		usage()
		return
	}
	cmd := os.Args[1]
	args := os.Args[2:]

	var err error
	switch cmd {
	case "list":
		err = cmdList()
	case "show":
		err = cmdShow(args)
	case "print":
		err = cmdPrint(args, true)
	case "preview":
		err = cmdPrint(args, false)
	case "status":
		err = cmdStatus(args)
	case "serve":
		err = cmdServe(args)
	case "certgen":
		err = cmdCertGen(args)
	case "version", "-v", "--version":
		fmt.Println("supvan-server", version)
	case "help", "-h", "--help":
		usage()
	default:
		fmt.Fprintf(os.Stderr, "未知命令: %s\n\n", cmd)
		usage()
		os.Exit(2)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "错误:", err)
		os.Exit(1)
	}
}

func usage() {
	fmt.Print(`supvan-server ` + version + ` — 硕方 T50Pro 打印服务

用法:
  supvan-server list                              列出模板
  supvan-server show <模板ID>                      查看模板字段
  supvan-server print --template <ID> --set k=v   按模板打印
  supvan-server print --text "文字"                直接打文字
  supvan-server preview --template <ID> --out p.png 只出预览图
  supvan-server status                            打印机状态
  supvan-server serve --port 8848                 启动 HTTP API 服务（默认只监听 127.0.0.1）
  supvan-server serve --host 0.0.0.0 --auth <密钥>       局域网访问（务必设密钥）
  supvan-server serve --tls-cert c.pem --tls-key k.pem   HTTPS
  supvan-server certgen --host print.example.com  生成自签名证书

print/preview 参数:
  --template <ID>   模板 ID
  --set k=v         字段值，可重复
  --text <文字>      不套模板
  --width <mm>      视觉宽度，默认 50
  --height <mm>     视觉高度，默认 30
  --size <磅>        字号，默认 14
  --align <方向>     left|center|right，默认 center
  --bold            加粗（默认 true）
  --border          加边框
  --copies <n>      份数
  --deepness <1-8>  浓度，默认 4
  --speed <20-60>   速度，默认 60
  --device <路径>    HID 设备路径
  --dry-run         只生成数据不发送
  --json            以 JSON 输出模板信息
`)
}

// ---------------------------------------------------------------- 命令

func cmdList() error {
	list, err := render.List()
	if err != nil {
		return err
	}
	fmt.Printf("%-22s %-20s %s\n", "ID", "名称", "尺寸")
	fmt.Println(strings.Repeat("-", 56))
	for _, t := range list {
		fmt.Printf("%-22s %-20s %.0f×%.0fmm\n", t.ID, t.Name, t.WidthMM, t.HeightMM)
	}
	return nil
}

func cmdShow(args []string) error {
	if len(args) < 1 {
		return fmt.Errorf("用法: t50 show <模板ID>")
	}
	t, err := render.Get(args[0])
	if err != nil {
		return err
	}
	fmt.Printf("%s  (%.0f×%.0fmm)\n", t.Name, t.WidthMM, t.HeightMM)
	fmt.Println(strings.Repeat("-", 40))
	for _, f := range t.Fields() {
		fmt.Printf("  %-12s %-8s 默认: %s\n", f.Key, f.Label, f.Default)
	}
	return nil
}

type setFlag map[string]string

func (s setFlag) String() string { return "" }
func (s setFlag) Set(v string) error {
	i := strings.Index(v, "=")
	if i < 0 {
		return fmt.Errorf("--set 格式应为 key=value: %s", v)
	}
	s[v[:i]] = v[i+1:]
	return nil
}

func cmdPrint(args []string, doPrint bool) error {
	fs := flag.NewFlagSet("print", flag.ExitOnError)
	tplID := fs.String("template", "", "模板 ID")
	text := fs.String("text", "", "直接打印的文字")
	sets := setFlag{}
	fs.Var(sets, "set", "字段值 k=v")
	width := fs.Float64("width", 50, "视觉宽度 mm")
	height := fs.Float64("height", 30, "视觉高度 mm")
	size := fs.Float64("size", 14, "字号")
	align := fs.String("align", "center", "对齐")
	bold := fs.Bool("bold", true, "加粗")
	border := fs.Bool("border", false, "边框")
	copies := fs.Int("copies", 1, "份数")
	deepness := fs.Int("deepness", 4, "浓度")
	speed := fs.Int("speed", 60, "速度")
	device := fs.String("device", "", "HID 设备路径")
	save := fs.String("save", "", "保存预览图")
	out := fs.String("out", "preview.png", "预览输出路径")
	dryRun := fs.Bool("dry-run", false, "只生成不发送")
	asJSON := fs.Bool("json", false, "JSON 输出")
	fs.Parse(args)

	var tpl *render.Template
	vals := map[string]string{}
	if *tplID != "" {
		t, err := render.Get(*tplID)
		if err != nil {
			return err
		}
		tpl = t
		vals = t.Defaults()
		for k, v := range sets {
			vals[k] = v
		}
	} else if *text != "" {
		tpl = &render.Template{
			ID: "free", Name: "自由输入", WidthMM: *width, HeightMM: *height, Border: *border,
			Elements: []render.Element{{
				Type: "text", Text: *text,
				X: 2, Y: 2, W: *width - 4, H: *height - 4,
				Size: *size, Bold: *bold, Align: *align, VAlign: "middle",
			}},
		}
	} else {
		return fmt.Errorf("需要 --template 或 --text")
	}

	img, err := render.Render(tpl, vals)
	if err != nil {
		return err
	}

	if !doPrint {
		if err := savePNG(img, *out); err != nil {
			return err
		}
		fmt.Printf("已保存 %s  (%d×%d)\n", *out, img.Bounds().Dx(), img.Bounds().Dy())
		return nil
	}

	if *save != "" {
		if err := savePNG(img, *save); err != nil {
			return err
		}
		fmt.Printf("预览已保存: %s\n", *save)
	}

	opts := proto.DefaultOptions()
	opts.Deepness = *deepness
	opts.Speed = *speed
	blocks, err := proto.BuildLabelBlocks(img, opts)
	if err != nil {
		return err
	}
	if *asJSON {
		info, err := json.Marshal(tpl)
		if err != nil {
			return err
		}
		fmt.Println(string(info))
	} else {
		fmt.Printf("标签 %.0f×%.0fmm，头轴 %d 点，走纸 %d 行，%d 块\n",
			tpl.WidthMM, tpl.HeightMM, img.Bounds().Dx(), img.Bounds().Dy(), len(blocks))
	}

	if *dryRun {
		total := 0
		for _, b := range blocks {
			total += len(b)
		}
		fmt.Printf("dry-run：共 %d 字节，未发送\n", total)
		return nil
	}

	path := *device
	if path == "" {
		if path, err = proto.Find(); err != nil {
			return err
		}
	}
	dev, err := proto.Open(path)
	if err != nil {
		return err
	}
	defer dev.Close()
	fmt.Println("设备:", path)

	for i := 0; i < *copies; i++ {
		opts.Rehome = i == 0
		if *copies > 1 {
			fmt.Printf("--- 第 %d/%d 份 ---\n", i+1, *copies)
		}
		job := &proto.Job{Dev: dev, Blocks: blocks, Opts: opts, Verbose: true,
			Log: func(s string) { fmt.Println("  " + s) }}
		if err := job.Run(); err != nil {
			return err
		}
		if i+1 < *copies {
			time.Sleep(800 * time.Millisecond)
		}
	}
	fmt.Println("打印完成")
	return nil
}

// cmdCertGen 生成自签名证书（直连 HTTPS / 不走 CF 隧道时用）
//
//	t50 certgen --out ./tls --host print.example.com --days 825
func cmdCertGen(args []string) error {
	fs := flag.NewFlagSet("certgen", flag.ExitOnError)
	out := fs.String("out", "./tls", "输出目录（生成 cert.pem / key.pem）")
	host := fs.String("host", "localhost", "证书里的主机名/域名（可逗号分隔多个）")
	days := fs.Int("days", 825, "有效期天数")
	fs.Parse(args)

	hosts := strings.Split(*host, ",")
	for i := range hosts {
		hosts[i] = strings.TrimSpace(hosts[i])
	}
	key, cert, err := server.GenSelfSigned(hosts, *days)
	if err != nil {
		return err
	}
	if err := os.MkdirAll(*out, 0700); err != nil {
		return err
	}
	kp := filepath.Join(*out, "key.pem")
	cp := filepath.Join(*out, "cert.pem")
	if err := os.WriteFile(kp, key, 0600); err != nil {
		return err
	}
	if err := os.WriteFile(cp, cert, 0644); err != nil {
		return err
	}
	fmt.Printf("已生成证书:\n  证书 %s\n  私钥 %s\n  覆盖主机 %s\n  有效期 %d 天\n",
		cp, kp, strings.Join(hosts, ", "), *days)
	fmt.Println("启动: t50 serve --port 8848 --tls-cert " + cp + " --tls-key " + kp)
	return nil
}

func savePNG(img image.Image, path string) error {
	f, err := os.Create(path)
	if err != nil {
		return err
	}
	defer f.Close()
	return png.Encode(f, img)
}

func cmdStatus(args []string) error {
	fs := flag.NewFlagSet("status", flag.ExitOnError)
	device := fs.String("device", "", "HID 设备路径")
	asJSON := fs.Bool("json", false, "JSON 输出")
	fs.Parse(args)

	path := *device
	var err error
	if path == "" {
		if path, err = proto.Find(); err != nil {
			return err
		}
	}
	dev, err := proto.Open(path)
	if err != nil {
		return err
	}
	defer dev.Close()

	resp, _ := dev.Cmd(proto.CmdInquirySta, 0, 0, false)
	st := proto.ParseStatus(resp)
	if *asJSON {
		b, _ := json.MarshalIndent(st, "", "  ")
		fmt.Println(string(b))
		return nil
	}
	fmt.Println("设备:", path)
	fmt.Printf("  在线        %v\n", true)
	fmt.Printf("  正在打印    %v\n", st.Printing)
	fmt.Printf("  设备忙      %v\n", st.DeviceBusy)
	fmt.Printf("  耗材用完    %v\n", st.LabelNoMore)
	fmt.Printf("  未装耗材    %v\n", st.LabelNotInstalled)
	fmt.Printf("  仓盖打开    %v\n", st.LoamCakeOpen)
	fmt.Printf("  打印头过热  %v\n", st.HeadTempHigh)
	fmt.Printf("  原始应答    %x\n", resp)
	return nil
}

func cmdServe(args []string) error {
	fs := flag.NewFlagSet("serve", flag.ExitOnError)
	host := fs.String("host", "", "监听地址（默认取 T50_ADDR，再默认 127.0.0.1）")
	port := fs.Int("port", 0, "端口（默认取配置文件，再默认 8848）")
	device := fs.String("device", "", "HID 设备路径（默认取配置文件）")
	auth := fs.String("auth", "", "API 密钥（默认取配置文件或 T50_AUTH）")
	cert := fs.String("tls-cert", "", "TLS 证书文件（配合 --tls-key；留空走 HTTP）")
	key := fs.String("tls-key", "", "TLS 私钥文件")
	fs.Parse(args)

	cfg := config.Load()
	h := *host
	if h == "" {
		h = os.Getenv("T50_ADDR")
	}
	if h == "" {
		h = "127.0.0.1"
	}
	p := *port
	if p == 0 {
		if v := os.Getenv("T50_PORT"); v != "" {
			if n, err := strconv.Atoi(v); err == nil {
				p = n
			}
		}
	}
	if p == 0 {
		p = cfg.Port
	}
	d := *device
	if d == "" {
		d = cfg.Device
	}
	a := *auth
	if a == "" {
		a = cfg.Auth
		if a == "" {
			a = os.Getenv("T50_AUTH")
		}
	}
	c, k := *cert, *key
	if c == "" {
		c = os.Getenv("T50_TLS_CERT")
	}
	if k == "" {
		k = os.Getenv("T50_TLS_KEY")
	}
	return server.RunTLS(h, p, d, a, c, k)
}
