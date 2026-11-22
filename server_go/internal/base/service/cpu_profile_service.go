package service

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"runtime/pprof"
	"sort"
	"strings"
	"sync"
	"time"

	"github.com/google/pprof/profile"
	"github.com/google/uuid"
	"server_go/internal/base/rediskey"
)

// runtime/pprof 全进程唯一；HTTP 与 Redis 指令共用锁。
var cpuProfileLock sync.Mutex

type profileCommand struct {
	RequestID string   `json:"requestId"`
	Targets   []string `json:"targets"`
	Seconds   int      `json:"seconds"`
	Top       int      `json:"top"`
	Raw       bool     `json:"raw"`
}

func clampProfile(v, min, max, def int) int {
	if v == 0 {
		return def
	}
	if v < min {
		return min
	}
	if v > max {
		return max
	}
	return v
}

func (s *MonitorService) startProfileBus() {
	ctx, cancel := context.WithCancel(context.Background())
	s.profileCancel = cancel
	sub := s.Redis.Subscribe(ctx, rediskey.DiagProfileCmdChannel)
	ready, done := context.WithTimeout(ctx, 5*time.Second)
	if _, err := sub.Receive(ready); err != nil {
		monLog.Warnw("CPU 采样总线订阅确认失败", "error", err)
	}
	done()
	go func() {
		defer sub.Close()
		for {
			select {
			case <-ctx.Done():
				return
			case msg, ok := <-sub.Channel():
				if !ok {
					return
				}
				var cmd profileCommand
				if err := json.Unmarshal([]byte(msg.Payload), &cmd); err != nil {
					monLog.Warnw("CPU 采样指令解析失败", "error", err)
					continue
				}
				selected := false
				for _, id := range cmd.Targets {
					if id == s.workerID {
						selected = true
					}
				}
				if !selected || cmd.RequestID == "" {
					continue
				}
				go func(cmd profileCommand) {
					result := s.RunCPUProfile(ctx, cmd.Seconds, cmd.Top, cmd.Raw)
					if ctx.Err() != nil {
						return
					}
					data, err := json.Marshal(result)
					if err != nil {
						monLog.Warnw("CPU 采样结果编码失败", "error", err)
						return
					}
					writeCtx, done := context.WithTimeout(ctx, 5*time.Second)
					defer done()
					if err := s.Redis.Set(writeCtx, rediskey.DiagProfileResult(cmd.RequestID, s.workerID), data, rediskey.TTLDiagProfileResult).Err(); err != nil {
						monLog.Warnw("CPU 采样结果写回失败", "error", err)
					}
				}(cmd)
			}
		}
	}()
}

func (s *MonitorService) RunCPUProfile(ctx context.Context, seconds, top int, raw bool) map[string]any {
	seconds = clampProfile(seconds, 1, 60, 10)
	top = clampProfile(top, 1, 200, 30)
	result := map[string]any{"workerId": s.workerID, "lang": "go", "pid": s.processID, "seconds": seconds}
	if !cpuProfileLock.TryLock() {
		result["error"] = "已有 CPU 采样进行中，请稍后再试"
		return result
	}
	defer cpuProfileLock.Unlock()
	var buf bytes.Buffer
	if err := pprof.StartCPUProfile(&buf); err != nil {
		monLog.Warnw("CPU 采样启动失败", "error", err)
		result["error"] = err.Error()
		return result
	}
	start := time.Now()
	timer := time.NewTimer(time.Duration(seconds) * time.Second)
	select {
	case <-timer.C:
	case <-ctx.Done():
	}
	timer.Stop()
	pprof.StopCPUProfile()
	if err := ctx.Err(); err != nil {
		result["error"] = err.Error()
		return result
	}
	parsed, err := parseCPUProfile(buf.Bytes(), time.Since(start), top)
	if err != nil {
		monLog.Warnw("CPU 采样解析失败", "error", err)
		result["error"] = err.Error()
		return result
	}
	for k, v := range parsed {
		result[k] = v
	}
	if raw {
		result["raw"] = base64.StdEncoding.EncodeToString(buf.Bytes())
		result["rawEncoding"] = "base64"
		result["rawFormat"] = "pprof"
	}
	return result
}

