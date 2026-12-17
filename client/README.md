# supvan-linux 客户端（Qt 6）

硕方 T50Pro 标签编辑器的 Linux 原生实现。界面按原版编辑器的结构还原，画布和打印链路
是重新实现的；不依赖 SupvanEditor、.NET 或厂商驱动。

> 非官方项目，与硕方公司无隶属关系。只在 T50Pro 上验证过，打印前请先用废标试打。

![新建标签](docs/screenshots/new-label.webp)

## 功能

- **界面**：菜单栏、五组功能区、对象面板、标尺画布、页面面板、状态栏。
- **新建标签**：横幅、打印机选择、分类树、图库、介质预设；选中后按实际尺寸建立画布。
- **画布对象**
  - 文本：双击直接输入，`Alt+Enter` 换行，框随内容伸缩；字号 2–12 mm、粗体/斜体/下划线、
    旋转 0/90/180/270、水平镜像/垂直翻转、对齐、层序、撤销/重做。
  - 条码：Code 128B（内置），链接 zint 后支持 Code 39/93、Codabar、ITF、EAN/UPC 等 13 种。
  - 图片：按比例放入毫米框，PDF 中嵌入原图。
  - 线条、矩形、表格、矢量符号、装饰框。
  - Excel/CSV 数据绑定：按列填值，按行连续打印，可读取「份数/数量」列。
- **工程文件**：打开、编辑、另存为原版 `.sef`；常见文本、条码、图片、线条、矩形、表格、
  符号、装饰框可映射。`.set` / `.tpf` 尚未支持。
- **输出**：PDF（按耗材物理尺寸）、ZPL、TSPL。
- **打印**
  - 系统打印对话框（CUPS）；
  - TCP raw（默认 9100，发 ZPL）；
  - CUPS raw 队列（`lp -o raw`，发 TSPL）；
  - T50Pro HID 直打：画布按 8 px/mm 光栅化，交给内置的 `supvan-hid`（原 `t50png`）走 hidraw，支持浓度、速度、
    份数、`SET_MAT` 耗材类型、复位策略和逐行 Excel 打印。

## 构建

### 依赖

- CMake 3.16+、C++17 编译器
- Qt 6：Widgets、PrintSupport、Network
- zlib
- Go 1.24+（构建 `supvan-hid`；成品客户端包已包含，不需要另装 Go）
- 可选：Qt6 Pdf（导入 PDF）、zint（完整一维码类型）、中文字体（Noto Sans CJK 等）

