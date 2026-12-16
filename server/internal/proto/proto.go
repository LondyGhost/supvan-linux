// Package proto 实现硕方 T50Pro 的打印协议。
//
// 数据链路：
//
//	标签图（视觉方向）
//	  → T50Pro 实测：宽沿打印头，高沿走纸，反转头轴并补偿起印位置
//	  → 灰度阈值 240，1bpp，1=黑，LSB-first
//	  → 分块，每块 4096 字节（14 字节头 + 行数据 + 补零）
//	  → 拼接后 LZMA1 压缩
//	  → HID 报文（65 字节：1 字节报文 ID + 64 字节数据）
package proto

import (
	"bytes"
	"fmt"
	"image"
	"image/color"
	"time"

	"github.com/ulikunitz/xz/lzma"
)

// 命令码（devtype 5002）
const (
	CmdBufFull    = 16
	CmdInquirySta = 17
	CmdCheckDev   = 18
	CmdStartPrint = 19
	CmdStopPrint  = 20
	CmdSetMat     = 26
	CmdReadDPI    = 34
	CmdReadAdjust = 47 // RD_OFFSET_PRTX：读设备里存的打印对齐补偿
	CmdGetCtrl    = 65
	CmdRelCtrl    = 66
	CmdMatRst     = 67 // MAT_RST：耗材复位（会先往回退一段再找间隙）
	CmdTransfer   = 92
)

const (
	reportLen   = 65 // HID 报文长度（含报文 ID）
	reportID    = 0x00
	bufLength   = 4096 // 每块缓冲区
	maxBlocks   = 8    // 单次 LZMA 传输最多合并块数
	threshold   = 240  // 灰度阈值
	headMaxDots = 384  // 打印头方向最大点数
)

// Options 打印参数
type Options struct {
	Deepness  int // 浓度 1-8
	PaperType int // 耗材类型
	Cut       int // 0 不切 1 全切 2 半切 3 虚线
	Speed     int // 20-60
	// PaperDirection 纸张方向：1=常规（视觉图需转置），0=反向（直接使用）
	PaperDirection int
	// ZeroMargin 不截首行空白：整幅发送、buf[8]=1。
	// T50Pro 实测：let margin>0 会让整块内容沿进给轴偏移（cal5 偏了 10mm），
	// 而 margin=0 的 cal4 精确落位。编辑器出的栅格本来就等于标签长度，用这个模式最稳。
	ZeroMargin bool
	// Rehome 打印前先 MAT_RST(67) 复位耗材并等走纸机构停下。
	// 这是原厂 LCP 时序里的那一步，也是安卓 App 打印前「往回退一点」的来源。
	Rehome bool
	// SetMat 打印前先发 SET_MAT(26, MatCode)：原版 DoPrint 在 START_PRINT 之前必发，
	// 用来告诉设备「这是哪类耗材」。间隙/尾巴这些数从来不上线，设备拿到类型码后
	// 从自己的耗材记录（带 RFID 的卷）里取；不发这条，设备就不知道换纸了。
	SetMat bool
	// MatCode SET_MAT 的参数（GetSPMaterialTypeCode：连续 1 / 间隙 2 / 卡贴 3）；0 用 MaterialCode(PaperType)。
	MatCode int
	// StartParam START_PRINT(19) 的参数。原版送的是同一个耗材类型码；0 = 沿用旧值 1（已验证过的行为）。
	StartParam int
	// GapMM 仅用于连续纸，在本张后还有下一张时补白（毫米）。
	GapMM int
}

// DefaultOptions 默认参数，与 SupvanEditor 出厂设置一致
func DefaultOptions() Options {
	return Options{Deepness: 4, PaperType: 1, Cut: 0, Speed: 60, PaperDirection: 1, Rehome: true}
}

