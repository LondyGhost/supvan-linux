// supvan-hid：把一张 8px/mm 的 PNG 原样送到硕方 T50Pro（hidraw）。
//
// 与 t50 print 的区别：
//   - 不走模板渲染，输入就是最终视觉图，1px = 1dot，无缩放、无 384 夹取
//   - 可以翻转 / 旋转，用来抵消 SetImg 转置带来的镜像
//   - 结束判定可选：bit（先真后假，原厂逻辑）或 time（按时长收尾，避开某些机型不亮 printingStation）
package main

import (
	"flag"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"math"
	"os"
	"strconv"
	"strings"
	"time"

	"supvan-hid/internal/proto"
)

func fail(err error) {
	if err != nil {
		fmt.Fprintln(os.Stderr, "错误:", err)
		os.Exit(1)
	}
}

func loadPNG(path string) *image.Gray {
	f, err := os.Open(path)
	fail(err)
	defer f.Close()
	src, err := png.Decode(f)
	fail(err)
	b := src.Bounds()
	dst := image.NewGray(image.Rect(0, 0, b.Dx(), b.Dy()))
	draw.Draw(dst, dst.Bounds(), src, b.Min, draw.Src)
	return dst
}

func flipX(src *image.Gray) *image.Gray {
	b := src.Bounds()
	dst := image.NewGray(b)
	for y := 0; y < b.Dy(); y++ {
		for x := 0; x < b.Dx(); x++ {
			dst.SetGray(b.Dx()-1-x, y, src.GrayAt(x, y))
		}
	}
	return dst
}

func flipY(src *image.Gray) *image.Gray {
	b := src.Bounds()
	dst := image.NewGray(b)
	for y := 0; y < b.Dy(); y++ {
		for x := 0; x < b.Dx(); x++ {
			dst.SetGray(x, b.Dy()-1-y, src.GrayAt(x, y))
		}
	}
	return dst
}

// rotateCW 顺时针旋转 deg 度
func rotateCW(src *image.Gray, deg int) *image.Gray {
	w, h := src.Bounds().Dx(), src.Bounds().Dy()
	switch deg {
	case 0:
		return src
	case 180:
		dst := image.NewGray(image.Rect(0, 0, w, h))
		for y := 0; y < h; y++ {
			for x := 0; x < w; x++ {
				dst.SetGray(w-1-x, h-1-y, src.GrayAt(x, y))
			}
		}
		return dst
	case 90, 270:
		dst := image.NewGray(image.Rect(0, 0, h, w))
		for y := 0; y < h; y++ {
			for x := 0; x < w; x++ {
				if deg == 90 {
					dst.SetGray(h-1-y, x, src.GrayAt(x, y))
				} else {
					dst.SetGray(y, w-1-x, src.GrayAt(x, y))
				}
			}
		}
		return dst
	}
	fmt.Fprintf(os.Stderr, "rotate 只支持 0/90/180/270\n")
	os.Exit(2)
	return src
}

// shiftRows 把图像沿走纸方向整体前移 k 行（k>0 表示内容提前 k 行出现，
// 开头补白、末尾丢掉超出的行）。用来补设备的起印偏移：T50Pro 的走纸窗口
// 比标签短 ~0.8mm，光栅第 0 行落在纸边内 0.8mm 处，整体前移 0.8mm 后
// 设计坐标才和纸面坐标重合。
func shiftRows(src *image.Gray, k int) *image.Gray {
	b := src.Bounds()
	if k == 0 {
		return src
	}
	dst := image.NewGray(b)
	white := color.Gray{Y: 255}
	for y := 0; y < b.Dy(); y++ {
		sy := y + k
		for x := 0; x < b.Dx(); x++ {
			if sy >= 0 && sy < b.Dy() {
				dst.SetGray(x, y, src.GrayAt(b.Min.X+x, b.Min.Y+sy))
			} else {
				dst.SetGray(x, y, white)
			}
		}
	}
	return dst
}

func savePNG(img image.Image, path string) {
	f, err := os.Create(path)
	fail(err)
	defer f.Close()
	fail(png.Encode(f, img))
}