Arch：

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-tools zlib zint qt6-pdf go
```

Debian/Ubuntu：

```bash
sudo apt install build-essential cmake qt6-base-dev qt6-pdf-dev zlib1g-dev libzint-dev golang-go
```

### 编译

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

可选组件找不到时 CMake 会打印 warning，程序仍可编译：

- 没有 Qt6 Pdf：导入 PDF 菜单显示提示。
- 没有 zint：条码退回内置 Code 39 / Code 128。

### HID 直打辅助程序

```bash
cd supvan-hid
go build -o supvan-hid ./cmd/supvan-hid
```

GUI 会依次查找：

1. 环境变量 `SUPVAN_HID`，旧 `SUPVAN_T50PNG` 仍兼容
2. 可执行文件同目录的 `supvan-hid`
3. 源码树 `supvan-hid/supvan-hid`
4. 安装路径 `/usr/libexec/supvan/supvan-hid` 或 `/usr/local/lib/supvan/supvan-hid`

也可以用 `--dump-icons` 生成图标和 `.desktop` 文件，方便装进应用菜单。

### udev 权限

```bash
sudo install -m 644 ../server/deploy/99-supvan.rules /etc/udev/rules.d/
sudo groupadd -f plugdev
sudo usermod -aG plugdev "$USER"
sudo udevadm control --reload-rules
sudo udevadm trigger
```

重新登录后，`/dev/hidraw*` 应对 `plugdev` 组可读写（`0660`）。

## 运行

```bash
./build/supvan --papers papers.json
```

程序启动即主编辑窗口；通过「文件 > 新建」或功能区「标签尺寸」选择耗材。
常用启动参数：

| 参数 | 说明 |
| --- | --- |
| `--papers <path>` | 介质目录 JSON，默认 `papers.json` |
| `--symbols <path>` | 符号库 JSON（可选，仓库不附带） |
| `--frames <path>` | 装饰框库 JSON（可选，仓库不附带） |
| `--open-sef <path>` | 启动时打开 `.sef` 工程 |
| `--paper-index <n>` | 启动时选中第 n 个介质预设（从 0 开始） |
| `--export-pdf <path>` | 无头导出 PDF |
| `--export-zpl <path>` | 无头导出 ZPL |
| `--export-tspl <path>` | 无头导出 TSPL |
| `--print-once` | 把当前画布打印一张 |
| `--print-excel <path[#range[#copies|excel]]>` | 按 Excel 逐行真打印 |
| `--print-raster-shot <path>` | 只保存打印光栅 PNG，不连接打印机 |

完整参数（含截图/自检/对话框取证开关）见 `./build/supvan --help`。

### 快捷键

| 按键 | 动作 |
| --- | --- |
| `Esc` | 取消当前编辑/工具 |
| `Delete` | 删除选中对象 |
| `Ctrl+Z` / `Ctrl+Y` | 撤销 / 重做 |
| `Ctrl+C` / `Ctrl+X` / `Ctrl+V` | 复制 / 剪切 / 粘贴（偏移 2 mm） |
| `Ctrl+A` | 全选 |
| `Alt+Enter` | 文本换行 |

## 运行时数据

| 文件 | 是否随仓库提供 | 用途 |
| --- | --- | --- |
| `papers.json` | 是 | 1496 个介质预设：尺寸、内边距、纸面色、方向 |
| `symbols.json` | **否** | 原版矢量符号库，约 11 MB；仓库不附带 |
| `frames.json` | **否** | 原版内置装饰框；仓库不附带 |

缺少 `symbols.json` / `frames.json` 时，符号和装饰框面板为空，其他功能不受影响。
如果你合法持有原版软件，可以自行导出后用 `--symbols` / `--frames` 指定。
`papers.json` 是介质尺寸数据，随仓库提供以便开箱即用。

## 打印链路

HID 直打不经过 CUPS：

1. 画布按 8 px/mm 渲染成灰度图；
2. `supvan-hid` 按 T50Pro 的 384 点头轴转置、压缩、补白；
3. 通过 hidraw 发送协议块，可选 `SET_MAT` 声明耗材类型；
4. 按走纸行数和速度估算结束时间，再回读状态。

50×30 白标和 02F 旗形标已在真机验证。其他耗材需要检查走纸方向、首行偏移和
`paper_direction`；不同固件可能不同。

网络打印：

- TCP raw：把 ZPL 发到 `host:9100`；
- CUPS raw：`lp -o raw` 发送 TSPL；
- 系统打印对话框：由 CUPS 驱动渲染。

这里的「网络打印」和「设备设置」里的网络地址都是 TCP raw / ZPL 通道，不是本仓库
Go 服务的 HTTP API；客户端目前不调用服务端接口。

## 已知限制

- 只在 T50Pro（`1820:2073`）验证；没有在其他硕方型号上测试。
- `.sef` 只覆盖常见对象；`DrawSymbol`、`DrawPowerIdentification`、`DrawShearBox` 等
  尚未映射，`.set` / `.tpf` 未实现。
- 图片只进 PDF/HID 光栅，不生成 ZPL/TSPL 位图指令。
- 条码类型、宽窄比、人眼可读行的部分参数按原版推断，未逐型号实测。
- 表格没有合并/拆分单元格；多页模型和部分功能区命令仍是占位。
- 原版纸面 `backgroundImg` 未随仓库提供，圆角/模切缝只能近似。
- 装饰框、符号库需要自备素材。
- 没有云同步、账号、授权或固件更新功能。

## 目录

```
client/
├── CMakeLists.txt
├── src/                 编辑器、画布、条码、Excel、导出、打印
├── supvan-hid/          Go HID 助手源码（产物 supvan-hid）
├── papers.json          介质预设
├── cal/                 校准测试图
├── samples/             .sef / Excel / CSV 样例
└── docs/screenshots/    界面截图
```

## 许可证

MIT，见仓库根目录 [LICENSE](../LICENSE)。原版商标、界面素材和符号库不在许可范围内。
