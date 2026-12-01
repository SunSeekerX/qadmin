package handler

import (
	"bytes"
	"context"
	"encoding/json"
	"sync"
	"time"

	"server_go/pkg/logger"
)

var dashboardLog = logger.Named("Dashboard")

type dashboardFrame struct {
	event string
	data  []byte
}

// 每个进程共享一次采样;慢连接改发完整快照,不丢失被覆盖的增量。
type dashboardFeed struct {
	mu       sync.Mutex
	clients  map[chan dashboardFrame]struct{}
	sections map[string]json.RawMessage
	snapshot []byte
	ctx      context.Context
	cancel   context.CancelFunc
	sample   func(context.Context) map[string]interface{}
}

func newDashboardFeed(sample func(context.Context) map[string]interface{}) *dashboardFeed {
	return &dashboardFeed{clients: make(map[chan dashboardFrame]struct{}), sample: sample}
}

func (f *dashboardFeed) subscribe() (<-chan dashboardFrame, func()) {
	f.mu.Lock()
	frames := make(chan dashboardFrame, 1)
	f.clients[frames] = struct{}{}
	if f.snapshot != nil {
		frames <- dashboardFrame{event: "snapshot", data: f.snapshot}
	}
	if f.cancel == nil {
		f.ctx, f.cancel = context.WithCancel(context.Background())
		go f.run(f.ctx)
	}
	f.mu.Unlock()
	return frames, func() {
		f.mu.Lock()
		defer f.mu.Unlock()
		if _, exists := f.clients[frames]; !exists {
			return
		}
		delete(f.clients, frames)
		close(frames)
		if len(f.clients) == 0 {
			f.cancel()
			f.ctx, f.cancel, f.sections, f.snapshot = nil, nil, nil, nil
		}
	}
}

func (f *dashboardFeed) run(ctx context.Context) {
	for ctx.Err() == nil {
		if err := f.publish(ctx, f.sample(ctx)); err != nil {
			dashboardLog.Errorf("[dashboard.stream] encode snapshot: %v", err)
			f.stop(ctx)
			return
		}
		timer := time.NewTimer(5 * time.Second)
		select {
		case <-ctx.Done():
			timer.Stop()
			return
		case <-timer.C:
		}
	}
}

func (f *dashboardFeed) publish(ctx context.Context, data map[string]interface{}) error {
	sections := make(map[string]json.RawMessage, len(data))
	for key, value := range data {
		raw, err := json.Marshal(value)
		if err != nil {
			return err
		}
		sections[key] = raw
	}
	f.mu.Lock()
	defer f.mu.Unlock()
	if ctx.Err() != nil || f.ctx != ctx {
		return nil
	}
	patch := make(map[string]json.RawMessage)
	for key, value := range sections {
		if !bytes.Equal(f.sections[key], value) {
			patch[key] = value
		}
	}
	if len(patch) == 0 {
		return nil
	}
	full, err := json.Marshal(sections)
	if err != nil {
		return err
	}
	frame := dashboardFrame{event: "snapshot", data: full}
	if f.sections != nil {
		frame.event = "patch"
		frame.data, err = json.Marshal(patch)
		if err != nil {
			return err
		}
	}
	f.sections, f.snapshot = sections, full
	for client := range f.clients {
		select {
		case client <- frame:
		default:
			select {
			case <-client:
			default:
			}
			client <- dashboardFrame{event: "snapshot", data: full}
		}
	}
	return nil
}

func (f *dashboardFeed) stop(expected context.Context) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if expected != nil && expected != f.ctx {
		return
	}
	if f.cancel != nil {
		f.cancel()
	}
	for client := range f.clients {
		close(client)
		delete(f.clients, client)
	}
	f.ctx, f.cancel, f.sections, f.snapshot = nil, nil, nil, nil
}
