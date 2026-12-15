package server

import (
	"encoding/json"
	"errors"
	"net/http/httptest"
	"testing"

	"t50/internal/proto"
)

func decodeResult(t *testing.T, body string) map[string]any {
	t.Helper()
	var got map[string]any
	if err := json.Unmarshal([]byte(body), &got); err != nil {
		t.Fatalf("invalid JSON: %v: %s", err, body)
	}
	return got
}

func TestWritePrintResultCompleted(t *testing.T) {
	r := httptest.NewRecorder()
	writePrintResult(r, 3, "384x240", 3, false)
	got := decodeResult(t, r.Body.String())
	if r.Code != 200 || got["ok"] != true || got["status"] != "completed" {
		t.Fatalf("unexpected result: code=%d body=%s", r.Code, r.Body.String())
	}
	if got["printed"] != true || got["dry_run"] != false {
		t.Fatalf("completion flags wrong: %s", r.Body.String())
	}
	if got["copies"] != float64(3) || got["label"] != "384x240" {
		t.Fatalf("copies/label wrong: %s", r.Body.String())
	}
	if got["message"] != "打印成功，共 3 张" {
		t.Fatalf("message wrong: %v", got["message"])
	}
}

func TestWritePrintResultDryRun(t *testing.T) {
	r := httptest.NewRecorder()
	writePrintResult(r, 1, "384x240", 3, true)
	got := decodeResult(t, r.Body.String())
	if got["ok"] != true || got["status"] != "dry_run" || got["printed"] != false {
		t.Fatalf("dry-run result wrong: %s", r.Body.String())
	}
	if got["dry_run"] != true || got["blocks"] != float64(3) {
		t.Fatalf("dry-run fields wrong: %s", r.Body.String())
	}
}

func TestStatusSummary(t *testing.T) {
	cases := map[string]struct {
		raw  []byte
		want string
	}{
		"ready":               {[]byte{0, 0, 0, 0}, "ready"},
		"label empty":         {[]byte{0x04, 0, 0, 0}, "label_empty"},
		"label not installed": {[]byte{0, 0, 0, 0x01}, "label_not_installed"},
		"cover open":          {[]byte{0, 0, 0x08, 0}, "cover_open"},
		"head hot":            {[]byte{0, 0x08, 0, 0}, "head_hot"},
		"label error":         {[]byte{0x02, 0, 0, 0}, "label_error"},
	}
	for name, tc := range cases {
		st := proto.ParseStatus(tc.raw)
		got, msg := statusSummary(st)
		if got != tc.want || msg == "" {
			t.Fatalf("%s: got %s/%q, want %s", name, got, msg, tc.want)
		}
	}
}

func TestWriteErrIsExplicitFailure(t *testing.T) {
	r := httptest.NewRecorder()
	writeErr(r, 503, errors.New("打印机未连接"))
	got := decodeResult(t, r.Body.String())
	if r.Code != 503 || got["ok"] != false || got["status"] != "failed" || got["printed"] != false {
		t.Fatalf("error result wrong: code=%d body=%s", r.Code, r.Body.String())
	}
	if got["error"] != "打印机未连接" {
		t.Fatalf("error message wrong: %s", r.Body.String())
	}
}
