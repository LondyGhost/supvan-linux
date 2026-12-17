package proto

import (
	"bytes"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"os"
	"testing"
	"time"
)

func loadGrid(t *testing.T, path string) *image.Gray {
	t.Helper()
	f, err := os.Open(path)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	im, err := png.Decode(f)
	if err != nil {
		t.Fatal(err)
	}
	g := image.NewGray(im.Bounds())
	draw.Draw(g, g.Bounds(), im, image.Point{}, draw.Src)
	return g
}

// cal11 是 50×30 白标实打通过的四角标尺及当时 supvan-hid（原 t50png）导出的打印头点阵。
func TestLabelCal11(t *testing.T) {
	src := loadGrid(t, "testdata/cal11_grid_inset_50x30.png")
	want := loadGrid(t, "testdata/cal11_dump.png")
	original := bytes.Clone(src.Pix)
	blocks, err := BuildLabelBlocks(src, DefaultOptions())
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(original, src.Pix) || len(blocks) != 3 {
		t.Fatal("preview modified or unexpected block count")
	}
	y := 0
	for i, block := range blocks {
		rows := int(block[4]) | int(block[5])<<8
		if block[6] != 48 || block[8] != 1 || block[9] != 0 || block[2]&14 != []byte{2, 0, 12}[i] {
			t.Fatalf("invalid block %d: %x", i, block[:14])
		}
		for r := 0; r < rows; r++ {
			for x := 0; x < 384; x++ {
				ink := block[14+r*48+x/8]&(1<<(x%8)) != 0
				if ink != (want.GrayAt(x, y).Y < 240) {
					t.Fatalf("different from known-good raster at %d,%d", x, y)
				}
			}
			y++
		}
	}
	j := Job{Blocks: blocks, Opts: DefaultOptions()}
	wait, err := j.feedWait()
	if y != 240 || wait != 2500*time.Millisecond || err != nil {
		t.Fatalf("rows=%d wait=%v err=%v", y, wait, err)
	}
	t.Log("cal11: all 92160 pixels match, 48 bytes/row, 240 rows, 30 mm feed")
}

func TestLabelTailAndLeadingSpace(t *testing.T) {
	g := image.NewGray(image.Rect(0, 0, 200, 400))
	draw.Draw(g, g.Bounds(), image.White, image.Point{}, draw.Src)
	g.SetGray(0, 399, color.Gray{})
	blocks, err := BuildLabelBlocks(g, DefaultOptions())
	if err != nil {
		t.Fatal(err)
	}
	var data []byte
	for _, b := range blocks {
		n := int(b[4]) | int(b[5])<<8
		data = append(data, b[14:14+25*n]...)
	}
	want := make([]byte, 400*25)
	want[393*25+24] = 128
	if !bytes.Equal(data, want) {
		t.Fatal("blank leading rows lost or last dot wrapped into tail")
	}
}

func TestShortJobStatus(t *testing.T) {
	for _, c := range []struct {
		reply []byte
		idle  bool
		fault bool
	}{
		{[]byte{0, 16, 0, 0}, true, false},
		{[]byte{0, 16, 64, 0}, false, false},
		{[]byte{0, 17, 0, 0}, false, false},
		{[]byte{4, 16, 0, 0}, false, true},
		{nil, false, true},
	} {
		if idle, err := checkIdle(c.reply); idle != c.idle || (err != nil) != c.fault {
			t.Fatalf("%x: idle=%v err=%v", c.reply, idle, err)
		}
	}
}