// fitAxis 把某一条轴最近邻缩放到 n 点（等价于原厂把整页 DrawImage 进画布：
// 50mm 的图送 48mm 的头，图是被「压进去」的，不是被裁掉的）。
//
// 只在**超过**头宽时才压，比头窄的原样送：原版也是「裁到 384 点」而不是放大。
// 实测坑（2026-11-16）：38mm 的 T51021/02F 设计曾被放大到 48mm（304→384 dots），
// 纸上内容横向拉宽 26%、两头出到纸外 —— 就是因为这里 n > 现有宽度也照样缩放。
func fitAxis(src *image.Gray, n int, horizontal bool) *image.Gray {
	b := src.Bounds()
	cur := b.Dx()
	if !horizontal {
		cur = b.Dy()
	}
	if n <= 0 || cur <= n {
		return src
	}
	if horizontal {
		dst := image.NewGray(image.Rect(0, 0, n, b.Dy()))
		for y := 0; y < b.Dy(); y++ {
			for x := 0; x < n; x++ {
				dst.SetGray(x, y, src.GrayAt(b.Min.X+x*b.Dx()/n, b.Min.Y+y))
			}
		}
		return dst
	}
	dst := image.NewGray(image.Rect(0, 0, b.Dx(), n))
	for y := 0; y < n; y++ {
		sy := b.Min.Y + y*b.Dy()/n
		for x := 0; x < b.Dx(); x++ {
			dst.SetGray(x, y, src.GrayAt(b.Min.X+x, sy))
		}
	}
	return dst
}

