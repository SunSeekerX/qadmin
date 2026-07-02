package logger

import (
	"context"
	"fmt"
	"strings"
	"sync"
	"time"

	gormlogger "gorm.io/gorm/logger"
)

// ========== SlowQuery 数据结构 ==========

type SlowQuery struct {
	SQL        string        `json:"sql"`
	Params     []interface{} `json:"params"`
	DurationMs int64         `json:"durationMs"`
	Timestamp  int64         `json:"timestamp"`
	IsError    bool          `json:"isError"`
	Error      string        `json:"error,omitempty"`
}

// ========== 环形缓冲区 ==========

type SlowQueryCollector struct {
	mu       sync.Mutex
	buffer   []SlowQuery
	pointer  int
	capacity int
}

func newSlowQueryCollector(capacity int) *SlowQueryCollector {
	return &SlowQueryCollector{capacity: capacity, buffer: make([]SlowQuery, 0, capacity)}
}

func (c *SlowQueryCollector) Add(entry SlowQuery) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.buffer) < c.capacity {
		c.buffer = append(c.buffer, entry)
	} else {
		c.buffer[c.pointer] = entry
	}
	c.pointer = (c.pointer + 1) % c.capacity
}

func (c *SlowQueryCollector) GetAll() []SlowQuery {
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.buffer) == 0 {
		return nil
	}
	result := make([]SlowQuery, len(c.buffer))
	if len(c.buffer) < c.capacity {
		copy(result, c.buffer)
	} else {
		n := copy(result, c.buffer[c.pointer:])
		copy(result[n:], c.buffer[:c.pointer])
	}
	// 逆序（最新在前）
	for i, j := 0, len(result)-1; i < j; i, j = i+1, j-1 {
		result[i], result[j] = result[j], result[i]
	}
	return result
}

func (c *SlowQueryCollector) Clear() {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.buffer = c.buffer[:0]
	c.pointer = 0
}

func (c *SlowQueryCollector) Size() int {
	c.mu.Lock()
	defer c.mu.Unlock()
	return len(c.buffer)
}

// 全局单例
var SlowQueries = newSlowQueryCollector(200)

// ========== GORM Logger ==========

type SlowQueryLogger struct {
	threshold      time.Duration
	enableQueryLog bool
	log            func(string, ...interface{})
	warnLog        func(string, ...interface{})
	errLog         func(string, ...interface{})
}

func NewSlowQueryLogger(threshold time.Duration, enableQueryLog bool) *SlowQueryLogger {
	named := Named("TypeORM")
	return &SlowQueryLogger{
		threshold:      threshold,
		enableQueryLog: enableQueryLog,
		log:            named.Infof,
		warnLog:        named.Warnf,
		errLog:         named.Errorf,
	}
}

func (l *SlowQueryLogger) LogMode(gormlogger.LogLevel) gormlogger.Interface { return l }

func (l *SlowQueryLogger) Info(_ context.Context, msg string, args ...interface{}) {
	l.log(msg, args...)
}

func (l *SlowQueryLogger) Warn(_ context.Context, msg string, args ...interface{}) {
	l.warnLog(msg, args...)
}

func (l *SlowQueryLogger) Error(_ context.Context, msg string, args ...interface{}) {
	l.errLog(msg, args...)
}

func (l *SlowQueryLogger) Trace(_ context.Context, begin time.Time, fc func() (sql string, rowsAffected int64), err error) {
	elapsed := time.Since(begin)
	elapsedMs := elapsed.Milliseconds()
	sql, _ := fc()

	if err != nil {
		// record not found 不算错误，是正常的查询结果
		if err.Error() == "record not found" {
			return
		}
		errMsg := err.Error()
		// GORM Find 把每行的 Scan error 拼在一起，只保留第一条 + 重复计数
		if idx := strings.Index(errMsg, "; sql: Scan error"); idx > 0 {
			repeatCount := strings.Count(errMsg, "sql: Scan error")
			errMsg = errMsg[:idx]
			if repeatCount > 1 {
				errMsg += fmt.Sprintf(" (repeated %d times)", repeatCount)
			}
		}
		l.errLog("Query error: %s\n%s", errMsg, truncateSQL(sql, 500))
		SlowQueries.Add(SlowQuery{
			SQL:        sql,
			Params:     []interface{}{},
			DurationMs: elapsedMs,
			Timestamp:  time.Now().UnixMilli(),
			IsError:    true,
			Error:      errMsg,
		})
		return
	}

	if elapsed >= l.threshold {
		l.warnLog("Slow query (%dms): %s", elapsedMs, truncateSQL(sql, 200))
		SlowQueries.Add(SlowQuery{
			SQL:        sql,
			Params:     []interface{}{},
			DurationMs: elapsedMs,
			Timestamp:  time.Now().UnixMilli(),
			IsError:    false,
		})
		return
	}

	if l.enableQueryLog {
		l.log("Query: %s", truncateSQL(sql, 500))
	}
}

func truncateSQL(sql string, maxLen int) string {
	if len(sql) <= maxLen {
		return sql
	}
	return fmt.Sprintf("%s...", sql[:maxLen])
}
