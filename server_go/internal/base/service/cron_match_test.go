package service

import (
	"testing"
	"time"

	"server_go/pkg/utils"
)

func TestNormalizeCron(t *testing.T) {
	cases := map[string]string{
		"0 0 18 * * *":    "0 18 * * *",   // 6 段去秒
		"0 15 */6 * * *":  "15 */6 * * *", // 6 段去秒
		"*/5 * * * *":     "*/5 * * * *",  // 5 段不变
		"0 0 1 * * ? 2026": "0 1 * * *",   // 7 段去秒去年, ? 换 *
	}
	for in, want := range cases {
		if got := NormalizeCron(in); got != want {
			t.Errorf("NormalizeCron(%q)=%q want %q", in, got, want)
		}
	}
}

func sh(y int, mo time.Month, d, h, mi int) time.Time {
	return time.Date(y, mo, d, h, mi, 0, 0, utils.BizLoc)
}

func TestCronMatchesMinute(t *testing.T) {
	type tc struct {
		expr string
		at   time.Time
		want bool
	}
	cases := []tc{
		// 每天 18:00（api 日志清理归一后）
		{"0 18 * * *", sh(2026, 6, 21, 18, 0), true},
		{"0 18 * * *", sh(2026, 6, 21, 18, 1), false},
		{"0 18 * * *", sh(2026, 6, 21, 17, 0), false},
		// 每 6 小时第 15 分（表大小采集）
		{"15 */6 * * *", sh(2026, 6, 21, 0, 15), true},
		{"15 */6 * * *", sh(2026, 6, 21, 6, 15), true},
		{"15 */6 * * *", sh(2026, 6, 21, 12, 15), true},
		{"15 */6 * * *", sh(2026, 6, 21, 18, 15), true},
		{"15 */6 * * *", sh(2026, 6, 21, 1, 15), false},
		{"15 */6 * * *", sh(2026, 6, 21, 6, 16), false},
		// 每小时第 30 分（redis 内存采集）
		{"30 * * * *", sh(2026, 6, 21, 3, 30), true},
		{"30 * * * *", sh(2026, 6, 21, 3, 31), false},
		// 每 5 分钟
		{"*/5 * * * *", sh(2026, 6, 21, 10, 0), true},
		{"*/5 * * * *", sh(2026, 6, 21, 10, 5), true},
		{"*/5 * * * *", sh(2026, 6, 21, 10, 3), false},
		// 工作日 9 点（2026-06-22 周一, 06-21 周日, 06-20 周六）
		{"0 9 * * 1-5", sh(2026, 6, 22, 9, 0), true},
		{"0 9 * * 1-5", sh(2026, 6, 21, 9, 0), false},
		{"0 9 * * 1-5", sh(2026, 6, 20, 9, 0), false},
		// 周日(0 和 7 都应匹配)
		{"0 9 * * 0", sh(2026, 6, 21, 9, 0), true},
		{"0 9 * * 7", sh(2026, 6, 21, 9, 0), true},
		// dom/dow 都受限取并集：每月1号 或 每周一
		{"0 0 1 * 1", sh(2026, 6, 1, 0, 0), true},  // 6-01 是周一也是1号
		{"0 0 1 * 1", sh(2026, 6, 22, 0, 0), true}, // 周一
		{"0 0 1 * 1", sh(2026, 6, 23, 0, 0), false},
		// 列表
		{"0,30 * * * *", sh(2026, 6, 21, 5, 30), true},
		{"0,30 * * * *", sh(2026, 6, 21, 5, 15), false},
		// 显式步长 0/1（从第 0 分钟开始每 1 分钟执行）vs 单个时间点 0（仅整点执行）
		{"0/1 * * * *", sh(2026, 6, 21, 8, 0), true},
		{"0/1 * * * *", sh(2026, 6, 21, 8, 1), true},
		{"0/1 * * * *", sh(2026, 6, 21, 8, 30), true},
		{"0/1 * * * *", sh(2026, 6, 21, 8, 59), true},
		{"0 * * * *", sh(2026, 6, 21, 8, 0), true},
		{"0 * * * *", sh(2026, 6, 21, 8, 1), false},
		{"0 * * * *", sh(2026, 6, 21, 8, 30), false},
		{"0 * * * *", sh(2026, 6, 21, 8, 59), false},
		// 非 0 起点步长 5/1 与 5/15
		{"5/1 * * * *", sh(2026, 6, 21, 8, 4), false},
		{"5/1 * * * *", sh(2026, 6, 21, 8, 5), true},
		{"5/1 * * * *", sh(2026, 6, 21, 8, 59), true},
		{"5/15 * * * *", sh(2026, 6, 21, 8, 5), true},
		{"5/15 * * * *", sh(2026, 6, 21, 8, 20), true},
		{"5/15 * * * *", sh(2026, 6, 21, 8, 21), false},
	}
	for _, c := range cases {
		if got := CronMatchesMinute(c.expr, c.at); got != c.want {
			t.Errorf("CronMatchesMinute(%q, %s)=%v want %v", c.expr, c.at.Format("2006-01-02 15:04 Mon"), got, c.want)
		}
	}
}
