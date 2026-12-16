# T50 打印服务 —— HTTP API

服务端是一个 `t50 serve` 进程，跑在接打印机的电脑上。手机 App、脚本或其他程序
通过 HTTP 调它。

```
[客户端] --HTTPS--> [Cloudflare 边缘] --> [cloudflared] --> [本机:8848] --HID--> [T50Pro]
```

## 部署形态

| 场景 | 方案 | 说明 |
|---|---|---|
| 同一 WiFi | 直接连内网 IP | 服务端 `--host 0.0.0.0`，客户端填 `http://192.168.x.x:8848` |
| 跨公网、有域名 | Cloudflare Tunnel | TLS 在边缘终止，服务只监听 `127.0.0.1` |
| 跨网段、无公网 | Tailscale / ZeroTier | 用虚拟 IP 访问 |
| 有公网服务器 | frp / nginx 反代 | 必须配 TLS，并且一定开启 API 密钥 |

无论哪种方式，只要不是本机回环访问，都必须设置 `T50_AUTH`。

### Cloudflare Tunnel

```yaml
# /etc/cloudflared/config.yml，加在最后的 http_status:404 之前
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

服务端推荐用用户级 systemd（`~/.config/systemd/user/t50.service` +
`loginctl enable-linger <user>`），密钥和端口放 `~/.config/t50/env`（权限 `600`）：

```ini
T50_AUTH=<随机 32 字符以上>
T50_ADDR=127.0.0.1
T50_PORT=8848
T50_DATA=/home/<user>/t50-svc
```

> 只监听 `127.0.0.1` 时，公网只能通过隧道访问，不会被扫端口。

### 本机验证 / 打印机没接

```bash
T50_DRYRUN=1 T50_AUTH=<密钥> t50 serve --port 8848
# 或
t50 serve --device dryrun --auth <密钥>
```

模拟模式不碰设备，渲染 → 分块 → LZMA 全部照跑，`/api/print` 返回
`{"ok":true,"dry_run":true,"blocks":3,...}`，`/api/status` 返回
`{"online":false,"dry_run":true,...}`。

### 本地 HTTPS（不走隧道）

```bash
t50 certgen --out ./tls --host print.example.com --days 365
t50 serve --host 0.0.0.0 --port 8443 \
    --tls-cert ./tls/cert.pem --tls-key ./tls/key.pem \
    --auth <密钥>
```

证书是 ECDSA P-256 自签，手机需要手动信任。正式使用更推荐 Cloudflare Tunnel
或受信任的证书。

## 鉴权

请求头：

```
X-API-Key: <密钥>
```

- `/` 和 `/api/health` 不需要密钥。
- 其余接口缺少或填错密钥时返回 `401 {"error":"需要 API 密钥"}`。
- 不接受 URL 查询参数传密钥，避免密钥进入访问日志和浏览器历史。
- 服务端未设置 `T50_AUTH` 时完全不校验；只应在回环地址上这样跑。

## 接口一览

Base URL：`http://<服务器>:8848` 或 `https://print.example.com`。

### 元信息

| 方法 | 路径 | 返回 |
|---|---|---|
| GET | `/api/health` | `{"ok":true,"service":"t50","version":2}` |
| GET | `/` | 自述页：设备、在线状态、鉴权开关、接口列表 |
| GET | `/api/status` | 打印机状态 |
| GET | `/api/groups` | 分类列表 `[{"name":"02F线缆标签","count":2}, ...]` |
| GET | `/api/templates` | 全部模板（含字段定义） |
| GET | `/api/templates/<id>` | 单个模板 |
| GET | `/api/thumb?id=<id>` | 模板缩略图 PNG |
| GET | `/api/history?limit=20` | 最近打印记录，最多 500 条 |

### `/api/status` 返回

```json
{
  "online": true,
  "raw": "0010000000000000",
  "printingStation": false,
  "deviceBusy": false,
  "labelNoMore": false,
  "labelNotInstalled": false,
  "headTempHigh": false,
  "loamCakeOpen": false,
  "secondDeviceBusy": false
}
```

模拟模式：`{"online": false, "dry_run": true, "error": "模拟模式：打印机未接入"}`。

在线时还会带一个可直接提示的状态摘要：

- `state`：`ready` / `label_not_installed` / `label_empty` / `cover_open` / `head_hot` / `label_error`
- `message`：中文说明，例如「未装耗材或标签纸」「耗材已用完」「打印机就绪」

打印前服务端会先查一次状态；未装耗材或标签纸时会直接返回 500 和
`error: "耗材用完或未安装"`，不会进入耗材复位和出纸流程。
打印机未连接或状态无应答时 `online=false`，并带 `error`。

### `/api/templates` 返回（节选）

```json
[{
  "id": "t51021",
  "name": "25×38mm+40mm",
  "group": "02F线缆标签",
  "model": "T51021",
  "width_mm": 38,
  "height_mm": 25,
  "fields": [
    {"key": "code", "label": "编号", "default": "A-01-002"},
    {"key": "desc", "label": "说明", "default": "机房A区"}
  ],
  "shape": "double",
  "tail_mm": 40,
  "fold": true,
  "segments": 2
}]
```

### 模板 / 文字预览与打印

```
POST /api/preview           # body 同 /api/print，返回 PNG
POST /api/print             # 打印
POST /api/print_text        # 同 /api/print，同一个处理函数
X-API-Key: <密钥>
Content-Type: application/json
```