// MaterialCode 还原 frmLibUsbPrintCrt.GetSPMaterialTypeCode（0x060002b5）：
// 纸的 PaperType → 设备的耗材类型码。0(连续)→1、1(间隙)→2、5(卡纸/卡贴)→3、其它→1。
// 原版 SET_MAT(26) 与 START_PRINT(19) 两个命令送的都是这个码。
func MaterialCode(paperType int) int {
	switch paperType {
	case 1:
		return 2
	case 5:
		return 3
	}
	return 1
}

// SetMat 声明耗材类型（SET_MAT/26，HID 帧 C0 40 00 code 1A 00 08 00）。
// 原版 DoPrint 在 START_PRINT 之前必发；设备没应答就报「设置材料失败！」并中止，
// 这里也照样中止：宁可不打，也不要设备按「上一次是什么纸」瞎走。
func (d *Device) SetMat(code int) ([]byte, error) {
	b, err := d.Cmd(CmdSetMat, uint16(code), 0, false)
	if err != nil {
		return b, fmt.Errorf("SET_MAT(26, %d) 发送失败: %w", code, err)
	}
	if len(b) == 0 {
		return b, fmt.Errorf("SET_MAT(26, %d) 设备无应答（原版这里是「设置材料失败！」）", code)
	}
	return b, nil
}

// pageRegBits 对应 PAGE_REG_BITS.ToBtyeArray(0)
func pageRegBits(pageSt, pageEnd, prtEnd, cut, firstCut, nodu, mat int) [2]byte {
	var b0 byte
	if pageSt > 0 {
		b0 |= 2
	}
	if pageEnd > 0 {
		b0 |= 4
	}
	if prtEnd > 0 {
		b0 |= 8
	}
	b0 &= 15
	b0 |= byte(cut&0x0F) << 4
	b1 := byte((mat&0x03)<<6) | byte((nodu&0x0F)<<2) | byte(firstCut&0x03)
	return [2]byte{b0, b1}
}

// blockChecksum 还原 TGenerateBufferList 的累加校验
func blockChecksum(buf []byte, rows, rowBytes int) uint16 {
	total := rows*rowBytes + 14
	var s uint16
	for i := 2; i < 14; i++ {
		s += uint16(buf[i])
	}
	for l := 0; l < total/256; l++ {
		s += uint16(buf[(l+1)*256-1])
	}
	return s
}

// transpose 转置：out(x', y') = src(y', x')
func transpose(src image.Image) *image.Gray {
	b := src.Bounds()
	w, h := b.Dx(), b.Dy()
	dst := image.NewGray(image.Rect(0, 0, h, w))
	for y := 0; y < h; y++ {
		for x := 0; x < w; x++ {
			c := src.At(b.Min.X+x, b.Min.Y+y)
			r, g, bl, _ := c.RGBA()
			lum := (299*uint32(r) + 587*uint32(g) + 114*uint32(bl)) / 1000 >> 8
			dst.SetGray(x, y, color.Gray{Y: uint8(lum)})
		}
	}
	return dst
}

// toGray 转灰度，不改变方向
func toGray(src image.Image) *image.Gray {
	b := src.Bounds()
	dst := image.NewGray(image.Rect(0, 0, b.Dx(), b.Dy()))
	for y := 0; y < b.Dy(); y++ {
		for x := 0; x < b.Dx(); x++ {
			r, g, bl, _ := src.At(b.Min.X+x, b.Min.Y+y).RGBA()
			lum := (299*uint32(r) + 587*uint32(g) + 114*uint32(bl)) / 1000 >> 8
			dst.SetGray(x, y, color.Gray{Y: uint8(lum)})
		}
	}
	return dst
}

// marginPrevIndex 第一条有黑点的行（减 1）
func marginPrevIndex(img *image.Gray) int {
	b := img.Bounds()
	for y := b.Min.Y; y < b.Max.Y; y++ {
		for x := b.Min.X; x < b.Max.X; x++ {
			if img.GrayAt(x, y).Y < threshold {
				if y > 0 {
					return y - 1
				}
				return 0
			}
		}
	}
	return 0
}