func parseCPUProfile(data []byte, wall time.Duration, top int) (map[string]any, error) {
	p, err := profile.ParseData(data)
	if err != nil {
		return nil, err
	}
	if err = p.CheckValid(); err != nil {
		return nil, err
	}
	cpuIndex, countIndex := -1, -1
	for i, t := range p.SampleType {
		if t.Type == "cpu" && t.Unit == "nanoseconds" {
			cpuIndex = i
		}
		if t.Type == "samples" && t.Unit == "count" {
			countIndex = i
		}
	}
	if cpuIndex < 0 {
		return nil, fmt.Errorf("profile 缺少 CPU 纳秒样本")
	}
	type hotEntry struct {
		fn, loc string
		ns      int64
	}
	merged := make(map[string]*hotEntry)
	var total, samples, gc int64
	for _, sample := range p.Sample {
		v := sample.Value[cpuIndex]
		if v <= 0 {
			continue
		}
		total += v
		if countIndex >= 0 {
			samples += sample.Value[countIndex]
		} else {
			samples++
		}
		fn, loc := "(unknown)", ""
		if len(sample.Location) > 0 && len(sample.Location[0].Line) > 0 {
			line := sample.Location[0].Line[0]
			if line.Function != nil {
				fn = line.Function.Name
				loc = fmt.Sprintf("%s:%d", line.Function.Filename, line.Line)
			}
		}
		if strings.HasPrefix(fn, "runtime.gc") || strings.HasPrefix(fn, "runtime.scan") || fn == "runtime.mallocgc" {
			gc += v
		}
		key := fn + "|" + loc
		e := merged[key]
		if e == nil {
			e = &hotEntry{fn: fn, loc: loc}
			merged[key] = e
		}
		e.ns += v
	}
	entries := make([]*hotEntry, 0, len(merged))
	for _, e := range merged {
		entries = append(entries, e)
	}
	sort.Slice(entries, func(i, j int) bool {
		if entries[i].ns == entries[j].ns {
			return entries[i].fn+entries[i].loc < entries[j].fn+entries[j].loc
		}
		return entries[i].ns > entries[j].ns
	})
	if len(entries) > top {
		entries = entries[:top]
	}
	hot := make([]map[string]any, 0, len(entries))
	pct := func(v int64) float64 {
		if total == 0 {
			return 0
		}
		return float64(v) / float64(total) * 100
	}
	for _, e := range entries {
		hot = append(hot, map[string]any{"fn": e.fn, "loc": e.loc, "ms": float64(e.ns) / 1e6, "pct": pct(e.ns)})
	}
	wallMs := float64(wall) / float64(time.Millisecond)
	cpuMs := float64(total) / 1e6
	approx := 0.0
	if wallMs > 0 {
		approx = cpuMs / wallMs * 100
	}
	return map[string]any{"totalSamples": samples, "totalMs": wallMs, "wallMs": wallMs, "cpuMs": cpuMs, "approxCPU": approx, "special": map[string]any{"gcPct": pct(gc), "idlePct": nil, "programPct": nil}, "hot": hot, "note": "自身 CPU 占比以累计 CPU 时间为分母；100% CPU 相当于使用一个核。空闲时间不产生 CPU 样本。"}, nil
}

// DispatchCPUProfile 兼容 Nest 的指令/结果协议，支持当前进程、指定 worker 与全部 worker。
func (s *MonitorService) DispatchCPUProfile(ctx context.Context, target string, seconds, top int, raw bool) (any, error) {
	if target == "" || target == s.workerID {
		return s.RunCPUProfile(ctx, seconds, top, raw), nil
	}
	workers := s.GetWorkerList()
	targets := make([]string, 0)
	results := make([]any, 0)
	for _, w := range workers {
		if target != "all" && target != w.ID {
			continue
		}
		if w.Lang != "go" && w.Lang != "nestjs" && w.Lang != "rust" {
			results = append(results, map[string]any{"workerId": w.ID, "lang": w.Lang, "error": "该后端不支持跨进程采样"})
			continue
		}
		targets = append(targets, w.ID)
	}
	if len(targets) == 0 {
		if target == "all" {
			return map[string]any{"results": results}, nil
		}
		if len(results) > 0 {
			return results[0], nil
		}
		return map[string]any{"workerId": target, "error": "worker 不在线"}, nil
	}
	seconds = clampProfile(seconds, 1, 60, 10)
	top = clampProfile(top, 1, 200, 30)
	cmd := profileCommand{uuid.NewString(), targets, seconds, top, raw}
	data, err := json.Marshal(cmd)
	if err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, time.Duration(seconds)*time.Second+10*time.Second)
	defer cancel()
	if err := s.Redis.Publish(ctx, rediskey.DiagProfileCmdChannel, data).Err(); err != nil {
		return nil, err
	}
	pending := make(map[string]string)
	for _, id := range targets {
		pending[id] = rediskey.DiagProfileResult(cmd.RequestID, id)
	}
	ticker := time.NewTicker(250 * time.Millisecond)
	defer ticker.Stop()
	for len(pending) > 0 {
		keys, ids := make([]string, 0, len(pending)), make([]string, 0, len(pending))
		for id, key := range pending {
			ids = append(ids, id)
			keys = append(keys, key)
		}
		values, err := s.Redis.MGet(ctx, keys...).Result()
		if err != nil && ctx.Err() == nil {
			return nil, err
		}
		for i, value := range values {
			if value == nil {
				continue
			}
			var result any
			if err := json.Unmarshal([]byte(value.(string)), &result); err != nil {
				return nil, err
			}
			results = append(results, result)
			if err := s.Redis.Del(ctx, keys[i]).Err(); err != nil {
				return nil, err
			}
			delete(pending, ids[i])
		}
		if len(pending) == 0 {
			break
		}
		select {
		case <-ticker.C:
			continue
		case <-ctx.Done():
			if ctx.Err() == context.Canceled {
				return nil, ctx.Err()
			}
			for id := range pending {
				results = append(results, map[string]any{"workerId": id, "error": "worker 未响应（可能离线或繁忙）"})
			}
			pending = map[string]string{}
		}
	}
	if target == "all" {
		return map[string]any{"results": results}, nil
	}
	return results[0], nil
}
