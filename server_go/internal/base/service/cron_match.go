package service

import (
	"strconv"
	"strings"
	"time"

	"server_go/pkg/utils"
)

// NormalizeCron Quartz 6/7 段去秒段取标准 5 段；'?' 换 '*'（对齐 NestJS normalizeCron）
func NormalizeCron(expr string) string {
	parts := strings.Fields(strings.TrimSpace(expr))
	five := parts
	if len(parts) >= 6 {
		five = parts[1:6]
	}
	out := make([]string, len(five))
	for i, p := range five {
		if p == "?" {
			out[i] = "*"
		} else {
			out[i] = p
		}
	}
	return strings.Join(out, " ")
}

// CronMatchesMinute 标准 5 段表达式在给定时刻(按业务时区墙钟)是否到点（分钟粒度）
// 等价 NestJS isDueAt：该分钟是否触发。dom/dow 都受限时取并集（Vixie cron 语义，对齐 cron-parser）
func CronMatchesMinute(expr5 string, t time.Time) bool {
	return cronMatchesMinuteIn(expr5, t, utils.BizLoc)
}

// CronMatchesMinuteUTC 同上但按 UTC 墙钟（NestJS @Cron 不带 timeZone 时即服务器 UTC，如 apiLogCleanup）
func CronMatchesMinuteUTC(expr5 string, t time.Time) bool {
	return cronMatchesMinuteIn(expr5, t, time.UTC)
}

func cronMatchesMinuteIn(expr5 string, t time.Time, loc *time.Location) bool {
	fields := strings.Fields(expr5)
	if len(fields) != 5 {
		return false
	}
	lt := t.In(loc)
	if !matchField(fields[0], lt.Minute(), 0, 59) {
		return false
	}
	if !matchField(fields[1], lt.Hour(), 0, 23) {
		return false
	}
	if !matchField(fields[3], int(lt.Month()), 1, 12) {
		return false
	}
	domField, dowField := fields[2], fields[4]
	domOK := matchField(domField, lt.Day(), 1, 31)
	dowOK := matchDow(dowField, int(lt.Weekday()))
	// dom 与 dow 都受限时取并集；否则取交集（Vixie cron 标准）
	if domField != "*" && dowField != "*" {
		return domOK || dowOK
	}
	return domOK && dowOK
}

// matchField 支持 * / a / a-b / */n / a-b/n / 逗号列表
func matchField(field string, value, min, max int) bool {
	if field == "*" {
		return true
	}
	for _, part := range strings.Split(field, ",") {
		if matchRange(part, value, min, max) {
			return true
		}
	}
	return false
}

func matchRange(part string, value, min, max int) bool {
	step := 1
	hasStep := false
	rangePart := part
	if idx := strings.Index(part, "/"); idx >= 0 {
		s, err := strconv.Atoi(part[idx+1:])
		if err != nil || s <= 0 {
			return false
		}
		step = s
		hasStep = true
		rangePart = part[:idx]
	}
	lo, hi := min, max
	switch {
	case rangePart == "*":
		// */n：全域按步长
	case strings.Contains(rangePart, "-"):
		dash := strings.Index(rangePart, "-")
		a, err1 := strconv.Atoi(rangePart[:dash])
		b, err2 := strconv.Atoi(rangePart[dash+1:])
		if err1 != nil || err2 != nil {
			return false
		}
		lo, hi = a, b
	default:
		v, err := strconv.Atoi(rangePart)
		if err != nil {
			return false
		}
		// 单值无步长：精确匹配；显式带步长(如 0/1、5/15)：从 v 起按步长到 max
		if !hasStep {
			return v == value
		}
		lo = v
	}
	if value < lo || value > hi {
		return false
	}
	return (value-lo)%step == 0
}

// matchDow 周几匹配，7 与 0 都表示周日（time.Weekday 范围 0-6，Sunday=0）
func matchDow(field string, dow int) bool {
	if field == "*" {
		return true
	}
	if matchField(field, dow, 0, 7) {
		return true
	}
	// 周日额外按 7 匹配一次（兼容 cron 的 7=周日写法）
	return dow == 0 && matchField(field, 7, 0, 7)
}