// BuildLabelBlocks 接收与预览同向的灰度画布。对应实打校准 cal11 的
// --feed y --rotate 180 --flip y --zero-margin --feed-offset-mm 0.8。
// 保留所有行，不能按首个黑点裁切，否则同一张纸会因内容不同而改变走纸长度。
func BuildLabelBlocks(src *image.Gray, opts Options) ([][]byte, error) {
	b := src.Bounds()
	w, h := b.Dx(), b.Dy()
	if w <= 0 || w > headMaxDots || h <= 0 {
		return nil, fmt.Errorf("标签点阵尺寸非法: %d×%d", w, h)
	}
	const advance = 6 // round(0.8 mm × 8 点/mm)，尾部补白，不循环移位
	if opts.GapMM < 0 || opts.GapMM > 100 || (opts.GapMM != 0 && opts.PaperType != 0) {
		return nil, fmt.Errorf("仅连续纸可设置 0–100 mm 的间隔")
	}
	dst := image.NewGray(image.Rect(0, 0, w, h+opts.GapMM*8))
	for y := 0; y < dst.Bounds().Dy(); y++ {
		for x := 0; x < w; x++ {
			v := byte(255)
			if y+advance < h {
				v = src.GrayAt(b.Max.X-1-x, b.Min.Y+y+advance).Y
			}
			dst.Pix[y*dst.Stride+x] = v
		}
	}
	opts.PaperDirection = 0
	opts.ZeroMargin = true
	blocks, _, err := BuildBlocks(dst, opts)
	return blocks, err
}

// BuildBlocks 是底层打包接口，保留原始栅格及旧版转置两种输入。
func BuildBlocks(label image.Image, opts Options) ([][]byte, int, error) {
	// PaperDirection=0 时不转置：此时输入图直接是「每行 = 头轴点数、行数 = 走纸」的栅格。
	var img *image.Gray
	if opts.PaperDirection == 0 {
		img = toGray(label)
	} else {
		img = transpose(label)
	}
	b := img.Bounds()
	rowBytes := (b.Dx() + 7) / 8
	margin := marginPrevIndex(img)
	if opts.ZeroMargin {
		margin = 0
	}

	totalRows := b.Dy() - margin
	if totalRows <= 0 {
		return nil, 0, fmt.Errorf("图像为空")
	}
	rowsPerBlock := (bufLength - 22) / rowBytes
	if rowsPerBlock < 1 {
		return nil, 0, fmt.Errorf("图像过宽：每行 %d 字节", rowBytes)
	}
	nBlocks := (totalRows + rowsPerBlock - 1) / rowsPerBlock

	blocks := make([][]byte, 0, nBlocks)
	for j := 0; j < nBlocks; j++ {
		start := j*rowsPerBlock + margin
		rows := totalRows - rowsPerBlock*j
		if rows > rowsPerBlock {
			rows = rowsPerBlock
		}
		if start+rows > b.Max.Y {
			rows = b.Max.Y - start
		}
		if rows <= 0 {
			break
		}

		isFirst := j == 0
		isLast := j == nBlocks-1
		firstCut := 1

		buf := make([]byte, bufLength)
		pr := pageRegBits(boolInt(isFirst), boolInt(isLast), boolInt(isLast),
			opts.Cut, firstCut, opts.Deepness, opts.PaperType)
		buf[2], buf[3] = pr[0], pr[1]
		buf[4] = byte(rows)
		buf[5] = byte(rows >> 8)
		buf[6] = byte(rowBytes)
		buf[7] = 0
		if margin > 0 {
			buf[8] = byte(margin)
			buf[9] = byte(margin >> 8)
		} else {
			buf[8] = 1
			buf[9] = 0
		}
		buf[10] = 1
		buf[11] = 0
		buf[12] = 0
		buf[13] = 0

		for r := 0; r < rows; r++ {
			y := start + r
			off := 14 + r*rowBytes
			for x := 0; x < b.Dx(); x++ {
				if img.GrayAt(x, y).Y < threshold {
					buf[off+(x>>3)] |= 1 << uint(x&7)
				}
			}
		}

		cs := blockChecksum(buf, rows, rowBytes)
		buf[0] = byte(cs)
		buf[1] = byte(cs >> 8)
		blocks = append(blocks, buf)
	}
	return blocks, margin, nil
}

