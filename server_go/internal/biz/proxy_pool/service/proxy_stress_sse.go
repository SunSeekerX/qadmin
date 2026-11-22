package proxyservice

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"net/http"
	"sync"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"
)

// StressTask 压测任务
type StressTask struct {
	ID        string
	TenantID  int
	Ticket    string
	Request   StressTestRequest
	CreatedAt time.Time

	mu     sync.RWMutex
	status string // pending / running / done / stopped / error
	result *StressTestResult
	err    string

	cancel  context.CancelFunc
	subs    []chan ProgressSnapshot
	subsMu  sync.Mutex
	doneCh  chan struct{}
}

func (t *StressTask) GetStatus() string {
	t.mu.RLock()
	defer t.mu.RUnlock()
	return t.status
}

func (t *StressTask) GetResult() *StressTestResult {
	t.mu.RLock()
	defer t.mu.RUnlock()
	return t.result
}

func (t *StressTask) GetError() string {
	t.mu.RLock()
	defer t.mu.RUnlock()
	return t.err
}

func (t *StressTask) setDone(result *StressTestResult) {
	t.mu.Lock()
	t.status = "done"
	t.result = result
	t.mu.Unlock()
}

func (t *StressTask) setStopped(result *StressTestResult) {
	t.mu.Lock()
	t.status = "stopped"
	t.result = result
	t.mu.Unlock()
}

func (t *StressTask) setError(errMsg string) {
	t.mu.Lock()
	t.status = "error"
	t.err = errMsg
	t.mu.Unlock()
}

// StressTaskManager 压测任务管理器
type StressTaskManager struct {
	mu      sync.RWMutex
	tasks   map[string]*StressTask
	service *ProxyStressService
}

func NewStressTaskManager(svc *ProxyStressService) *StressTaskManager {
	mgr := &StressTaskManager{
		tasks:   make(map[string]*StressTask),
		service: svc,
	}
	// 定期清理过期任务（保留 10 分钟）
	go mgr.cleanupLoop()
	return mgr
}

const maxConcurrentTasks = 5

// StartTask 启动压测任务，返回 taskId 和 ticket（对齐 NestJS: 活跃任务数限制）
func (m *StressTaskManager) StartTask(requestCtx context.Context, tenantID int, req StressTestRequest) (string, string, error) {
	if err := m.service.checkProxyOwnership(requestCtx, tenantID, req.ProxyID); err != nil { return "", "", err }
	m.mu.Lock()
	activeCount := 0
	for _, t := range m.tasks {
		if t.GetStatus() == "running" {
			activeCount++
		}
	}
	if activeCount >= maxConcurrentTasks {
		m.mu.Unlock()
		return "", "", fmt.Errorf("最多同时运行 %d 个压测任务", maxConcurrentTasks)
	}

	taskID := generateTaskID()
	ticket := generateTaskID()
	ctx, cancel := context.WithCancel(context.Background())

	task := &StressTask{
		ID:        taskID,
		TenantID:  tenantID,
		Ticket:    ticket,
		Request:   req,
		status:    "running",
		CreatedAt: time.Now(),
		cancel:    cancel,
		doneCh:    make(chan struct{}),
	}

	m.tasks[taskID] = task
	m.mu.Unlock()

	go func() {
		defer close(task.doneCh)

		onProgress := func(snap ProgressSnapshot) {
			task.subsMu.Lock()
			for _, ch := range task.subs {
				select {
				case ch <- snap:
				default:
				}
			}
			task.subsMu.Unlock()
		}

		result, err := m.service.RunStressTest(ctx, tenantID, req, onProgress)

		var doneSnap ProgressSnapshot
		if err != nil {
			task.setError(err.Error())
			doneSnap = ProgressSnapshot{Type: "error", Data: map[string]string{"error": err.Error()}}
		} else if ctx.Err() != nil {
			task.setStopped(result)
			doneSnap = ProgressSnapshot{Type: "stopped", Data: result}
		} else {
			task.setDone(result)
			doneSnap = ProgressSnapshot{Type: "done", Data: result}
		}

		task.subsMu.Lock()
		for _, ch := range task.subs {
			select {
			case ch <- doneSnap:
			default:
			}
		}
		task.subsMu.Unlock()
	}()

	return taskID, ticket, nil
}

// StopTask 停止压测任务
func (m *StressTaskManager) StopTask(tenantID int, taskID string) error {
	m.mu.RLock()
	task, ok := m.tasks[taskID]
	m.mu.RUnlock()
	if !ok || task.TenantID != tenantID {
		return gorm.ErrRecordNotFound
	}
	if task.GetStatus() != "running" {
		return fmt.Errorf("任务 %s 状态为 %s，无法停止", taskID, task.GetStatus())
	}
	task.cancel()
	return nil
}

