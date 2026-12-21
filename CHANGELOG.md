# 更新日志

## v2.0.1 — 2026-12-21

- Linux 客户端安装包确保开始菜单显示图标：`.desktop` 用绝对图标路径，安装 16–512 px PNG、SVG 与 `/usr/share/pixmaps/supvan.png` 兜底，并在安装、升级和卸载后刷新图标与菜单缓存。CI 安装验证会检查菜单项和各尺寸图标。
- 服务端版本常量同步为 2.0.1，安装包验证核对 `supvan-server version`。

## 未发布

- 服务端产物改名为 `supvan-server`，Linux 客户端内置的 USB 助手改名为 `supvan-hid`。系统服务、运行方法和 API 不变。
- 根目录 `./package.sh` 统一产出客户端与服务端各自的 DEB、RPM 和 Arch `.pkg.tar.zst`。服务端兼容 `t50` 服务名和旧配置；客户端自带 Qt 插件与 USB 助手，不需要另装。
- 图片打印可指定间隙纸和连续纸。连续纸支持在相邻标签间补白并处理跨批次间隔。旧请求沿用原走纸逻辑。

## v2.0.0 — 2026-12-15

首次把 Linux 客户端和打印服务合并到同一个公开仓库。

### 客户端（`client/`）

- Qt 6 Widgets 标签编辑器：新建标签、介质目录、标尺画布、对象面板。
- 文本、条码、图片、线条、矩形、表格、符号、装饰框。
- 双击画布直接输入、文本框随内容伸缩、多选/对齐/层序/撤销重做。
- Excel/CSV 数据绑定与逐行连续打印。
- `.sef` 打开与保存；PDF、ZPL、TSPL 导出。
- 系统打印、TCP raw、CUPS raw，以及 `t50png` HID 直打。
- 50×30 白标和 02F 旗形标真机验证。

### 服务端（`server/`）

- Go 单文件实现 HID 直驱、模板渲染、CLI 和 HTTP API。
- 支持模板、自由文字、画布对象和图片光栅打印。
- 119 个内置模板；干跑模式可脱离打印机联调。
- 默认只监听 `127.0.0.1`；API 密钥只接受 `X-API-Key`。
- 打印接口在任务结束后返回明确的 `ok/status/printed/copies/label/blocks/message`；
  失败响应同样带 `ok:false/status:failed/printed:false/error`，供 App 提示成功或失败。
- 限制请求体、图片尺寸、标签长度和单次份数。
- 安装脚本生成随机密钥，使用 `0660` + `plugdev` 的 udev 规则。
- 补充 systemd、Docker、Cloudflare Tunnel 示例和协议文档。

### 公开仓库整理

- 不包含原厂二进制、反编译工程、旧 Python 原型和一次性分析脚本。
- 不附带原版 `symbols.json` / `frames.json` 美术素材；客户端可用 `--symbols` /
  `--frames` 指向自己合法持有的文件。
- 移除本机路径、内网地址、真实域名和密钥。