func boolInt(b bool) int {
	if b {
		return 1
	}
	return 0
}

// PackLZMA 生成 LZMA1 流：13 字节头（5 props + 8 字节小端长度）+ 裸流（无结束标记）
//
// 参数与 Supvan 的 LzmaCompress 一致：dict 8192 / lc3 / lp0 / pb2 / no EOS
func PackLZMA(data []byte) ([]byte, error) {
	var buf bytes.Buffer
	cfg := lzma.WriterConfig{
		Properties: &lzma.Properties{LC: 3, LP: 0, PB: 2},
		DictCap:    8192,
		Size:       int64(len(data)), // 写入头部，且不生成 EOS 标记
	}
	w, err := cfg.NewWriter(&buf)
	if err != nil {
		return nil, err
	}
	if _, err := w.Write(data); err != nil {
		return nil, err
	}
	if err := w.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// Status 打印机状态（T5080_PRINTER_FLAG）
type Status struct {
	BufFull           bool   `json:"BufFull"`
	LabelReadWriteErr bool   `json:"labelReadWriteError"`
	LabelNoMore       bool   `json:"labelNoMore"`
	LabelModeError    bool   `json:"labelModeError"`
	LabelTECOError    bool   `json:"labelTECOError"`
	LowBattery        bool   `json:"lowBattery"`
	DeviceBusy        bool   `json:"deviceBusy"`
	HeadTempHigh      bool   `json:"headTempHigh"`
	LoamCakeOpen      bool   `json:"loamCakeOpen"`
	InsertUSB         bool   `json:"insertUSB"`
	Printing          bool   `json:"printingStation"`
	SecondDeviceBusy  bool   `json:"secondDeviceBusy"`
	LabelNotInstalled bool   `json:"labelNotInstalled"`
	Charging          bool   `json:"charging"`
	Raw               string `json:"raw,omitempty"`
}

// ParseStatus 解析 8 字节应答
func ParseStatus(b []byte) Status {
	if len(b) < 4 {
		return Status{}
	}
	return Status{
		BufFull:           b[0]&0x01 != 0,
		LabelReadWriteErr: b[0]&0x02 != 0,
		LabelNoMore:       b[0]&0x04 != 0,
		LabelModeError:    b[0]&0x08 != 0,
		LabelTECOError:    b[0]&0x10 != 0,
		LowBattery:        b[0]&0x40 != 0,
		DeviceBusy:        b[1]&0x04 != 0,
		HeadTempHigh:      b[1]&0x08 != 0,
		LoamCakeOpen:      b[2]&0x08 != 0,
		InsertUSB:         b[2]&0x10 != 0,
		Printing:          b[2]&0x40 != 0,
		SecondDeviceBusy:  b[2]&0x80 != 0,
		LabelNotInstalled: b[3]&0x01 != 0,
		Charging:          b[3]&0x80 != 0,
	}
}

// Job 一次打印任务
type Job struct {
	Dev     *Device
	Blocks  [][]byte
	Opts    Options
	Verbose bool
	Log     func(string)
}

// MaterialBusy 状态应答 b[1] 的 bit8/9/10：耗材/走纸机构在动。
// 对应 LCP_PRINTER_FLAG.MSTA_REG.bit8..bit10，原厂 WaitLabelResetOver 就看这三位。
func MaterialBusy(b []byte) bool {
	return len(b) > 1 && b[1]&0x07 != 0
}

// ReadPrintAdjust 读设备里存的打印对齐补偿（GetPrintAdjust，±48 dots）。
func (d *Device) ReadPrintAdjust() (int, bool) {
	b, err := d.Cmd(CmdReadAdjust, 0, 0, false)
	if err != nil || len(b) < 8 {
		return 0, false
	}
	return int(int16(uint16(b[6]) | uint16(b[7])<<8)), true
}

// Rehome 让设备自己复位耗材：MAT_RST(67) 后等 MSTA 的 bit8/9/10 全归零。
// 安卓 App 打印启动时耗材「往回退一点」就是这一步；我们直接发 HID 时漏了它，
// 起印点是「上一次打完停在哪」，而不是标签前沿。
func (d *Device) Rehome(timeout time.Duration, log func(string, ...any)) error {
	if log != nil {
		log("耗材复位：MAT_RST(67)，等走纸机构停下…")
	}
	if _, err := d.Cmd(CmdMatRst, 0, 0, false); err != nil {
		return err
	}
	deadline := time.Now().Add(timeout)
	for {
		b, err := d.Cmd(CmdInquirySta, 0, 0, false)
		if err == nil && len(b) >= 4 && !MaterialBusy(b) {
			if log != nil {
				log("耗材复位完成")
			}
			return nil
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("耗材复位超时（%s）", timeout)
		}
		time.Sleep(150 * time.Millisecond)
	}
}

func (j *Job) log(format string, a ...any) {
	if j.Log != nil {
		j.Log(fmt.Sprintf(format, a...))
	}
}

// T50Pro 短任务可能从未置位 printingStation。按实际下发的总行数估算
// 走纸时间，另留 2 秒，再检查设备是否空闲，不以定时器本身宣告成功。
func (j *Job) feedWait() (time.Duration, error) {
	rows := 0
	for _, block := range j.Blocks {
		if len(block) != bufLength {
			return 0, fmt.Errorf("打印块长度无效")
		}
		rows += int(block[4]) | int(block[5])<<8
	}
	if rows == 0 || j.Opts.Speed < 20 || j.Opts.Speed > 60 {
		return 0, fmt.Errorf("打印行数或速度无效")
	}
	return time.Duration(rows)*time.Second/time.Duration(8*j.Opts.Speed) + 2*time.Second, nil
}

func checkIdle(b []byte) (bool, error) {
	if len(b) < 4 {
		return false, fmt.Errorf("打印机状态无应答")
	}
	s := ParseStatus(b)
	switch {
	case s.LabelNoMore || s.LabelNotInstalled:
		return false, fmt.Errorf("耗材用完或未安装")
	case s.LoamCakeOpen:
		return false, fmt.Errorf("打印机仓盖打开")
	case s.HeadTempHigh:
		return false, fmt.Errorf("打印头过热")
	case s.LabelReadWriteErr || s.LabelModeError || s.LabelTECOError:
		return false, fmt.Errorf("标签耗材异常（%x）", b)
	}
	return !s.Printing && !MaterialBusy(b), nil
}

// Run 执行完整打印时序（对应 TDoPrint）
func (j *Job) Run() error {
	d := j.Dev
	wait, err := j.feedWait()
	if err != nil {
		return err
	}

	// 读 DPI（失败不影响打印）
	d.Cmd(CmdReadDPI, 0, 0, false)

	// 检测设备，等到不忙
	for i := 0; i < 20; i++ {
		r, _ := d.Cmd(CmdCheckDev, 0, 0, false)
		if st := ParseStatus(r); !st.DeviceBusy {
			break
		}
		time.Sleep(300 * time.Millisecond)
	}

	// 先查一次状态：没装耗材/仓盖没关时，设备可能拒绝复位或直接报错。
	// 不装标签纸测试时，让这里明确报“耗材用完或未安装”，而不是后面 25 秒复位超时。
	if r, err := d.Cmd(CmdInquirySta, 0, 0, false); err == nil && len(r) >= 4 {
		j.log("打印机状态：%x", r)
		if _, err := checkIdle(r); err != nil {
			return err
		}
	}

	if j.Opts.Rehome {
		if _, err := d.Cmd(CmdGetCtrl, 0, 0, false); err != nil {
			return err
		}
		defer d.Cmd(CmdRelCtrl, 0, 0, false)
		if err := d.Rehome(25*time.Second, j.log); err != nil {
			return fmt.Errorf("耗材复位失败: %w", err)
		}
	}

	// 先声明耗材类型（原版 DoPrint 在 START_PRINT 之前必发这一步）。
	if j.Opts.SetMat {
		code := j.Opts.MatCode
		if code <= 0 {
			code = MaterialCode(j.Opts.PaperType)
		}
		j.log("设置材料：SET_MAT(26, %d)", code)
		if _, err := d.SetMat(code); err != nil {
			return err
		}
	}

	startParam := j.Opts.StartParam
	if startParam <= 0 {
		startParam = 1
	}
	if _, err := d.Cmd(CmdStartPrint, uint16(startParam), 0, false); err != nil {
		return fmt.Errorf("启动打印失败: %w", err)
	}
	time.Sleep(100 * time.Millisecond)

	sent := 0
	for sent < len(j.Blocks) {
		count := len(j.Blocks) - sent
		if count > maxBlocks {
			count = maxBlocks
		}
		var packed []byte
		for count >= 1 {
			var raw []byte
			for _, b := range j.Blocks[sent : sent+count] {
				raw = append(raw, b...)
			}
			p, err := PackLZMA(raw)
			if err != nil {
				return err
			}
			if len(p) <= bufLength {
				packed = p
				break
			}
			count--
		}
		if count < 1 {
			return fmt.Errorf("单块压缩后仍超过缓冲区")
		}

		j.log("传输 %d 块：压缩后 %d 字节", count, len(packed))
		if _, err := d.Cmd(CmdTransfer, uint16(len(packed)), 0, false); err != nil {
			return fmt.Errorf("传输命令失败: %w", err)
		}
		if err := d.WriteReport(packed); err != nil {
			return fmt.Errorf("写数据失败: %w", err)
		}
		d.Read(4, 500*time.Millisecond)
		time.Sleep(100 * time.Millisecond)
		if _, err := d.Cmd(CmdBufFull, uint16(len(packed)), uint16(j.Opts.Speed), true); err != nil {
			return fmt.Errorf("提交打印数据失败: %w", err)
		}
		sent += count
	}

	time.Sleep(wait)
	// 打印结束后至少连续两次读到空闲且无故障，才认为这一份完成；
	// 没装耗材时设备可能先短暂空闲再报错，也会在这里被捕获。
	idleCount := 0
	deadline := time.Now().Add(15 * time.Second)
	for time.Now().Before(deadline) {
		r, err := d.Cmd(CmdInquirySta, 0, 0, false)
		if err == nil && len(r) >= 4 {
			// 等待期间设备可能报告耗材错误或仓盖打开，这是真实故障，不要吞掉。
			s := ParseStatus(r)
			switch {
			case s.LabelNoMore || s.LabelNotInstalled:
				return fmt.Errorf("耗材用完或未安装")
			case s.LoamCakeOpen:
				return fmt.Errorf("打印机仓盖打开")
			case s.HeadTempHigh:
				return fmt.Errorf("打印头过热")
			case s.LabelReadWriteErr || s.LabelModeError || s.LabelTECOError:
				return fmt.Errorf("标签耗材异常（%x）", r)
			}
			if !s.Printing && !MaterialBusy(r) {
				idleCount++
				if idleCount >= 2 {
					return nil
				}
			} else {
				idleCount = 0
			}
		}
		time.Sleep(200 * time.Millisecond)
	}
	return fmt.Errorf("数据已发送，未确认设备空闲，请核对出纸后再重试")
}
