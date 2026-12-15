//go:build windows

package proto

import (
	"fmt"
	"strings"
	"time"

	"golang.org/x/sys/windows"
	"golang.org/x/sys/windows/registry"
)

// Device HID 设备句柄
type Device struct {
	h    windows.Handle
	ev   windows.Handle
	ov   *windows.Overlapped
	path string
}

var errPending = windows.ERROR_IO_PENDING

// hidGUID HID 设备接口类 GUID
const hidGUID = "{4d1e55b2-f16f-11cf-88cb-001111000030}"

// Find 返回打印机 HID 设备路径。
//
// 注册表里的 SymbolicLink 经常是空的，所以改为用枚举键下的实例名拼出
// 标准 HID 设备接口路径，再逐个尝试打开，能打开的就是当前在线的那个。
func Find() (string, error) {
	const base = `SYSTEM\CurrentControlSet\Enum\HID\VID_1820&PID_2073&MI_00`
	k, err := registry.OpenKey(registry.LOCAL_MACHINE, base, registry.ENUMERATE_SUB_KEYS)
	if err != nil {
		return "", fmt.Errorf("未找到设备（VID_1820&PID_2073&MI_00）: %w", err)
	}
	defer k.Close()

	names, err := k.ReadSubKeyNames(-1)
	if err != nil || len(names) == 0 {
		return "", fmt.Errorf("设备未安装驱动或未连接")
	}
	for _, inst := range names {
		p := `\\?\hid#vid_1820&pid_2073&mi_00#` + strings.ToLower(inst) + `#` + hidGUID
		if d, err := Open(p); err == nil {
			d.Close()
			return p, nil
		}
	}
	return "", fmt.Errorf("设备存在但打不开（可能被独占）")
}

// Open 以共享模式打开设备（SupvanEditor 开着也能同时用）
func Open(path string) (*Device, error) {
	p, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return nil, err
	}
	h, err := windows.CreateFile(p,
		windows.GENERIC_READ|windows.GENERIC_WRITE,
		windows.FILE_SHARE_READ|windows.FILE_SHARE_WRITE,
		nil, windows.OPEN_EXISTING, windows.FILE_FLAG_OVERLAPPED, 0)
	if err != nil {
		return nil, fmt.Errorf("打开设备失败: %w", err)
	}
	ev, err := windows.CreateEvent(nil, 1, 0, nil)
	if err != nil {
		windows.CloseHandle(h)
		return nil, err
	}
	ov := &windows.Overlapped{HEvent: ev}
	return &Device{h: h, ev: ev, ov: ov, path: path}, nil
}

func (d *Device) io(fn func(windows.Handle, []byte, *uint32, *windows.Overlapped) error,
	buf []byte, timeout time.Duration) (int, error) {

	windows.ResetEvent(d.ev)
	var n uint32
	err := fn(d.h, buf, &n, d.ov)
	if err != nil {
		if err != errPending {
			return 0, err
		}
		ms := uint32(timeout / time.Millisecond)
		r, werr := windows.WaitForSingleObject(d.ev, ms)
		if werr != nil {
			return 0, werr
		}
		if r == uint32(windows.WAIT_TIMEOUT) {
			windows.CancelIo(d.h)
			return 0, nil
		}
		if err := windows.GetOverlappedResult(d.h, d.ov, &n, false); err != nil {
			return 0, err
		}
	}
	return int(n), nil
}

// WriteReport 按 64 字节切片发送，每片前置报文 ID 0
func (d *Device) WriteReport(payload []byte) error {
	for i := 0; i < len(payload); i += reportLen - 1 {
		end := i + reportLen - 1
		if end > len(payload) {
			end = len(payload)
		}
		buf := make([]byte, reportLen)
		buf[0] = reportID
		copy(buf[1:], payload[i:end])
		if _, err := d.io(windows.WriteFile, buf, 2*time.Second); err != nil {
			return err
		}
	}
	return nil
}

// Read 读一个输入报文，返回从第 3 字节开始的 n 字节
func (d *Device) Read(n int, timeout time.Duration) []byte {
	buf := make([]byte, reportLen)
	got, err := d.io(windows.ReadFile, buf, timeout)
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
	if d.h != 0 {
		windows.CloseHandle(d.h)
		d.h = 0
	}
	if d.ev != 0 {
		windows.CloseHandle(d.ev)
		d.ev = 0
	}
}
