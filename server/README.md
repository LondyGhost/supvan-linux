# 硕方 T50Pro 打印服务（Go）

不装 SupvanEditor、不装厂商驱动，直接通过 HID 驱动硕方 T50Pro 打印标签。
一个静态二进制，同时提供命令行和 HTTP API，可跑在 Windows、Linux x86 和 Linux ARM 上。

> 非官方项目，与硕方公司无隶属关系。协议通过互操作分析得到，只在 T50Pro
>（`VID_1820:PID_2073`）上验证过。使用前请先在 50×30 mm 耗材上试打。

## 功能

- **CLI**：列模板、看字段、预览 PNG、打印文字/模板、查打印机状态。
- **HTTP API**：模板、预览、打印、图片光栅打印、状态、历史记录，供手机 App 或脚本调用。
- **图片打印**：PNG / JPEG / GIF 直接上传，按 `contain` / `cover` / `stretch` 铺进标签。
- **模板渲染**：内置 4 个通用模板，另带 115 个 T50Pro 官方耗材模板。
- **模拟模式**：没接打印机也能跑完渲染、分块、LZMA 全流程。
- **单文件部署**：`CGO_ENABLED=0` 静态编译，目标机不需要 Go、CUPS 或 Python。

Linux 端 Qt 6 图形客户端在本仓库的 `client/`；安卓客户端单独维护。

## 快速开始

需要 Go 1.23 或更高版本。

```bash
git clone https://github.com/LondyGhost/supvan-linux.git
cd supvan-linux/server

# 交叉编译 Windows / Linux amd64 / Linux arm64
./deploy/build.sh

# 或者只编当前平台
go build -o t50 ./cmd/t50
```

### 命令行

```bash
./t50 list                                  # 列出模板
./t50 show price_50x30                      # 查看模板字段
./t50 preview --template price_50x30 --out p.png
./t50 print --template price_50x30 \
    --set name=农夫山泉 --set price=￥2.00 # 按模板打印
./t50 print --text "网络故障，正在检修" --width 50 --height 30
./t50 status                                # 打印机状态
```

常用参数：

| 参数 | 说明 |
|---|---|
| `--template <ID>` | 模板 ID |
| `--set k=v` | 字段值，可重复 |
| `--text <文字>` | 不套模板，直接打文字 |
| `--width/--height <mm>` | 视觉宽高，默认 50×30 |
| `--size <磅>` | 字号，默认 14 |
| `--align left\|center\|right` | 对齐，默认 center |
| `--bold` | 加粗（默认开） |
| `--border` | 加边框 |
| `--copies <n>` | 份数 |
| `--deepness <1-8>` | 浓度，默认 4 |
| `--speed <20-60>` | 速度，默认 60 |
| `--dry-run` | 只生成数据，不发送 |
| `--device <路径>` | 指定 HID 设备，默认自动查找 |

### 启动 HTTP 服务

默认只监听 `127.0.0.1`，并且建议始终设置 API 密钥：

```bash
export T50_AUTH="$(openssl rand -hex 24)"
./t50 serve --port 8848
```

需要手机在同一局域网直连时：

```bash
./t50 serve --host 0.0.0.0 --port 8848 --auth "$T50_AUTH"
```

只把端口开放给可信网段，不要直接映射到公网。跨公网请用 Cloudflare Tunnel、
Tailscale 或带 TLS 的反向代理。

