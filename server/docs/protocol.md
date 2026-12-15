# T50Pro HID 协议要点

原厂程序在 Windows 上直接写 HID 设备，绕过打印子系统：

```
\\?\hid#vid_1820&pid_2073&mi_00#...#{4d1e55b2-f16f-11cf-88cb-001111000030}
```

设备是复合设备：`MI_00` = HID（UsagePage `0xFF00`，打印与状态通道），
`MI_02` = U 盘（固件/模板）。Linux 下枚举成 `/dev/hidraw*`，不是
`/dev/usb/lp0`，也不需要 CUPS。

## 报文

HID 输入输出都是 **65 字节**：输出 `[0x00][64 数据]`；输入有效数据从第 3 字节开始。

命令包：

```
C0 40 hi(v) lo(v) cmd 00 08 00           读 8 字节应答
C0 40 hi(v1) lo(v1) cmd 00 08 00 hi(v2) lo(v2)
```

| 码 | 名称 | 用途 |
|---|---|---|
| 16 | BUF_FULL | 缓冲区状态，v1=长度，v2=速度 |
| 17 | INQUIRY_STA | 查状态 |
| 18 | CHECK_DEVICE | 检测设备 |
| 19 | START_PRINT | 开始打印 |
| 20 | STOP_PRINT | 停止打印 |
| 34 | RD_LAB_DPI | 读标签 DPI |
| 92 | TRANSFER | 传输数据，v=压缩后长度 |

状态位：`b0&0x01` 缓冲满、`b1&0x04` 设备忙、`b2&0x40` 正在打印、
`b3&0x01` 未装耗材。

## 图像链路

```
标签图（视觉方向）
  → 转置（SetImg 的 Rotate90FlipNone + FlipX，复合后等于矩阵转置）
  → 灰度 < 240 判黑，1bpp，1=黑，LSB-first
  → 分块：4096 字节 = 14 字节头 + 行数据 + 补零
  → 拼接 → LZMA1 → HID 报文
```

块头 14 字节：`[0-1]` 校验和 `[2-3]` PAGE_REG_BITS `[4-5]` 行数
`[6]` 行字节数 `[7]` 0 `[8-9]` marginPrevIndex `[10-11]` 1
`[12]` RedDeepness `[13]` 0。

校验和：

```go
n7 := rows*rowBytes + 14
s := sum(buf[2:14])
for l := 0; l < n7/256; l++ { s += buf[(l+1)*256-1] }
buf[0], buf[1] = byte(s), byte(s>>8)
```

LZMA：dict 8192 / lc3 / lp0 / pb2，13 字节头（5 props + 8 字节小端长度）
+ 裸流，无结束标记。

> 注意：.NET 的 `Rotate90FlipNone` 是顺时针，Pillow 的 `ROTATE_90` 是逆时针。
> 用 Pillow 对照验证时要拿 `ROTATE_270`，否则差 180°。

## 打印方向与走纸

远程打印统一在分块前按 cal11 校准处理：

- 横轴是打印头方向，纵轴是走纸方向。
- 不按首个黑点裁空白，保留整幅高度。
- 50×30 mm 白标输出每行 48 字节、共 240 行，末尾补白。
- 起印补偿 6 行，尽量在纸边留 1 mm 空白。
- 同一打印任务的第一份执行 `Rehome`，后续份不重复回原点。

打印结束判定按走纸行数 ÷ 8 ÷ 速度 + 2 秒等待，然后回读空闲和故障状态，
不依赖 `printingStation` 单一位。任务返回成功表示数据已发送且设备回到空闲；
出纸质量仍以实物为准。

离线校验：

```bash
go test ./internal/proto -v
```

`testdata/cal11_dump.png` 是实打通过的校准图，测试会逐点比对生成的位图。
