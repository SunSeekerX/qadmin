package observability

import (
	"context"
	"sync"
	"time"
)

// chLogBuffer 访问/错误日志的有界写缓冲, 对齐 Nest ApiAccessService/ApiErrorService 的 buffer+flush:
// 满额丢最旧一段并按分钟聚合告警; 写失败本批不重放(MergeTree 超时可能已提交)并退避 5s
type chLogBuffer struct {
	name      string
	table     string
	maxRows   int
	dropChunk int
	batchSize int
	interval  time.Duration

	mu            sync.Mutex
	rows          []map[string]any
	closed        bool
	dropped       int64
	overflowLogAt time.Time
	retryAt       time.Time

	flushMu sync.Mutex
	wake    chan struct{}
	stop    chan struct{}
	done    chan struct{}
}

func newCHLogBuffer(name, table string, maxRows, dropChunk, batchSize int, interval time.Duration) *chLogBuffer {
	buffer := &chLogBuffer{name: name, table: table, maxRows: maxRows, dropChunk: dropChunk, batchSize: batchSize, interval: interval,
		wake: make(chan struct{}, 1), stop: make(chan struct{}), done: make(chan struct{})}
	go buffer.run()
	return buffer
}

func (b *chLogBuffer) push(row map[string]any) {
	b.mu.Lock()
	if b.closed {
		b.mu.Unlock()
		return
	}
	if len(b.rows) >= b.maxRows {
		b.rows = append(b.rows[:0], b.rows[b.dropChunk:]...)
		b.dropped += int64(b.dropChunk)
		if time.Since(b.overflowLogAt) >= time.Minute {
			b.overflowLogAt = time.Now()
			monitorLog.Warnf("[%s] 队列已满 max=%d,累计丢弃 %d 条", b.name, b.maxRows, b.dropped)
		}
	}
	b.rows = append(b.rows, row)
	full := len(b.rows) >= b.batchSize
	b.mu.Unlock()
	if full {
		select {
		case b.wake <- struct{}{}:
		default:
		}
	}
}

func (b *chLogBuffer) run() {
	defer close(b.done)
	ticker := time.NewTicker(b.interval)
	defer ticker.Stop()
	for {
		select {
		case <-b.stop:
			return
		case <-ticker.C:
			b.flush(5 * time.Second)
		case <-b.wake:
			b.flush(5 * time.Second)
		}
	}
}

// flush 单飞; 本批成功且积压仍满一批时继续(对齐 Nest finally setImmediate)
func (b *chLogBuffer) flush(timeout time.Duration) {
	if !b.flushMu.TryLock() {
		return
	}
	defer b.flushMu.Unlock()
	for {
		b.mu.Lock()
		if len(b.rows) == 0 || time.Now().Before(b.retryAt) {
			b.mu.Unlock()
			return
		}
		size := min(len(b.rows), b.batchSize)
		batch := append([]map[string]any(nil), b.rows[:size]...)
		b.rows = append(b.rows[:0], b.rows[size:]...)
		b.mu.Unlock()

		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		err := storage.insert(ctx, b.table, batch)
		cancel()
		if err != nil {
			b.mu.Lock()
			b.retryAt = time.Now().Add(5 * time.Second)
			b.mu.Unlock()
			monitorLog.Errorf("[%s] 批量写入失败 rows=%d,本批不重放: %+v", b.name, len(batch), err)
			return
		}
		b.mu.Lock()
		more := !b.closed && len(b.rows) >= b.batchSize
		b.mu.Unlock()
		if !more {
			return
		}
	}
}

// close 停止采集, 5s 预算内写完剩余(对齐 Nest onModuleDestroy)
func (b *chLogBuffer) close() {
	b.mu.Lock()
	b.closed = true
	b.mu.Unlock()
	close(b.stop)
	<-b.done
	deadline := time.Now().Add(5 * time.Second)
	for {
		b.mu.Lock()
		remaining := len(b.rows)
		retryAt := b.retryAt
		b.mu.Unlock()
		if remaining == 0 || time.Now().After(deadline) || time.Now().Before(retryAt) {
			if remaining > 0 {
				monitorLog.Warnf("[%s] 关停预算耗尽,未写入 %d 条", b.name, remaining)
			}
			return
		}
		b.flushMu.Lock()
		b.flushMu.Unlock()
		b.flush(max(time.Millisecond, time.Until(deadline)))
	}
}