func main() {
	pngPath := flag.String("png", "", "输入 PNG（按 8px/mm 设计）")
	flip := flag.String("flip", "none", "none|x|y：在转置前翻转，用来抵消镜像")
	rot := flag.Int("rotate", 0, "0|90|180|270：顺时针旋转（先转后翻）")
	device := flag.String("device", "", "hidraw 节点，默认自动找 1820:2073")
	deepness := flag.Int("deepness", 4, "浓度 1-8")
	speed := flag.Int("speed", 60, "速度 20-60 mm/s")
	cut := flag.Int("cut", 0, "切纸 0不切 1全切 2虚线 3半切")
	mat := flag.Int("mat", 1, "耗材类型 0-3")
	wait := flag.String("wait", "time", "结束判定 bit|time")
	waitExtra := flag.Duration("wait-extra", 2*time.Second, "time 模式额外等待")
	dry := flag.Bool("dry-run", false, "只算不发")
	dump := flag.String("dump", "", "把实际送给设备的光栅存成 PNG（转置+1bpp 后的形状）")
	zeroMargin := flag.Bool("zero-margin", false, "不截首行空白，整幅发送且 buf[8]=1（和 cal4 一样的路径）")
	noTranspose := flag.Bool("no-transpose", false, "不转置：输入图的行就是走纸方向（行数=走纸、每行=头轴）")
	rehome := flag.Bool("rehome", true, "打印前让设备自己复位耗材（MAT_RST/67，安卓 App 打印前的那次回退）")
	feed := flag.String("feed", "y", "x|y：走纸方向走设计图的哪条轴。y=设计高（50×30 白标：30mm 那条出纸）")
	headDotsFlag := flag.Int("head-dots", 384, "头轴超过这个点数就压进来（384=T50Pro 的 48mm 头；0=不压）")
	feedOffsetMm := flag.Float64("feed-offset-mm", 0.8, "走纸起印补偿：整体前移多少 mm（T50Pro 实测 0.8；0=关闭，配 --zero-margin）")
	// 耗材类型声明（原版 DoPrint 的 SET_MAT）：off 不发 / 1 连续 / 2 间隙 / 3 卡贴 / auto 按 --paper-type 算
	setMat := flag.String("set-mat", "off", "打印前发 SET_MAT(26)：off | 1 | 2 | 3 | auto（按 --paper-type 算）")
	paperType := flag.Int("paper-type", 1, "纸的 PaperType（0连续 1间隙 5卡贴），--set-mat auto 用它算类型码")
	startParam := flag.Int("start-param", 1, "START_PRINT(19) 的参数（原版送耗材类型码；默认 1=旧行为）")
	flag.Parse()

	if *pngPath == "" {
		fmt.Fprintln(os.Stderr, "需要 --png")
		os.Exit(2)
	}

	img := loadPNG(*pngPath)
	img = rotateCW(img, *rot)
	switch *flip {
	case "x":
		img = flipX(img)
	case "y":
		img = flipY(img)
	case "none", "":
	default:
		fmt.Fprintln(os.Stderr, "--flip 只支持 none/x/y")
		os.Exit(2)
	}

	feedY := *noTranspose || *feed == "y"
	if *feed != "x" && *feed != "y" {
		fmt.Fprintln(os.Stderr, "--feed 只支持 x/y")
		os.Exit(2)
	}

	if k := int(math.Round(*feedOffsetMm * 8)); k != 0 {
		if feedY {
			img = shiftRows(img, k)
		} else {
			img = transposedView(shiftRows(transposedView(img), k))
		}
		fmt.Printf("走纸补偿 %+.2fmm = %+d 行（整体前移）\n", *feedOffsetMm, k)
	}

	if *headDotsFlag > 0 {
		// 比头窄就原样送（下面这行只在超过时才真的压）。
		if feedY {
			before := img.Bounds().Dx()
			img = fitAxis(img, *headDotsFlag, true) // 头轴 = 图的宽
			fmt.Printf("头轴（图宽）= %d dots = %.1fmm（上限 %d dots，%s）\n",
				before, float64(before)/8, *headDotsFlag,
				map[bool]string{true: "未超，原样送", false: "超了，压进来"}[before <= *headDotsFlag])
		} else {
			before := img.Bounds().Dy()
			img = fitAxis(img, *headDotsFlag, false) // 头轴 = 图的高
			fmt.Printf("头轴（图高）= %d dots = %.1fmm（上限 %d dots，%s）\n",
				before, float64(before)/8, *headDotsFlag,
				map[bool]string{true: "未超，原样送", false: "超了，压进来"}[before <= *headDotsFlag])
		}
	}

	w, h := img.Bounds().Dx(), img.Bounds().Dy()
	feedRows, headDots := w, h
	if feedY {
		feedRows, headDots = h, w
	}
	fmt.Printf("输入 %d×%d px = %.1f×%.1f mm；走纸沿设计的 %s 轴：走纸 %d 行 = %.1fmm，头轴 %d dots = %.1fmm\n",
		w, h, float64(w)/8, float64(h)/8, map[bool]string{true: "y", false: "x"}[feedY],
		feedRows, float64(feedRows)/8, headDots, float64(headDots)/8)
	if headDots > 384 {
		fmt.Printf("警告：头轴 %d dots 超过 384（48mm），设备会裁掉超出部分\n", headDots)
	}

	opts := proto.DefaultOptions()
	opts.Deepness = *deepness
	opts.Speed = *speed
	opts.Cut = *cut
	opts.PaperType = *mat
	opts.ZeroMargin = *zeroMargin
	opts.StartParam = *startParam
	switch strings.ToLower(strings.TrimSpace(*setMat)) {
	case "", "off", "no", "false", "0":
		// 不发：保持以前的行为
	case "auto":
		opts.SetMat = true
		opts.MatCode = proto.MaterialCode(*paperType)
		fmt.Printf("耗材类型：PaperType %d → 类型码 %d（auto）\n", *paperType, opts.MatCode)
	default:
		n, err := strconv.Atoi(strings.TrimSpace(*setMat))
		if err != nil || n < 1 || n > 3 {
			fmt.Fprintln(os.Stderr, "--set-mat 只支持 off/auto/1/2/3")
			os.Exit(2)
		}
		opts.SetMat = true
		opts.MatCode = n
	}
	if feedY {
		opts.PaperDirection = 0
	}

	blocks, margin, err := proto.BuildBlocks(img, opts)
	fail(err)
	fmt.Printf("分块 %d 块（rowBytes=%d, 首行偏移=%d）\n",
		len(blocks), (headDots+7)/8, margin)

	if *dump != "" {
		if feedY {
			savePNG(img, *dump) // 不转置时，送给设备的栅格就是这张图本身
		} else {
			savePNG(transposedView(img), *dump)
		}
		fmt.Println("光栅 dump:", *dump)
	}
	if *dry {
		sum := 0
		for _, b := range blocks {
			sum += len(b)
		}
		fmt.Printf("dry-run：%d 字节，未发送\n", sum)
		return
	}

	path := *device
	if path == "" {
		path, err = proto.Find()
		fail(err)
	}
	dev, err := proto.Open(path)
	fail(err)
	defer dev.Close()
	fmt.Println("设备:", path)

	fail(run(dev, blocks, opts, *wait, *waitExtra, feedRows, *speed, *rehome))
	fmt.Println("完成")
}

func transposedView(img *image.Gray) *image.Gray {
	// 与 BuildBlocks 内部一致：out(x,y) = src(y,x)
	b := img.Bounds()
	dst := image.NewGray(image.Rect(0, 0, b.Dy(), b.Dx()))
	for y := 0; y < b.Dy(); y++ {
		for x := 0; x < b.Dx(); x++ {
			dst.SetGray(y, x, img.GrayAt(x, y))
		}
	}
	return dst
}

