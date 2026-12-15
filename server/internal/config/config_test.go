package config

import (
	"os"
	"testing"
)

// useTempConfigDir 把配置目录指到临时目录，避免动用户真实配置
func useTempConfigDir(t *testing.T) {
	t.Helper()
	dir := t.TempDir()
	t.Setenv("APPDATA", dir)         // Windows
	t.Setenv("XDG_CONFIG_HOME", dir) // Linux
	t.Setenv("HOME", dir)            // 兜底
}

func TestPrintParamsRoundTrip(t *testing.T) {
	useTempConfigDir(t)

	c := Load()
	if c.Deepness != DefDeepness || c.Speed != DefSpeed || c.Copies != DefCopies {
		t.Fatalf("默认打印参数不对: %+v", c)
	}

	c.Deepness, c.Speed, c.Copies = 6, 40, 3
	if err := Save(c); err != nil {
		t.Fatal(err)
	}

	got := Load()
	if got.Deepness != 6 || got.Speed != 40 || got.Copies != 3 {
		t.Fatalf("打印参数没存住: %+v", got)
	}
}

func TestClampPrint(t *testing.T) {
	cases := []Config{
		{Deepness: 0, Speed: 0, Copies: 0},
		{Deepness: 99, Speed: 200, Copies: -3},
	}
	for _, in := range cases {
		c := in
		c.ClampPrint()
		if c.Deepness < 1 || c.Deepness > 8 {
			t.Errorf("浓度未收敛: %d", c.Deepness)
		}
		if c.Speed < 20 || c.Speed > 60 {
			t.Errorf("速度未收敛: %d", c.Speed)
		}
		if c.Copies < 1 || c.Copies > 99 {
			t.Errorf("份数未收敛: %d", c.Copies)
		}
	}
}

func TestSaveKeepsPort(t *testing.T) {
	useTempConfigDir(t)

	if err := Save(&Config{Port: 9123, Auth: "k", Deepness: 5, Speed: 30, Copies: 2}); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(Path()); err != nil {
		t.Fatalf("配置文件没写出来: %v", err)
	}
	got := Load()
	if got.Port != 9123 || got.Auth != "k" {
		t.Fatalf("服务配置丢失: %+v", got)
	}
	if got.Deepness != 5 || got.Speed != 30 || got.Copies != 2 {
		t.Fatalf("打印参数丢失: %+v", got)
	}
}
