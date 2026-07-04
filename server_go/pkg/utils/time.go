package utils

import (
	"strings"
	"time"

	"server_go/pkg/logger"
)

const (
	TimeFormatDate     = "2006-01-02"
	TimeFormatDateTime = "2006-01-02 15:04:05"
	TimeFormatHour     = "2006-01-02 15"
	TimeFormatMinute   = "2006-01-02 15:04"
	TimeFormatMonth    = "2006-01"
)

// BizLoc 业务时区（默认 Asia/Shanghai），通过 InitBizTimezone 从 config 初始化
var BizLoc = time.FixedZone("CST", 8*3600)

// InitBizTimezone 根据 IANA 时区名初始化业务时区（main 在 config.Load 后调用）
func InitBizTimezone(tzName string) {
	if tzName == "" {
		return
	}
	loc, err := time.LoadLocation(tzName)
	if err != nil {
		logger.Bootstrapf("utils", "ERROR", "无法加载时区 %s: %v，回退 UTC+8", tzName, err)
		return
	}
	BizLoc = loc
}

// UTC 时间转业务时区字符串
func FormatBizTime(t time.Time) string {
	return t.In(BizLoc).Format(TimeFormatDateTime)
}

// 业务时区字符串转 UTC time.Time
func ParseBizTime(s string) (time.Time, error) {
	t, err := time.ParseInLocation(TimeFormatDateTime, s, BizLoc)
	if err != nil {
		return time.Time{}, err
	}
	return t.UTC(), nil
}

// 兼容多格式的时间字符串解析：RFC3339 自带时区直接转 UTC，无时区字符串按业务时区解析转 UTC，解析失败返回 nil
func ParseTimeString(s string) *time.Time {
	if t, err := time.Parse(time.RFC3339, s); err == nil {
		utc := t.UTC()
		return &utc
	}
	for _, layout := range []string{TimeFormatDateTime, TimeFormatDate} {
		if t, err := time.ParseInLocation(layout, s, BizLoc); err == nil {
			utc := t.UTC()
			return &utc
		}
	}
	return nil
}

// 当前 UTC 时间
func NowUTC() time.Time {
	return time.Now().UTC()
}

// BizBeginToUtc 业务时区时间串 → UTC 起点(纯日期→当天 00:00、datetime→原样)；解析失败 ok=false（站点不写该条件）。对齐 NestJS bizDateRangeWhere
func BizBeginToUtc(s string) (time.Time, bool) {
	t := ParseTimeString(s)
	if t == nil {
		return time.Time{}, false
	}
	return *t, true
}

// BizEndExclusiveToUtc 业务时区时间串 → UTC 开区间上界：纯日期(len<=10)→次业务日 00:00、datetime→+1秒，配站点 `< 上界` 得右闭；DST 安全(次日按 BizLoc 算)。解析失败 ok=false
func BizEndExclusiveToUtc(s string) (time.Time, bool) {
	t := ParseTimeString(s)
	if t == nil {
		return time.Time{}, false
	}
	if len(strings.TrimSpace(s)) <= 10 {
		return t.In(BizLoc).AddDate(0, 0, 1).UTC(), true
	}
	return t.Add(time.Second), true
}