## HTTP API

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/health` | 健康检查（不需要密钥） |
| GET | `/` | 自述页：设备、在线状态、鉴权开关 |
| GET | `/api/status` | 打印机状态 |
| GET | `/api/groups` | 模板分类 |
| GET | `/api/templates` | 全部模板（含字段定义） |
| GET | `/api/templates/<id>` | 单个模板 |
| GET | `/api/thumb?id=<id>` | 模板缩略图 PNG |
| GET | `/api/history?limit=20` | 最近打印记录 |
| POST | `/api/preview` | 模板/文字预览，返回 PNG |
| POST | `/api/print` | 模板/文字打印 |
| POST | `/api/print_text` | 同 `/api/print` |
| POST | `/api/preview_design` | 画布对象排版预览，返回 PNG |
| POST | `/api/print_design` | 画布对象排版打印 |
| POST | `/api/preview_image` | 图片预览，返回 PNG |
| POST | `/api/print_image` | 图片光栅打印 |

除 `/` 和 `/api/health` 外，都需要请求头：

```
X-API-Key: <密钥>
```

不接受 URL 查询参数传密钥。完整请求/响应格式、状态字段和示例见
[`docs/app-api.md`](docs/app-api.md)。

## Linux 部署

下面的命令都在 `server/` 目录里执行。

### 一键安装（systemd）

```bash
sudo ./deploy/install.sh
```

脚本会：

1. 安装中文字体（渲染必需）。
2. 安装 `supvan-server` 到 `/usr/bin/supvan-server`（Debian / Fedora / Arch 的成品包）。
3. 创建运行用户和 `plugdev` 组，写 udev 规则（`0660`，不是 `0666`）。
4. 生成随机 API 密钥，写入 `/etc/t50/env`（权限 `600`）。
5. 注册 `t50.service`，开机自启，默认只监听 `127.0.0.1`。
6. 自检并打印 API 密钥。

需要局域网直连时，把 `/etc/t50/env` 里的 `T50_ADDR` 改成 `0.0.0.0`，
再 `sudo systemctl restart t50`。

### 用户级 systemd

不想用 root 服务时，可以用当前用户运行，并开启 lingering 让开机后也启动：

```bash
install -Dm755 dist/t50-linux-amd64 ~/.local/bin/supvan-server
mkdir -p ~/.config/t50 ~/.local/state/t50

cat > ~/.config/t50/env <<EOF
T50_ADDR=127.0.0.1
T50_PORT=8848
T50_AUTH=$(openssl rand -hex 24)
T50_DATA=$HOME/.local/state/t50
EOF
chmod 600 ~/.config/t50/env

install -Dm644 deploy/t50-user.service ~/.config/systemd/user/t50.service
systemctl --user daemon-reload
systemctl --user enable --now t50
loginctl enable-linger "$USER"
```

查看日志：`journalctl --user -u t50 -f`。

### Docker

```bash
docker build -t t50 -f deploy/Dockerfile .

T50_AUTH="$(openssl rand -hex 24)"
docker run -d --name t50 --restart=always \
    --device /dev/hidraw0 \
    -e T50_AUTH="$T50_AUTH" \
    -p 127.0.0.1:8848:8848 \
    -v t50-data:/data \
    t50
echo "API 密钥: $T50_AUTH"
```

镜像基于 Alpine，只多一个中文字体包。必须把打印机的 hidraw 节点映射进容器。
`-p 127.0.0.1:8848:8848` 只把端口绑在宿主机回环上；需要局域网访问时再改绑定地址，
并确保有防火墙和 API 密钥。

### Cloudflare Tunnel（公网 HTTPS）

服务保持只监听回环，TLS 在 Cloudflare 边缘终止：

```yaml
# /etc/cloudflared/config.yml
ingress:
  - hostname: print.example.com
    service: http://127.0.0.1:8848
  - service: http_status:404
```

```bash
cloudflared tunnel route dns <tunnel-id> print.example.com
sudo cloudflared tunnel --config /etc/cloudflared/config.yml ingress validate
sudo systemctl restart cloudflared-tunnel
curl https://print.example.com/api/health
```

### 本地 HTTPS

不走隧道、想直接开 HTTPS 时，可以生成自签名证书：

```bash
./t50 certgen --out ./tls --host print.example.com --days 365
./t50 serve --host 0.0.0.0 --port 8443 \
    --tls-cert ./tls/cert.pem --tls-key ./tls/key.pem \
    --auth "$T50_AUTH"
