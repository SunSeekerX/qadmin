package observability

import (
	"encoding/json"
	"errors"
	"fmt"
	"github.com/gin-gonic/gin"
	"math"
	"regexp"
	"server_go/pkg/logger"
	"server_go/pkg/response"
	"strconv"
	"strings"
	"time"
)

const isoMillis = "2006-01-02T15:04:05.000Z"

var monitorLog = logger.Named("APILog")
var uuidRe = regexp.MustCompile(`(?i)^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$`)

func isoNow() string             { return time.Now().UTC().Format(isoMillis) }
func isoTime(t time.Time) string { return t.UTC().Format(isoMillis) }

type queryError struct{ message string }

func (e *queryError) Error() string   { return e.message }
func badRequest(message string) error { return &queryError{message} }
func respondErr(c *gin.Context, err error) {
	var q *queryError
	if errors.As(err, &q) {
		response.FailStatus(c, 400, 400, err.Error())
		return
	}
	monitorLog.Errorf("日志请求失败: %+v", err)
	response.FailStatus(c, 503, 503, "日志存储暂时不可用")
}
func bindError(c *gin.Context, err error) {
	monitorLog.Warnf("日志请求解析失败: %+v", err)
	response.FailStatus(c, 400, 400, "参数格式错误")
}
func toInt64(value any) int64 {
	return int64(toFloat(value))
}

func toFloat(value any) float64 {
	switch v := value.(type) {
	case nil:
		return 0
	case json.Number:
		if i, err := v.Int64(); err == nil {
			return float64(i)
		}
		f, _ := v.Float64()
		return f
	case string:
		f, err := strconv.ParseFloat(strings.TrimSpace(v), 64)
		if err != nil || math.IsNaN(f) {
			return 0
		}
		return f
	case float64:
		return v
	case uint64:
		return float64(v)
	case uint32:
		return float64(v)
	case uint16:
		return float64(v)
	case uint8:
		return float64(v)
	case int32:
		return float64(v)
	case int16:
		return float64(v)
	case int8:
		return float64(v)
	case int:
		return float64(v)
	case int64:
		return float64(v)
	case bool:
		if v {
			return 1
		}
	}
	return 0
}

func toText(value any) string {
	switch v := value.(type) {
	case nil:
		return ""
	case string:
		return v
	case json.Number:
		return v.String()
	}
	return fmt.Sprint(value)
}

func queryInt(c *gin.Context, key string, def, minValue, maxValue int64) (int64, bool) {
	raw, exists := c.GetQuery(key)
	if !exists || raw == "" {
		return def, true
	}
	value, err := strconv.ParseFloat(raw, 64)
	if err != nil || value != math.Trunc(value) || value < float64(minValue) || value > float64(maxValue) {
		return 0, false
	}
	return int64(value), true
}
