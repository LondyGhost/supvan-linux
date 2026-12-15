package render

import (
	"encoding/binary"
	"errors"
	"os"
	"sync"
)

// FontData 返回可直接嵌入的单字体数据。
//
// Windows/Linux 的中文字体大多是 .ttc 字体集合（微软雅黑、Noto CJK、文泉驿），
// 而多数 GUI 库只接受单个字体，所以这里把集合里的第一个字体拆出来。
var (
	fontOnce sync.Once
	fontData []byte
	fontErr  error
)

// FontData 读取并（必要时）拆分字体，结果缓存
func FontData() ([]byte, error) {
	fontOnce.Do(func() {
		p, err := FontPath()
		if err != nil {
			fontErr = err
			return
		}
		raw, err := os.ReadFile(p)
		if err != nil {
			fontErr = err
			return
		}
		fontData, fontErr = ExtractFirstFont(raw)
	})
	return fontData, fontErr
}

// ExtractFirstFont 从 .ttc 集合中取出第一个字体，返回独立的 TTF/OTF 数据；
// 传入普通单字体时原样返回。
func ExtractFirstFont(data []byte) ([]byte, error) {
	if len(data) < 12 || string(data[0:4]) != "ttcf" {
		return data, nil // 已经是单字体
	}
	numFonts := binary.BigEndian.Uint32(data[8:12])
	if numFonts == 0 {
		return nil, errors.New("字体集合为空")
	}
	off := int(binary.BigEndian.Uint32(data[12:16]))
	return rebuildSFNT(data, off)
}

// rebuildSFNT 把集合里某个字体的表目录重新打包成独立文件
func rebuildSFNT(data []byte, off int) ([]byte, error) {
	if off+12 > len(data) {
		return nil, errors.New("字体偏移越界")
	}
	version := data[off : off+4]
	numTables := int(binary.BigEndian.Uint16(data[off+4 : off+6]))

	type table struct {
		tag      []byte
		checksum uint32
		offset   uint32
		length   uint32
	}
	tables := make([]table, 0, numTables)
	for i := 0; i < numTables; i++ {
		p := off + 12 + i*16
		if p+16 > len(data) {
			return nil, errors.New("表目录越界")
		}
		tables = append(tables, table{
			tag:      data[p : p+4],
			checksum: binary.BigEndian.Uint32(data[p+4 : p+8]),
			offset:   binary.BigEndian.Uint32(data[p+8 : p+12]),
			length:   binary.BigEndian.Uint32(data[p+12 : p+16]),
		})
	}

	// 新文件布局：12 字节头 + 16*numTables 目录 + 依次排列的表数据
	headerLen := 12 + 16*numTables
	bodyLen := 0
	for _, t := range tables {
		bodyLen += align4(int(t.length))
	}
	out := make([]byte, headerLen+bodyLen)

	copy(out[0:4], version)
	binary.BigEndian.PutUint16(out[4:6], uint16(numTables))
	// searchRange / entrySelector / rangeShift 可留 0，解析器一般不校验

	pos := headerLen
	for i, t := range tables {
		dst := 12 + i*16
		copy(out[dst:dst+4], t.tag)
		binary.BigEndian.PutUint32(out[dst+4:dst+8], t.checksum)
		binary.BigEndian.PutUint32(out[dst+8:dst+12], uint32(pos))
		binary.BigEndian.PutUint32(out[dst+12:dst+16], t.length)

		if int(t.offset)+int(t.length) > len(data) {
			return nil, errors.New("表数据越界")
		}
		copy(out[pos:pos+int(t.length)], data[t.offset:t.offset+t.length])
		pos += align4(int(t.length))
	}
	return out, nil
}

func align4(n int) int { return (n + 3) &^ 3 }