// GetTask 获取任务状态
func (m *StressTaskManager) GetTask(taskID string) *StressTask {
	m.mu.RLock()
	defer m.mu.RUnlock()
	return m.tasks[taskID]
}

// ListRunningTasks 返回当前运行中的任务列表
func (m *StressTaskManager) ListRunningTasks(tenantID int) []map[string]interface{} {
	m.mu.RLock()
	defer m.mu.RUnlock()
	result := make([]map[string]interface{}, 0)
	for _, t := range m.tasks {
		if t.TenantID == tenantID && t.GetStatus() == "running" {
			result = append(result, map[string]interface{}{
				"taskId":    t.ID,
				"status":    t.GetStatus(),
				"createdAt": t.CreatedAt.UnixMilli(),
				"proxyId":   t.Request.ProxyID,
				"mode":      t.Request.Mode,
			})
		}
	}
	return result
}

// Subscribe 订阅任务进度（返回 channel 和取消函数）
func (m *StressTaskManager) Subscribe(taskID string) (chan ProgressSnapshot, func(), error) {
	m.mu.RLock()
	task, ok := m.tasks[taskID]
	m.mu.RUnlock()
	if !ok {
		return nil, nil, fmt.Errorf("任务 %s 不存在", taskID)
	}

	ch := make(chan ProgressSnapshot, 32)
	task.subsMu.Lock()
	task.subs = append(task.subs, ch)
	task.subsMu.Unlock()

	unsub := func() {
		task.subsMu.Lock()
		for i, sub := range task.subs {
			if sub == ch {
				task.subs = append(task.subs[:i], task.subs[i+1:]...)
				break
			}
		}
		task.subsMu.Unlock()
		close(ch)
	}

	return ch, unsub, nil
}

// StreamSSE 处理 SSE 流式推送（Gin handler 调用）
func (m *StressTaskManager) StreamSSE(c *gin.Context, taskID string) {
	ticket := c.Query("ticket")
	task := m.GetTask(taskID)
	if task == nil {
		c.JSON(http.StatusNotFound, gin.H{"error": "任务不存在"})
		return
	}
	if ticket == "" || ticket != task.Ticket {
		c.JSON(http.StatusForbidden, gin.H{"error": "ticket 无效"})
		return
	}

	ch, unsub, err := m.Subscribe(taskID)
	if err != nil {
		c.JSON(http.StatusNotFound, gin.H{"error": err.Error()})
		return
	}
	defer unsub()

	c.Header("Content-Type", "text/event-stream")
	c.Header("Cache-Control", "no-cache")
	c.Header("Connection", "keep-alive")
	c.Header("X-Accel-Buffering", "no")

	flusher, ok := c.Writer.(http.Flusher)
	if !ok {
		c.JSON(http.StatusInternalServerError, gin.H{"error": "streaming not supported"})
		return
	}

	// 发送连接确认
	status := task.GetStatus()
	writeSSE(c.Writer, flusher, ProgressSnapshot{Type: "connected", Data: map[string]string{"taskId": taskID, "status": status}})

	// 如果任务已完成，直接发送结果
	if status == "done" || status == "error" || status == "stopped" {
		if r := task.GetResult(); r != nil {
			snapType := status
			if snapType == "done" || snapType == "stopped" {
				snapType = status
			}
			writeSSE(c.Writer, flusher, ProgressSnapshot{Type: snapType, Data: r})
		} else if e := task.GetError(); e != "" {
			writeSSE(c.Writer, flusher, ProgressSnapshot{Type: "error", Data: map[string]string{"error": e}})
		}
		return
	}

	// 流式推送
	clientGone := c.Request.Context().Done()
	for {
		select {
		case <-clientGone:
			return
		case snap, ok := <-ch:
			if !ok {
				return
			}
			writeSSE(c.Writer, flusher, snap)
			if snap.Type == "done" || snap.Type == "error" || snap.Type == "stopped" {
				return
			}
		}
	}
}

func writeSSE(w http.ResponseWriter, flusher http.Flusher, snap ProgressSnapshot) {
	data, err := json.Marshal(snap)
	if err != nil {
		return
	}
	fmt.Fprintf(w, "data: %s\n\n", data)
	flusher.Flush()
}

func (m *StressTaskManager) cleanupLoop() {
	ticker := time.NewTicker(5 * time.Minute)
	defer ticker.Stop()
	for range ticker.C {
		m.mu.Lock()
		now := time.Now()
		for id, task := range m.tasks {
			if task.GetStatus() != "running" && now.Sub(task.CreatedAt) > 10*time.Minute {
				delete(m.tasks, id)
			}
		}
		m.mu.Unlock()
	}
}

func generateTaskID() string {
	b := make([]byte, 16)
	if _, err := rand.Read(b); err != nil {
		panic("crypto/rand unavailable: " + err.Error())
	}
	return hex.EncodeToString(b)
}
