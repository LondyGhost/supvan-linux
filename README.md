# 硕方 T50Pro Linux 客户端与服务端

把硕方 T50Pro 标签打印机接到 Linux：一个 Qt 6 桌面编辑器，加一个 Go 打印服务。
不安装 SupvanEditor、不安装厂商驱动，直接通过 hidraw 驱动设备。

> 非官方项目，与硕方公司无隶属关系。设备协议通过互操作分析得到，目前只在
> T50Pro（`VID_1820:PID_2073`）上验证过。打印会让设备真实出纸，请先用
> 50×30 mm 耗材试打。

![桌面客户端](client/docs/screenshots/editor.webp)

## 两个组件

| 目录 | 内容 | 入口 |
| --- | --- | --- |
| [`client/`](client/) | Qt 6 Widgets 标签编辑器：模板/尺寸选择、文本/条码/图片/表格/符号、`.sef` 打开与保存、PDF/ZPL/TSPL 导出、HID 直打 | `client/build/supvan` |
| [`server/`](server/) | Go 单二进制：命令行 + HTTP API，模板渲染、图片光栅打印、状态查询、鉴权 | `supvan-server` |
| [`server/deploy/`](server/deploy/) | systemd、udev、Docker、nfpm、PKGBUILD | — |

客户端是本地桌面程序，通过 `supvan-hid`（原 `t50png`）直接写 hidraw；服务端面向手机 App、
脚本或远程调用，通过 HTTP 接收任务。两者是**独立程序，只是放在同一个仓库**，
共用同一套 T50Pro 光栅协议知识，可以独立部署。

注意：客户端菜单里的「网络打印 (TCP 9100)」和「设备设置」里的网络地址，是向原版
界面看齐的 **TCP raw / ZPL** 通道，目标是网络打印机或打印服务器，**不是本仓库 Go
服务的 HTTP API**。目前客户端不调用服务端接口；如果以后需要「桌面客户端 → Go 服务」
的远程打印，可以在客户端打印后端里新增一个 HTTP backend。

```mermaid
flowchart LR
    subgraph Linux 主机
        C[Qt 6 客户端] --> H[supvan-hid / HID]
        S[Go 打印服务] --> H
    end
    A[安卓 App / 脚本] -->|HTTPS + X-API-Key| S
    H --> P[硕方 T50Pro]
```

## 一键生成安装包

在 Linux 构建机上的仓库根目录执行 `./package.sh`，于 `dist/` 生成客户端和服务端各三种格式：

| 程序 | DEB（Ubuntu/Debian） | RPM（Fedora/RHEL） | ZST（Arch Linux） |
| --- | --- | --- | --- |
| 客户端 `supvan-client` | `supvan-client_2.0.0_amd64.deb` | `supvan-client-2.0.0.x86_64.rpm` | `supvan-client-2.0.0-1-x86_64.pkg.tar.zst` |
| 服务端 `supvan-server` | `supvan-server_2.0.0_amd64.deb` | `supvan-server-2.0.0.x86_64.rpm` | `supvan-server-2.0.0-1-x86_64.pkg.tar.zst` |

- 首次执行 `./scripts/build-package-images.sh` 下载并准备三个发行版的 Qt 编译 SDK 和 Go 1.24。构建机需 Docker 或 Podman、bash；`package.sh` 会使用本机 nfpm 或下载 nfpm 2.41。准备完成后可以断网打包。
- 仅打服务端运行 `./package.sh server`，仅打客户端运行 `./package.sh client`。Arm64 包需在 Arm64 构建机上构建。`./scripts/verify-packages.sh deb rpm zst` 在干净系统镜像中验证安装、启动和模拟服务。
- 客户端包自带 Qt 运行库、X11/输入法/Qt 插件和 `supvan-hid` USB 助手；系统图形驱动与字体仍由发行版提供。两个包可以单独按需安装，服务端监听和设备权限沿用现有约定。

## 功能

**客户端**

- 1496 个介质预设（`papers.json`），支持 02F/03F 线缆标签、旗形标、50×30 等常见耗材。
- 文本（双击画布直接输入、自动伸缩、字号/粗斜体/下划线）、Code 128/Code 39
  等条码、图片、线条、矩形、表格、矢量符号、装饰框。
- 多选、拖动、缩放、旋转、镜像、层序、对齐/分布、撤销/重做、剪贴板。
- Excel/CSV 数据绑定与逐行连续打印，可按行指定份数。
- 打开/保存原版 `.sef` 工程；导出 PDF、ZPL、TSPL。
- 打印：系统打印对话框（CUPS）、TCP raw、CUPS raw 队列，以及 T50Pro HID 直打。

**服务端**