```

手机需要手动信任这张证书；正式使用更推荐 Cloudflare Tunnel 或受信任的证书。

## 模拟模式

打印机没接时也能联调：

```bash
T50_DRYRUN=1 T50_AUTH=test ./t50 serve --port 8848
# 或
./t50 serve --device dryrun --auth test
```

渲染、分块、LZMA 全部照跑，只是不写 HID。`/api/print` 返回
`{"ok":true,"dry_run":true,"blocks":3}`，`/api/status` 返回 `dry_run:true`。

## 模板

`templates/*.json`，坐标单位 mm，原点左上角，和预览看到的一致。模板会编译进二进制；
也可以用环境变量 `T50_TEMPLATES=/path` 加载外部模板覆盖。

```json
{
  "id": "price_50x30",
  "name": "商品价签 50×30",
  "width_mm": 50,
  "height_mm": 30,
  "paper_direction": 1,
  "shape": "panel",
  "tail_mm": 0,
  "fold": false,
  "border": true,
  "elements": [
    {"type":"text","key":"name","label":"品名",
     "x":2,"y":2,"w":46,"h":11,
     "size":13,"bold":true,"align":"center","valign":"middle",
     "default":"商品名称"}
  ]
}
```

- `width_mm` = 视觉宽度 = 长边方向（`paper_direction=1` 时就是打印头方向，超过 48 mm 会裁到 384 点）。
- `height_mm` = 视觉高度 = 纸宽。
- `paper_direction` = 1 常规、0 反向，决定哪一维落在打印头上。
- `shape` = `rect` / `flag` / `jewel` / `index` / `double` / `panel`，只是元数据，不参与打印。
- `tail_mm`、`tail_width_mm` = 旗型绕线尾，从右侧伸出，不打印。
- `fold` = 是否画对折虚线；`segments` = 沿长度方向的段数。
- `align`：`left` / `center` / `right`；`valign`：`top` / `middle` / `bottom`。
- `size` 单位磅，按 203 dpi 换算。
- 元素的 `default` 是预填文字；留空即空白标签。

模板库 = 4 个通用模板 + 115 个 T50Pro 官方耗材模板。生成脚本依赖原厂反编译数据，
不在这个仓库里；模板 JSON 已经生成并入库。

## 协议

HID 报文、图像分块、LZMA 参数和走纸方向等细节见
[`docs/protocol.md`](docs/protocol.md)。

## 目录结构（本目录）

```
├── cmd/t50/main.go        命令行 / 服务入口
├── internal/proto/        HID 协议：位图打包、LZMA、传输、状态机
├── internal/render/       模板渲染（opentype 字体，支持 .ttc）
├── internal/server/       HTTP API（不含网页前端）
├── internal/config/       配置（端口 / 密钥 / 打印参数）
├── assets.go              内嵌 templates/*.json
├── templates/             119 个模板 JSON
├── deploy/                build / install / systemd / Docker / 打包
├── docs/                  API 与协议文档
└── dist/                  编译产物（不入库）
```

仓库**不包含**原厂反编译代码、原厂页面素材、旧 Python 原型和一次性分析脚本。

## 安全说明

- 默认只监听 `127.0.0.1`。要开局域网，必须同时设置 `T50_AUTH`，并限制来源网段。
- API 密钥只从 `X-API-Key` 请求头读取，不接受 URL 查询参数。
- udev 规则使用 `0660` + `plugdev` 组，不再给所有用户 `0666` 权限。
- 服务限制：JSON 请求体 4 MB、图片 64 MB / 4000 万像素、标签长度 1 m、单次份数 99。
- 服务没有内置限流和用户体系。公网部署请放在 Cloudflare Tunnel、Tailscale 或
  带 TLS 和访问控制的反向代理后面。
- 打印接口会真实驱动设备，不要把密钥交给不受信任的客户端。

## 已知限制

- 只在 T50Pro 上验证（`VID_1820:PID_2073`，devtype 5002）。
- 打印方向验证只覆盖 50×30 耗材。其他耗材的方向由模板里的 `paper_direction`
  控制；实际打出来方向不对时，把模板里的 0/1 对调，不用改代码。
- T50Pro 打印头 384 点（48 mm）。头轴超过 48 mm 的耗材会按原厂行为裁到 48 mm。
- 只做单色位图打印，未实现双色（红黑）、切刀、RFID、固件升级。
- 渲染依赖系统中文字体；精简容器需要装 `fonts-wqy-zenhei`，或用
  `T50_FONT=/path/to/font.ttf` 指定。
- Windows 依赖系统自带 HID 驱动，不需要额外安装。

## 许可证

MIT，见 [`LICENSE`](LICENSE)。

“硕方”和 “T50Pro” 是各自权利人的商标。本项目只做设备互操作，不包含厂商固件、
驱动或反编译源码。