按模板：

```json
{
  "template": "t51021",
  "values": {"code": "A-01-002", "desc": "机房A区"},
  "copies": 2,
  "deepness": 4,
  "speed": 60
}
```

不套模板，直接打文字（不传 `template` 即走自由文本分支）：

```json
{
  "text": "网络故障，正在检修",
  "width": 50,
  "height": 30,
  "size": 14,
  "align": "center",
  "bold": true,
  "border": false,
  "copies": 1
}
```

打印成功（所有份数的协议块已发完，并完成结束等待和空闲/故障回读）：

```json
{
  "ok": true,
  "status": "completed",
  "printed": true,
  "dry_run": false,
  "copies": 2,
  "label": "304x200",
  "blocks": 3,
  "message": "打印成功，共 2 张"
}
```

模拟模式返回 `"status": "dry_run", "printed": false, "dry_run": true, "message": "模拟模式：数据已生成，未实际打印"`。

失败时返回对应的 HTTP 4xx/5xx，并带：

```json
{
  "ok": false,
  "status": "failed",
  "printed": false,
  "error": "未找到硕方打印机"
}
```

`printed: true` 表示服务端已完成发送和状态回读，不等于纸张传感器级出纸证明。
客户端在等待响应时如遇到超时或断网，应提示「未收到服务端反馈，请先核对是否已出纸再重试」，不要直接当作失败重打。

### 画布对象预览与打印

App 编辑器把画布对象提交给服务端渲染：

```
POST /api/preview_design    # 返回 PNG
POST /api/print_design      # 打印
```

```json
{
  "template": "blank_50x30",
  "media": "T50Pro",
  "copies": 1,
  "objects": [
    {
      "text": "A-01-002",
      "x": 4, "y": 6, "w": 42, "h": 8,
      "size": 14, "bold": true,
      "align": "center",
      "italic": false, "underline": false,
      "letter": 0, "line": 0,
      "script": "", "font": "", "color": ""
    }
  ]
}
```

坐标单位 mm；`script`、`font`、`color` 可留空走默认值。
`/api/print_design` 成功返回与 `/api/print` 相同的完成字段：`ok/status/printed/dry_run/copies/label/blocks/message`。

### 图片光栅打印

图片字节直接作为请求体（`image/png`、`image/jpeg`、`image/gif` 均可），
尺寸与铺放方式走查询参数：

```
POST /api/print_image?width=50&height=30&fit=contain&copies=1
Content-Type: image/png
<图片原始字节>

POST /api/preview_image?width=50&height=30&fit=contain
Content-Type: image/png
<图片原始字节>          → 返回 PNG 预览
```

- `fit`：`contain`（完整显示，留白）/ `cover`（裁切铺满）/ `stretch`（拉伸变形）。
- 宽度按 203 dpi（8 点/mm）换算，超过 48 mm 会被截到 384 点（打印头宽度）。
- 高度最大 1000 mm；图片最大 64 MB、4000 万像素。
- `copies` 最大 99；超过 10 张时客户端应分批提交，避免单次请求拖太久。
- `deepness` 1–8，`speed` 20–60，可选。
- 当 `/api/status` 返回 `image_media:true` 时，`print_image` 可传 `paper=gap`（间隙纸，设备定位）或 `paper=continuous`（连续纸）。不传耗材参数沿用原有走纸逻辑。黑标定位尚未验证，`paper=blackmark` 返回 400。
- 连续纸可传 `gap=0..100`（整数毫米，默认 0），在相邻标签间按 8 点/mm 增加空白栅格。它不修改设备的传感器或 RFID 参数。仅有一张或任务末张不补白。
- 连续纸分批时，只在后面还有标签的请求中传 `more=1`，例如 12 张可分为 `copies=10&paper=continuous&gap=8&more=1` 和 `copies=2&paper=continuous&gap=8`。共 11 个间隔。`blocks` 为本批第一张的块数，`label` 不含额外间隔。

成功：`{"ok":true,"status":"completed","printed":true,"dry_run":false,"copies":1,"label":"384x240","blocks":3,"message":"打印成功"}`。
失败返回 `{"ok":false,"status":"failed","printed":false,"error":"..."}`。

### `/api/history`

```json
[{
  "time": "2026-12-15 10:00:00",
  "template": "t51021",
  "values": {"code": "A-01-002"},
  "copies": 2,
  "label": "304x200",
  "ok": true
}]
```

失败记录带 `"ok": false, "error": "..."`。`limit` 默认 50，最大返回 500 条。

## 错误格式

所有 JSON 错误：

```json
{"error": "说明"}
```

常见状态码：

| 码 | 含义 |
|---|---|
| 400 | 请求 JSON / 图片 / 模板参数不合法 |
| 401 | 缺少或错误的 `X-API-Key` |
| 404 | 模板或路径不存在 |
| 500 | 渲染、协议打包或打印失败 |
| 503 | 找不到打印机或 HID 设备打不开 |

## 客户端注意事项

- 打印是同步接口，返回时数据已发送且设备回到空闲；超时时间建议至少 30 秒。
- 同一服务端同时只处理一个打印任务，其他请求会排队。
- 连打多张时，服务端只在第一张执行 `Rehome`，后续张继续走纸。
- 图片接口不做二值化预览补偿，预览和实际打印使用同一套缩放逻辑。
- 公网请求务必用 HTTPS；明文 HTTP 会暴露 API 密钥和标签内容。
