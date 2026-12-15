//go:build linux

package proto

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"time"

	"golang.org/x/sys/unix"
)

// Device HID 设备句柄（hidraw）
type Device struct {
	f    *os.File
	path string
}

// Find 在 /sys/class/hidraw 里找 VID 1820 / PID 2073 对应的节点
func Find() (string, error) {
	nodes, _ := filepath.Glob("/sys/class/hidraw/hidraw*")
	want := "00001820:00002073"
	for _, n := range nodes {
		b, err := os.ReadFile(filepath.Join(n, "device", "uevent"))
		if err != nil {
			continue
		}
		for _, line := range strings.Split(string(b), "\n") {
			if strings.HasPrefix(line, "HID_ID=") {
				id := strings.TrimPrefix(line, "HID_ID=")
				parts := strings.Split(id, ":")
				if len(parts) == 3 && strings.EqualFold(parts[1]+":"+parts[2], want) {
					return "/dev/" + filepath.Base(n), nil
				}
			}
		}
	}
	// 退路：只有唯一一个 hidraw 节点就用它
	if len(nodes) == 1 {
		return "/dev/" + filepath.Base(nodes[0]), nil
	}
	return "", fmt.Errorf("未找到硕方打印机（/sys/class/hidraw 下无 1820:2073）")
}

// Open 打开 hidraw 节点
func Open(path string) (*Device, error) {
	f, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return nil, fmt.Errorf("打开 %s 失败（检查 udev 权限）: %w", path, err)
	}
	return &Device{f: f, path: path}, nil
}

// WriteReport 按 64 字节切片发送
func (d *Device) WriteReport(payload []byte) error {
	for i := 0; i < len(payload); i += reportLen - 1 {
		end := i + reportLen - 1
		if end > len(payload) {
			end = len(payload)
		}
		buf := make([]byte, reportLen)
		buf[0] = reportID
		copy(buf[1:], payload[i:end])
		if _, err := d.f.Write(buf); err != nil {
			return err
		}
	}
	return nil
}

// Read 读一个输入报文，从第 3 字节开始取 n 字节
func (d *Device) Read(n int, timeout time.Duration) []byte {
	fd := int(d.f.Fd())
	pfd := []unix.PollFd{{Fd: int32(fd), Events: unix.POLLIN}}
	ms := int(timeout / time.Millisecond)
	if ms <= 0 {
		ms = 1
	}
	cnt, err := unix.Poll(pfd, ms)
	if err != nil || cnt == 0 {
		return nil
	}
	buf := make([]byte, reportLen)
	got, err := d.f.Read(buf)
	if err != nil || got < 3 {
		return nil
	}
	if got < n+2 {
		n = got - 2
	}
	return buf[2 : 2+n]
}

// Cmd 发命令包并读应答
func (d *Device) Cmd(code byte, v1, v2 uint16, withV2 bool) ([]byte, error) {
	pkt := []byte{0xC0, 0x40, byte(v1 >> 8), byte(v1), code, 0x00, 0x08, 0x00}
	if withV2 {
		pkt = append(pkt, byte(v2>>8), byte(v2))
	}
	if err := d.WriteReport(pkt); err != nil {
		return nil, err
	}
	return d.Read(8, 500*time.Millisecond), nil
}

// Close 关闭设备
func (d *Device) Close() {
	if d.f != nil {
		d.f.Close()
	}
}
