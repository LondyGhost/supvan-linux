// Package config 管理全局配置（打印服务与 GUI 共用）。
//
// 存放位置：
//
//	Linux   ~/.config/t50/config.json
//	Windows %APPDATA%\t50\config.json
package config

import (
	"encoding/json"
	"os"
	"path/filepath"
)

// Config 全局配置
type Config struct {
	Port      int    `json:"port"`      // 打印服务端口，默认 8848
	Auth      string `json:"auth"`      // API 密钥，空 = 不鉴权
	Autostart bool   `json:"autostart"` // 开机自动启动打印服务
	Device    string `json:"device"`    // HID 设备路径，空 = 自动查找

	// 打印参数（GUI「设置 → 打印参数」可改，打印时生效）
	Deepness int `json:"deepness"` // 浓度 1-8，默认 4
	Speed    int `json:"speed"`    // 速度 20-60，默认 60
	Copies   int `json:"copies"`   // 份数 1-99，默认 1
}

// 打印参数默认值与范围
const (
	DefDeepness = 4
	DefSpeed    = 60
	DefCopies   = 1
)

// ClampPrint 把打印参数收敛到合法范围，非法值回落到默认
func (c *Config) ClampPrint() {
	if c.Deepness < 1 || c.Deepness > 8 {
		c.Deepness = DefDeepness
	}
	if c.Speed < 20 || c.Speed > 60 {
		c.Speed = DefSpeed
	}
	if c.Copies < 1 || c.Copies > 99 {
		c.Copies = DefCopies
	}
}

// Dir 配置目录
func Dir() string {
	base, err := os.UserConfigDir()
	if err != nil {
		wd, _ := os.Getwd()
		return filepath.Join(wd, ".t50")
	}
	return filepath.Join(base, "t50")
}

// Path 配置文件路径
func Path() string { return filepath.Join(Dir(), "config.json") }

// Load 读取配置，文件不存在或字段缺失时用默认值
func Load() *Config {
	c := &Config{Port: 8848, Deepness: DefDeepness, Speed: DefSpeed, Copies: DefCopies}
	b, err := os.ReadFile(Path())
	if err != nil {
		return c
	}
	var saved Config
	if json.Unmarshal(b, &saved) == nil {
		if saved.Port > 0 {
			c.Port = saved.Port
		}
		c.Auth = saved.Auth
		c.Autostart = saved.Autostart
		c.Device = saved.Device
		c.Deepness = saved.Deepness
		c.Speed = saved.Speed
		c.Copies = saved.Copies
	}
	c.ClampPrint()
	return c
}

// Save 写入配置
func Save(c *Config) error {
	if err := os.MkdirAll(Dir(), 0755); err != nil {
		return err
	}
	b, err := json.MarshalIndent(c, "", "  ")
	if err != nil {
		return err
	}
	return os.WriteFile(Path(), b, 0644)
}