- 模板、自由文字、画布对象、图片四类打印入口，预览与真打共用同一套排版。
- 119 个内置模板，支持外部模板目录覆盖。
- `T50_DRYRUN=1` 模拟模式：没接打印机也能跑完渲染、分块、LZMA 全流程。
- 默认只监听 `127.0.0.1`，API 密钥只接受 `X-API-Key` 请求头。
- 静态编译，支持 Linux x86/ARM 和 Windows；提供 systemd、Docker、Cloudflare Tunnel 示例。

## 快速开始

### 客户端

需要 CMake 3.16+、C++17、Qt 6（Widgets / PrintSupport / Network）、zlib。
HID 助手 `supvan-hid` 需 Go 1.24+。可选：Qt6 Pdf（导入 PDF）、zint（完整一维码类型）。

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-tools zlib zint qt6-pdf go
# Debian/Ubuntu 对应：build-essential cmake qt6-base-dev qt6-pdf-dev zlib1g-dev libzint-dev golang-go

git clone https://github.com/LondyGhost/supvan-linux.git
cd supvan-linux/client

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# HID 直打辅助程序（GUI 会按相对路径查找）
(cd supvan-hid && go build -o supvan-hid ./cmd/supvan-hid)

./build/supvan --papers papers.json
```

首次使用 HID 直打前，安装 udev 规则并把当前用户加入 `plugdev`：

```bash
sudo install -m 644 ../server/deploy/99-supvan.rules /etc/udev/rules.d/
sudo groupadd -f plugdev
sudo usermod -aG plugdev "$USER"
sudo udevadm control --reload-rules
sudo udevadm trigger
```

重新登录后生效。可用 `SUPVAN_HID` 指定 `supvan-hid` 路径，旧变量 `SUPVAN_T50PNG` 仍兼容。客户端包已包含助手，通常不用单独编译。

### 服务端

```bash
cd server
go build -o supvan-server ./cmd/t50

# 先干跑，不接打印机
T50_DRYRUN=1 ./supvan-server serve --port 8848

# 真打：确保当前用户能读写 /dev/hidraw*
./supvan-server serve --port 8848 --auth "$(openssl rand -hex 24)"
```

完整 API、部署和协议说明见 [`server/README.md`](server/README.md)、
[`server/docs/app-api.md`](server/docs/app-api.md) 和
[`server/docs/protocol.md`](server/docs/protocol.md)。

## 仓库结构

```
supvan-linux/
├── client/                 Qt 6 桌面客户端
│   ├── src/                编辑器、画布、条码、导出、打印后端
│   ├── supvan-hid/         Go HID 打印助手源码，构建产物为 supvan-hid
│   ├── papers.json         介质预设（随仓库提供）
│   ├── cal/                校准/测试图
│   ├── samples/            .sef / Excel / CSV 样例
│   └── docs/screenshots/   界面截图
├── server/                 Go 打印服务
│   ├── cmd/t50/            CLI 与服务入口
│   ├── internal/           协议、渲染、HTTP、配置
│   ├── templates/          119 个模板 JSON
│   ├── deploy/             systemd / udev / Docker / 打包
│   └── docs/               API 与协议文档
├── SECURITY.md
├── CHANGELOG.md
└── LICENSE
```

## 第三方素材

仓库**不附带**从原版软件提取的第三方美术素材：

- `client/symbols.json`（原版符号库，约 11 MB）
- `client/frames.json`（原版内置装饰框）

符号面板和装饰框在缺少这些文件时会为空，但编辑器、模板、条码和打印仍可正常使用。
如果你合法持有原版软件，可以自行导出，并用 `--symbols <path>` / `--frames <path>` 指定。
仓库也不包含原厂二进制、反编译工程和厂商驱动。

## 已知限制

- 只在 T50Pro 上验证；主要实打覆盖 50×30 白标和 02F 旗形标，其他耗材需要自行校准。
- `.sef` 读写覆盖常见对象，但不是完整格式实现；`.set` / `.tpf` 尚未支持。
- 图片对象不会进入 ZPL/TSPL 命令流，只走 PDF 或 HID 光栅。
- 客户端部分菜单/功能区命令仍是占位，具体见 [`client/README.md`](client/README.md)。
- 服务端没有用户体系和限流；公网部署请放在 Cloudflare Tunnel、Tailscale 或带 TLS 的
  反向代理后面，并始终设置 `T50_AUTH`。
- 商标和原版界面版权归硕方公司所有；本项目仅用于互操作和个人学习。

## 许可证

代码以 [MIT](LICENSE) 发布。随仓库提供的 `papers.json` 是介质尺寸数据；
其来源和再分发条件请自行评估。第三方商标、图标和素材不在许可范围内。
