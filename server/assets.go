// Package t50 把模板文件编译进二进制。
package t50

import "embed"

// Templates 内嵌 templates/*.json（相对模块根目录）
//
//go:embed templates/*.json
var Templates embed.FS
