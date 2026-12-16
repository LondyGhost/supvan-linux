package server

import (
	"bytes"
	"encoding/binary"
	"image"
	"net/url"
	"testing"

	"t50/internal/proto"
)

func TestImageMedia(t *testing.T) {
	legacy, more, err := imageMedia(url.Values{})
	if err != nil || more || legacy != proto.DefaultOptions() {
		t.Fatalf("legacy request changed: %+v, %v, %v", legacy, more, err)
	}
	for _, bad := range []string{"paper=blackmark", "paper=5", "paper=gap&gap=8", "gap=3", "paper=continuous&gap=-1", "paper=continuous&gap=101", "paper=continuous&gap=NaN", "paper=gap&paper=continuous", "more=true"} {
		q, _ := url.ParseQuery(bad)
		if _, _, err := imageMedia(q); err == nil {
			t.Errorf("accepted %s", bad)
		}
	}
}

func TestImageBatchSpacing(t *testing.T) {
	// 12 张分两批，每个间隔 8 mm，应有 11 个间隔。末张保持 30 mm。
	g := image.NewGray(image.Rect(0, 0, 384, 240))
	for _, tc := range []struct {
		query                string
		copies, spaces, code int
	}{
		{"paper=continuous&gap=8&more=1", 10, 10, 1},
		{"paper=continuous&gap=8", 2, 1, 1},
		{"paper=continuous&gap=8", 1, 0, 1},
		{"paper=continuous&gap=8&more=1", 1, 1, 1},
		{"paper=continuous&gap=0", 2, 0, 1},
		{"paper=gap", 2, 0, 2},
	} {
		q, _ := url.ParseQuery(tc.query)
		opts, more, err := imageMedia(q)
		if err != nil || !opts.SetMat || opts.MatCode != tc.code || opts.StartParam != tc.code {
			t.Fatalf("%s: %+v %v", tc.query, opts, err)
		}
		batch, err := imageBatch(g, opts, tc.copies, more)
		if err != nil || len(batch) != tc.copies {
			t.Fatalf("%s: %d copies, %v", tc.query, len(batch), err)
		}
		for i, blocks := range batch {
			var data []byte
			for _, b := range blocks {
				if int(b[3]>>6) != tc.code-1 {
					t.Fatal("wrong material in page header")
				}
				n := int(binary.LittleEndian.Uint16(b[4:6])) * 48
				data = append(data, b[14:14+n]...)
			}
			rows := 240
			if i < tc.spaces {
				rows += 64
			}
			if len(data) != rows*48 || data[233*48] != 255 || !bytes.Equal(data[234*48:], make([]byte, (rows-234)*48)) {
				t.Fatalf("%s copy %d: expected %d rows with white tail, got %d", tc.query, i+1, rows, len(data)/48)
			}
		}
	}
}
