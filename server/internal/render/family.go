package render

// 字体族解析：按名字找系统中文字体文件，拆出单字体后缓存。
// 找不到时回退到默认字体（FontPath）。

import (
	"os"
	"path/filepath"
	"strings"
	"sync"

	"golang.org/x/image/font"
	"golang.org/x/image/font/opentype"
)

var familyFiles = map[string][]string{
	"黑体":   {"simhei.ttf", "wqy-zenhei.ttc", "NotoSansCJK-Regular.ttc"},
	"宋体":   {"simsun.ttc", "NotoSerifCJK-Regular.ttc"},
	"微软雅黑": {"msyh.ttc", "msyh.ttf"},
	"楷体":   {"simkai.ttf", "wqy-zenhei.ttc"},
	"仿宋":   {"simfang.ttf", "simsun.ttc"},
	"等线":   {"Deng.ttf", "simhei.ttf"},
}

var fontDirs = []string{
	`C:\Windows\Fonts`,
	`C:\Windows\Fonts\zh-cn`,
	"/usr/share/fonts",
	"/usr/share/fonts/truetype",
	"/usr/share/fonts/opentype",
	"/usr/share/fonts/truetype/wqy",
	"/usr/share/fonts/opentype/noto",
	"/System/Library/Fonts",
}

var (
	parsedMu sync.Mutex
	parsed   = map[string]*opentype.Font{} // key: 字体文件路径
)

// Families 返回支持的字体族
func Families() []string {
	return []string{"默认", "黑体", "宋体", "微软雅黑", "楷体", "仿宋", "等线"}
}

// findFontFile 按字体族名找文件
func findFontFile(family string) string {
	names, ok := familyFiles[family]
	if !ok {
		return ""
	}
	for _, dir := range fontDirs {
		for _, n := range names {
			if p := findIn(dir, n); p != "" {
				return p
			}
		}
	}
	return ""
}

func findIn(dir, name string) string {
	p := filepath.Join(dir, name)
	if _, err := os.Stat(p); err == nil {
		return p
	}
	// 子目录里再找一层
	entries, err := os.ReadDir(dir)
	if err != nil {
		return ""
	}
	for _, e := range entries {
		if e.IsDir() {
			sub := filepath.Join(dir, e.Name(), name)
			if _, err := os.Stat(sub); err == nil {
				return sub
			}
		}
	}
	return ""
}

// loadParsed 解析并缓存字体文件（.ttc 会先拆成单字体）
func loadParsed(path string) (*opentype.Font, error) {
	parsedMu.Lock()
	defer parsedMu.Unlock()
	if f, ok := parsed[path]; ok {
		return f, nil
	}
	raw, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	if strings.HasSuffix(strings.ToLower(path), ".ttc") {
		raw, err = ExtractFirstFont(raw)
		if err != nil {
			return nil, err
		}
	}
	f, err := opentype.Parse(raw)
	if err != nil {
		return nil, err
	}
	parsed[path] = f
	return f, nil
}

// NewFaceFor 按字体族和磅值创建 Face；family 为空或找不到时用默认字体
func NewFaceFor(family string, sizePt float64) (font.Face, error) {
	if family != "" && family != "默认" {
		if p := findFontFile(family); p != "" {
			if f, err := loadParsed(p); err == nil {
				return opentype.NewFace(f, &opentype.FaceOptions{
					Size: sizePt, DPI: DPI, Hinting: font.HintingFull,
				})
			}
		}
	}
	return newFace(sizePt)
}