func run(d *proto.Device, blocks [][]byte, opts proto.Options, wait string,
	extra time.Duration, rows int, speed int, rehome bool) error {

	d.Cmd(proto.CmdReadDPI, 0, 0, false)

	// 设备里存的打印对齐补偿（GetPrintAdjust，±48 dots = ±6mm）
	if adj, ok := d.ReadPrintAdjust(); ok {
		fmt.Printf("  设备打印补偿 cmd47 = %+d dots = %+.2fmm\n", adj, float64(adj)/8)
	} else {
		fmt.Println("  设备打印补偿 cmd47 = 读不到（忽略）")
	}

	for i := 0; i < 20; i++ {
		r, _ := d.Cmd(proto.CmdCheckDev, 0, 0, false)
		if st := proto.ParseStatus(r); !st.DeviceBusy {
			break
		}
		time.Sleep(300 * time.Millisecond)
	}

	if rehome {
		// 原厂 LCP 时序：GET_CTRL(65) → MAT_RST(67) → 等耗材不动 → START_PRINT
		// 安卓 App 打印前那一下「往回退」就是 MAT_RST 引起的。
		d.Cmd(proto.CmdGetCtrl, 0, 0, false)
		if err := d.Rehome(25*time.Second, func(f string, a ...any) {
			fmt.Printf("  "+f+"\n", a...)
		}); err != nil {
			fmt.Println("  耗材复位失败（继续）:", err)
		}
	}

	// 声明耗材类型：原版 DoPrint 在 START_PRINT 之前必发 SET_MAT(26)，
	// 设备据此从自己的耗材记录里取间隙/尾巴参数（这两个数从来不上线）。
	if opts.SetMat {
		fmt.Printf("  设置材料：SET_MAT(26, %d)\n", opts.MatCode)
		rep, err := d.SetMat(opts.MatCode)
		if err != nil {
			return err
		}
		fmt.Printf("  设置材料应答 % X\n", rep)
	}

	startParam := opts.StartParam
	if startParam <= 0 {
		startParam = 1
	}
	if _, err := d.Cmd(proto.CmdStartPrint, uint16(startParam), 0, false); err != nil {
		return fmt.Errorf("启动打印失败: %w", err)
	}
	time.Sleep(100 * time.Millisecond)

	sent := 0
	for sent < len(blocks) {
		count := len(blocks) - sent
		if count > 8 {
			count = 8
		}
		var packed []byte
		for count >= 1 {
			raw := []byte{}
			for _, b := range blocks[sent : sent+count] {
				raw = append(raw, b...)
			}
			p, err := proto.PackLZMA(raw)
			if err != nil {
				return err
			}
			if len(p) <= 4096 {
				packed = p
				break
			}
			count--
		}
		if count < 1 {
			return fmt.Errorf("单块压缩后仍超过缓冲区")
		}
		fmt.Printf("  传输 %d 块 → %d 字节\n", count, len(packed))
		if _, err := d.Cmd(proto.CmdTransfer, uint16(len(packed)), 0, false); err != nil {
			return fmt.Errorf("传输命令失败: %w", err)
		}
		if err := d.WriteReport(packed); err != nil {
			return fmt.Errorf("写数据失败: %w", err)
		}
		d.Read(4, 500*time.Millisecond)
		time.Sleep(100 * time.Millisecond)
		d.Cmd(proto.CmdBufFull, uint16(len(packed)), uint16(speed), true)
		sent += count
	}

	if wait == "time" {
		feed := time.Duration(float64(rows) / 8.0 / float64(speed) * float64(time.Second))
		total := feed + extra
		fmt.Printf("  按时长收尾：走纸 %.1fmm / %dmm/s = %.1fs，共等 %.1fs\n",
			float64(rows)/8.0, speed, feed.Seconds(), total.Seconds())
		time.Sleep(total)
		if rehome {
			d.Cmd(proto.CmdRelCtrl, 0, 0, false)
		}
		return nil
	}

	deadline := time.Now().Add(60 * time.Second)
	started := false
	for time.Now().Before(deadline) {
		r, _ := d.Cmd(proto.CmdInquirySta, 0, 0, false)
		st := proto.ParseStatus(r)
		if st.Printing {
			started = true
			fmt.Println("  打印中…")
		} else if started {
			if rehome {
				d.Cmd(proto.CmdRelCtrl, 0, 0, false)
			}
			return nil
		}
		time.Sleep(150 * time.Millisecond)
	}
	return fmt.Errorf("等待打印超时（未观察到 printingStation 变化）")
}
