package service

import (
	"context"
	"encoding/json"
	"fmt"
	"runtime"
	"runtime/debug"
	"sort"
	"time"

	"server_go/internal/base/dto"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
)

// ========== Worker 监控 ==========

// registerWorker 注册当前 worker 到 Redis
func (s *MonitorService) registerWorker() {
	ctx := context.Background()
	info := map[string]interface{}{
		"lang":          "go",
		"pid":           s.processID,
		"hostname":      s.hostname,
		"startedAt":     s.startTime.UTC().Format(time.RFC3339),
		"lastHeartbeat": time.Now().UTC().Format(time.RFC3339),
	}
	infoJSON, err := json.Marshal(info)
	if err != nil {
		monLog.Warnw("Worker 注册序列化失败", "workerID", s.workerID, "error", err)
		return
	}
	if err := s.Redis.HSet(ctx, rediskey.Workers, s.workerID, string(infoJSON)).Err(); err != nil {
		monLog.Warnw("Worker 注册写 workers 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Set(ctx, rediskey.WorkerHeartbeat(s.workerID), "1", rediskey.TTLHeartbeat).Err(); err != nil {
		monLog.Warnw("Worker 注册写 heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	monLog.Infow("Worker 注册完成", "workerID", s.workerID)
}

// refreshHeartbeat 刷新心跳
func (s *MonitorService) refreshHeartbeat() {
	ctx := context.Background()
	if err := s.Redis.Set(ctx, rediskey.WorkerHeartbeat(s.workerID), "1", rediskey.TTLHeartbeat).Err(); err != nil {
		monLog.Warnw("刷新 worker heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	// 更新 lastHeartbeat
	info := map[string]interface{}{
		"lang":          "go",
		"pid":           s.processID,
		"hostname":      s.hostname,
		"startedAt":     s.startTime.UTC().Format(time.RFC3339),
		"lastHeartbeat": time.Now().UTC().Format(time.RFC3339),
	}
	infoJSON, err := json.Marshal(info)
	if err != nil {
		monLog.Warnw("刷新 worker 信息序列化失败", "workerID", s.workerID, "error", err)
		return
	}
	if err := s.Redis.HSet(ctx, rediskey.Workers, s.workerID, string(infoJSON)).Err(); err != nil {
		monLog.Warnw("刷新 worker 信息失败", "workerID", s.workerID, "error", err)
	}
}

// DeregisterWorker 注销当前 worker（shutdown 时调用）
func (s *MonitorService) DeregisterWorker() {
	s.GoMemory.Shutdown()
	if s.profileCancel != nil {
		s.profileCancel()
	}
	if s.chDB != nil {
		if err := s.chDB.Close(); err != nil {
			monLog.Warnw("关闭 ClickHouse 连接失败", "error", err)
		}
	}
	ctx := context.Background()
	if err := s.Redis.HDel(ctx, rediskey.Workers, s.workerID).Err(); err != nil {
		monLog.Warnw("Worker 注销删 workers 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerHeartbeat(s.workerID)).Err(); err != nil {
		monLog.Warnw("Worker 注销删 heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "trends")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 trends 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "process")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 process 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "slots")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 slots 失败", "workerID", s.workerID, "error", err)
	}
	monLog.Infow("Worker 注销完成", "workerID", s.workerID)
}

// GetAllWorkers 获取所有在线 worker（从 Redis 读取，跨进程/跨语言）
func (s *MonitorService) GetAllWorkers() []dto.WorkerInfoEntry {
	ctx := context.Background()
	all, err := s.Redis.HGetAll(ctx, rediskey.Workers).Result()
	if err != nil {
		monLog.Warnw("获取 workers 失败", "error", err)
		return []dto.WorkerInfoEntry{}
	}

	result := make([]dto.WorkerInfoEntry, 0, len(all))
	for workerID, infoJSON := range all {
		exists, err := s.Redis.Exists(ctx, rediskey.WorkerHeartbeat(workerID)).Result()
		if err != nil {
			monLog.Warnw("读取 worker 心跳失败", "workerId", workerID, "error", err)
			continue
		}
		if exists == 0 {
			// 惰性清理：心跳过期的 worker
			if err := s.Redis.HDel(ctx, rediskey.Workers, workerID).Err(); err != nil {
				monLog.Warnw("清理离线 worker 索引失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "trends")).Err(); err != nil {
				monLog.Warnw("清理离线 worker trends 失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "process")).Err(); err != nil {
				monLog.Warnw("清理离线 worker process 失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "slots")).Err(); err != nil {
				monLog.Warnw("清理离线 worker slots 失败", "workerId", workerID, "error", err)
			}
			continue
		}

		var info map[string]interface{}
		if err := json.Unmarshal([]byte(infoJSON), &info); err != nil {
			monLog.Warnw("解析 worker 信息失败", "workerId", workerID, "error", err)
			continue
		}

		pid := 0
		if pidVal, ok := info["pid"].(float64); ok {
			pid = int(pidVal)
		}

		result = append(result, dto.WorkerInfoEntry{
			ID:            workerID,
			Lang:          fmt.Sprintf("%v", info["lang"]),
			PID:           pid,
			Hostname:      fmt.Sprintf("%v", info["hostname"]),
			StartedAt:     fmt.Sprintf("%v", info["startedAt"]),
			LastHeartbeat: fmt.Sprintf("%v", info["lastHeartbeat"]),
			IsOnline:      true,
		})
	}
	return result
}

// GetOnlineWorkerIDs 返回所有在线 worker 的 ID 列表
func (s *MonitorService) GetOnlineWorkerIDs() []string {
	workers := s.GetAllWorkers()
	ids := make([]string, 0, len(workers))
	for _, w := range workers {
		ids = append(ids, w.ID)
	}
	return ids
}

// GetWorkerID 返回当前 worker ID
func (s *MonitorService) GetWorkerID() string { return s.workerID }

func (s *MonitorService) GetAllWorkersPayload() []map[string]interface{} {
	workers := s.GetAllWorkers()
	result := make([]map[string]interface{}, 0, len(workers))
	for _, worker := range workers {
		result = append(result, map[string]interface{}{
			"id":        worker.ID,
			"lang":      worker.Lang,
			"pid":       worker.PID,
			"hostname":  worker.Hostname,
			"startedAt": worker.StartedAt,
		})
	}
	return result
}

func (s *MonitorService) startWorkerSampler() {
	ticker := time.NewTicker(10 * time.Second)
	defer ticker.Stop()
	for range ticker.C {
		s.refreshHeartbeat()
		s.recordWorkerSample()
	}
}

func (s *MonitorService) scheduleLatencyProbe() {
	var warnThrottleAt time.Time
	for {
		start := time.Now()
		runtime.Gosched()
		latency := time.Since(start).Microseconds()
		s.schedLatMu.Lock()
		s.schedLatBuf[s.schedLatIdx%len(s.schedLatBuf)] = latency
		s.schedLatIdx++
		if s.schedLatLen < len(s.schedLatBuf) {
			s.schedLatLen++
		}
		s.schedLatMu.Unlock()
		// 调度延迟 > 5ms 打 warn（节流 10s）
		if latency > 5000 && time.Since(warnThrottleAt) > 10*time.Second {
			warnThrottleAt = time.Now()
			monLog.Warnf("[PerfTracer:SchedLatency] latency=%dus (%.1fms)", latency, float64(latency)/1000.0)
		}
		time.Sleep(100 * time.Millisecond)
	}
}

func (s *MonitorService) getSchedLatencyPercentiles() (mean, p50, p99, max int) {
	s.schedLatMu.Lock()
	n := s.schedLatLen
	buf := make([]int64, n)
	if n == len(s.schedLatBuf) {
		for i := 0; i < n; i++ {
			buf[i] = s.schedLatBuf[(s.schedLatIdx+i)%n]
		}
	} else {
		copy(buf, s.schedLatBuf[:n])
	}
	s.schedLatMu.Unlock()
	if n == 0 {
		return 0, 0, 0, 0
	}
	sort.Slice(buf, func(i, j int) bool { return buf[i] < buf[j] })
	sum := int64(0)
	for _, value := range buf {
		sum += value
	}
	mean = int(float64(sum)/float64(n)/1000.0 + 0.5)
	p50 = int(float64(buf[int(float64(n-1)*0.50)])/1000.0 + 0.5)
	p99 = int(float64(buf[int(float64(n-1)*0.99)])/1000.0 + 0.5)
	max = int(float64(buf[n-1])/1000.0 + 0.5)
	return
}

// EventLoopP99Ms 返回最近调度延迟 P99（毫秒），实现 governor 的 SystemMetricsProvider
// Go 无事件循环，用 goroutine 调度延迟 P99 等价
func (s *MonitorService) EventLoopP99Ms() float64 {
	_, _, p99, _ := s.getSchedLatencyPercentiles()
	return float64(p99)
}

// ProcessCPUPercent 返回最近一次采样（10s worker sampler）的进程 CPU 占用%，实现 governor 的 SystemMetricsProvider
func (s *MonitorService) ProcessCPUPercent() float64 {
	s.cpuPctMu.Lock()
	defer s.cpuPctMu.Unlock()
	return s.cpuPct
}

func (s *MonitorService) GetRealtimeStats() map[string]interface{} {
	cpuStart := readProcessCPUUsageMicros()
	timerStart := time.Now()
	time.Sleep(time.Second)
	elapsedMs := time.Since(timerStart).Milliseconds()
	cpuEnd := readProcessCPUUsageMicros()

	cpuPercent := 0.0
	if elapsedMs > 0 {
		cpuPercent = float64(cpuEnd-cpuStart) / 1000 / float64(elapsedMs) * 100
	}

	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)

	return map[string]interface{}{
		"workerId":             s.workerID,
		"pid":                  s.processID,
		"uptimeSec":            int64(time.Since(s.startTime).Seconds()),
		"cpuPercent":           mathRound(cpuPercent, 1),
		"eventLoopUtilization": nil,
		"memory": map[string]uint64{
			"rss":       readProcessRSSBytes(),
			"heapUsed":  mem.HeapAlloc,
			"heapTotal": mem.HeapSys,
			"external":  mem.MSpanSys + mem.MCacheSys,
		},
	}
}

func (s *MonitorService) GetAiReport() map[string]interface{} {
	return map[string]interface{}{
		"generatedAt":  time.Now().UTC().Format(time.RFC3339),
		"realtime":     s.GetRealtimeStats(),
		"metrics":      s.getWorkerMetricSnapshot(),
		"slowQueries":  logger.SlowQueries.GetAll(),
		"redisSlowLog": []interface{}{},
		"hint":         "cpuPercent/eventLoopUtilization 异常时，NestJS 可继续用 cpu-profile?seconds=10 采样定位函数级热点；Go 当前仅提供 report/realtime。",
	}
}

func (s *MonitorService) recordWorkerSample() {
	// GC 暂停检测：检查自上次采样以来的所有新 GC 暂停
	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)
	// PauseNs[(n+255)%256] 存的是第 n 次 GC 的暂停时间
	if s.lastNumGC > 0 && mem.NumGC > s.lastNumGC {
		newCycles := mem.NumGC - s.lastNumGC
		if newCycles > 256 {
			newCycles = 256
		}
		for i := uint32(0); i < newCycles; i++ {
			gcNum := s.lastNumGC + i + 1
			idx := (gcNum + 255) % 256
			pauseNs := mem.PauseNs[idx]
			pauseMs := float64(pauseNs) / 1e6
			if pauseMs > 50 {
				monLog.Warnf("[PerfTracer:GC] pause=%.1fms numGC=%d", pauseMs, gcNum)
			}
		}
	}
	s.lastNumGC = mem.NumGC

	metrics := s.getWorkerMetricSnapshot()
	now := time.Now().UnixMilli()
	sqlDB, _ := s.DB.DB()
	dbStats := sqlDB.Stats()

	s.trendMu.Lock()

	s.eventLoopHistory = appendCapped(s.eventLoopHistory, dto.WorkerEventLoopSample{
		Timestamp: now,
		Mean:      metrics.EventLoop["mean"],
		P50:       metrics.EventLoop["p50"],
		P99:       metrics.EventLoop["p99"],
		Max:       metrics.EventLoop["max"],
	})
	s.memoryHistory = appendCapped(s.memoryHistory, dto.WorkerMemorySample{
		Timestamp: now,
		RSS:       metrics.Memory["rss"],
		HeapUsed:  metrics.Memory["heapUsed"],
		HeapTotal: metrics.Memory["heapTotal"],
	})
	sample := dto.WorkerMysqlPoolSample{
		Timestamp:      now,
		Total:          dbStats.OpenConnections,
		Free:           dbStats.Idle,
		Queued:         -1,
		WaitCount:      dbStats.WaitCount,
		WaitDurationMs: dbStats.WaitDuration.Milliseconds(),
	}
	if n := len(s.mysqlPoolHistory); n > 0 {
		prev := s.mysqlPoolHistory[n-1]
		if now > prev.Timestamp && sample.WaitCount >= prev.WaitCount && sample.WaitDurationMs >= prev.WaitDurationMs {
			interval := now - prev.Timestamp
			countDelta := sample.WaitCount - prev.WaitCount
			durDelta := float64(sample.WaitDurationMs - prev.WaitDurationMs)
			sample.SampleIntervalMs = &interval
			sample.WaitCountDelta = &countDelta
			sample.WaitDurationDeltaMs = &durDelta
		}
	}
	s.mysqlPoolHistory = appendCapped(s.mysqlPoolHistory, sample)

	// 写 Redis 快照供跨实例聚合
	trendsSnapshot := map[string]interface{}{
		"eventLoop": s.eventLoopHistory,
		"memory":    s.memoryHistory,
		"mysqlPool": s.mysqlPoolHistory,
	}
	s.trendMu.Unlock()

	processSnapshot := map[string]interface{}{
		"memory":         metrics.Memory,
		"cpu":            metrics.CPU,
		"uptime":         metrics.Uptime,
		"handles":        metrics.Handles,
		"requests":       0,
		"nativeContexts": 0,
		"gc":             metrics.GC,
		"eventLoop":      metrics.EventLoop,
		"mysql":          metrics.MysqlPools["default"],
		"mysqlPools":     metrics.MysqlPools,
		"mysqlServer": map[string]interface{}{
			"threadsConnected":     0,
			"threadsRunning":       0,
			"questions":            0,
			"slowQueries":          0,
			"innodbRowLockWaits":   0,
			"innodbRowLockTimeAvg": 0,
			"abortedConnects":      0,
			"abortedClients":       0,
		},
		"redis": map[string]interface{}{},
	}

	ctx := context.Background()
	if data, err := json.Marshal(trendsSnapshot); err == nil {
		if err := s.Redis.Set(ctx, rediskey.WorkerSnapshot(s.workerID, "trends"), string(data), rediskey.TTLSnapshot).Err(); err != nil {
			monLog.Warnw("写入 worker trends 快照失败", "workerID", s.workerID, "error", err)
		}
	} else {
		monLog.Warnw("序列化 worker trends 快照失败", "workerID", s.workerID, "error", err)
	}
	if data, err := json.Marshal(processSnapshot); err == nil {
		if err := s.Redis.Set(ctx, rediskey.WorkerSnapshot(s.workerID, "process"), string(data), rediskey.TTLSnapshot).Err(); err != nil {
			monLog.Warnw("写入 worker process 快照失败", "workerID", s.workerID, "error", err)
		}
	} else {
		monLog.Warnw("序列化 worker process 快照失败", "workerID", s.workerID, "error", err)
	}
}

func (s *MonitorService) getWorkerMetricSnapshot() dto.WorkerMetricSnapshot {
	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)

	now := time.Now()
	currentCPUUsage := readProcessCPUUsageMicros()
	elapsedMs := now.Sub(s.lastCPUTime).Milliseconds()
	cpuPercent := 0.0
	if elapsedMs > 0 {
		cpuPercent = float64(currentCPUUsage-s.lastCPUUsageMicros) / 1000 / float64(elapsedMs) * 100
	}
	s.lastCPUUsageMicros = currentCPUUsage
	s.lastCPUTime = now
	s.cpuPctMu.Lock()
	s.cpuPct = cpuPercent
	s.cpuPctMu.Unlock()

	sqlDB, _ := s.DB.DB()
	dbStats := sqlDB.Stats()
	eventLoopMean, eventLoopP50, eventLoopP99, eventLoopMax := s.getSchedLatencyPercentiles()

	snapshot := dto.WorkerMetricSnapshot{
		Memory: map[string]uint64{
			"rss":                readProcessRSSBytes(),
			"goSoftLimit":        goMemoryLimitBytes(debug.SetMemoryLimit(-1)),
			"goStartupSoftLimit": goMemoryLimitBytes(s.GoMemory.startupLimit),
			"goManaged":          mem.Sys - mem.HeapReleased,
			"heapUsed":           mem.HeapAlloc,
			"heapTotal":          mem.HeapSys,
			"heapSizeLimit":      mem.Sys,
			"external":           mem.MSpanSys + mem.MCacheSys,
			"arrayBuffers":       uint64(0),
		},
		CPU: map[string]float64{
			"percent": mathRound(cpuPercent, 2),
		},
		Uptime:  int64(time.Since(s.startTime).Seconds()),
		Handles: runtime.NumGoroutine(),
		EventLoop: map[string]int{
			"mean": eventLoopMean,
			"p50":  eventLoopP50,
			"p99":  eventLoopP99,
			"max":  eventLoopMax,
		},
		Mysql: map[string]int{
			"total":          dbStats.OpenConnections,
			"free":           dbStats.Idle,
			"queued":         -1,
			"limit":          dbStats.MaxOpenConnections,
			"waitCount":      int(dbStats.WaitCount),
			"waitDurationMs": int(dbStats.WaitDuration.Milliseconds()),
		},
		MysqlPools: map[string]map[string]int{
			"default": {
				"total":          dbStats.OpenConnections,
				"free":           dbStats.Idle,
				"queued":         -1,
				"limit":          dbStats.MaxOpenConnections,
				"waitCount":      int(dbStats.WaitCount),
				"waitDurationMs": int(dbStats.WaitDuration.Milliseconds()),
			},
		},
		GC: map[string]float64{
			"majorCount":   float64(mem.NumGC),
			"minorCount":   0,
			"lastPauseMs":  float64(mem.PauseNs[(mem.NumGC+255)%256]) / 1e6,
			"maxPauseMs":   float64(maxPauseNs(mem.PauseNs[:])) / 1e6,
			"totalPauseMs": float64(mem.PauseTotalNs) / 1e6,
		},
	}
	appendGoMemoryCapacity(snapshot.Memory)
	return snapshot
}

func (s *MonitorService) GetWorkerList() []dto.WorkerInfoEntry {
	return s.GetAllWorkers()
}

// SetLocalSlotsProvider 注入本地 slots 快照提供者（由业务层 WorkerSnapshotService.GetLocalSnapshot 实现）
func (s *MonitorService) SetLocalSlotsProvider(fn func() map[string]interface{}) {
	s.localSlotsProvider = fn
}

func (s *MonitorService) GetAllWorkerMetrics() map[string]interface{} {
	workerList := s.GetAllWorkers()
	ctx := context.Background()
	metrics := map[string]interface{}{
		s.workerID: s.getWorkerMetricSnapshot(),
	}
	slots := map[string]interface{}{}

	// 本 worker 的 slots 直接从内存读取
	if s.localSlotsProvider != nil {
		slots[s.workerID] = s.localSlotsProvider()
	}

	// 从 Redis 读取远端 worker 的 process 快照和 slots
	for _, worker := range workerList {
		if worker.ID == s.workerID {
			continue
		}
		raw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(worker.ID, "process")).Result()
		if err == nil && raw != "" {
			var snapshot map[string]interface{}
			if err := json.Unmarshal([]byte(raw), &snapshot); err == nil {
				metrics[worker.ID] = snapshot
			} else {
				monLog.Warnw("解析远端 worker process 快照失败", "workerID", worker.ID, "error", err)
			}
		}
		slotsRaw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(worker.ID, "slots")).Result()
		if err == nil && slotsRaw != "" {
			var slotData map[string]interface{}
			if err := json.Unmarshal([]byte(slotsRaw), &slotData); err == nil {
				// 兼容两种格式：Go 版直接存 {totalConcurrent, totalWaiting}
				// NestJS 版存 {slots:[{k,c}], waiting:[{k,w}], activeUserKeyIds}
				if _, ok := slotData["totalConcurrent"]; ok {
					slots[worker.ID] = slotData
				} else if rawSlots, ok := slotData["slots"]; ok {
					totalConc := 0
					if arr, ok := rawSlots.([]interface{}); ok {
						for _, item := range arr {
							if m, ok := item.(map[string]interface{}); ok {
								if c, ok := m["c"].(float64); ok {
									totalConc += int(c)
								}
							}
						}
					}
					totalWait := 0
					if rawWaiting, ok := slotData["waiting"]; ok {
						if arr, ok := rawWaiting.([]interface{}); ok {
							for _, item := range arr {
								if m, ok := item.(map[string]interface{}); ok {
									if w, ok := m["w"].(float64); ok {
										totalWait += int(w)
									}
								}
							}
						}
					}
					slots[worker.ID] = map[string]interface{}{
						"totalConcurrent": totalConc,
						"totalWaiting":    totalWait,
					}
				}
			} else {
				monLog.Warnw("解析远端 worker slots 快照失败", "workerID", worker.ID, "error", err)
			}
		}
	}

	workers := make([]map[string]interface{}, 0, len(workerList))
	for _, worker := range workerList {
		_, hasMetrics := metrics[worker.ID]
		_, hasSlots := slots[worker.ID]
		workers = append(workers, map[string]interface{}{
			"id":         worker.ID,
			"lang":       worker.Lang,
			"pid":        worker.PID,
			"hostname":   worker.Hostname,
			"startedAt":  worker.StartedAt,
			"hasMetrics": hasMetrics,
			"hasSlots":   hasSlots,
		})
	}

	return map[string]interface{}{
		"workers": workers,
		"metrics": metrics,
		"slots":   slots,
	}
}

func (s *MonitorService) GetWorkerTrends(workerID string) map[string]dto.WorkerTrendsData {
	result := map[string]dto.WorkerTrendsData{}

	// 本地 worker 趋势
	if workerID == "" || workerID == "all" || workerID == s.workerID {
		s.trendMu.RLock()
		result[s.workerID] = dto.WorkerTrendsData{
			EventLoop: append([]dto.WorkerEventLoopSample(nil), s.eventLoopHistory...),
			Memory:    append([]dto.WorkerMemorySample(nil), s.memoryHistory...),
			MysqlPool: append([]dto.WorkerMysqlPoolSample(nil), s.mysqlPoolHistory...),
		}
		s.trendMu.RUnlock()
	}

	// 远端 worker 趋势（从 Redis 读取）
	if workerID == "" || workerID == "all" || (workerID != s.workerID) {
		ctx := context.Background()
		targetIDs := []string{}
		if workerID != "" && workerID != "all" {
			targetIDs = append(targetIDs, workerID)
		} else {
			for _, w := range s.GetAllWorkers() {
				if w.ID != s.workerID {
					targetIDs = append(targetIDs, w.ID)
				}
			}
		}
		for _, wid := range targetIDs {
			raw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(wid, "trends")).Result()
			if err != nil || raw == "" {
				continue
			}
			var data dto.WorkerTrendsData
			if err := json.Unmarshal([]byte(raw), &data); err == nil {
				result[wid] = data
			} else {
				monLog.Warnw("解析远端 worker trends 快照失败", "workerID", wid, "error", err)
			}
		}
	}

	return result
}

func (s *MonitorService) GetLocalTrends() dto.WorkerTrendsData {
	s.trendMu.RLock()
	defer s.trendMu.RUnlock()
	return dto.WorkerTrendsData{
		EventLoop: append([]dto.WorkerEventLoopSample(nil), s.eventLoopHistory...),
		Memory:    append([]dto.WorkerMemorySample(nil), s.memoryHistory...),
		MysqlPool: append([]dto.WorkerMysqlPoolSample(nil), s.mysqlPoolHistory...),
	}
}

