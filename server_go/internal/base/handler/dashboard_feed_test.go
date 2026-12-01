package handler

import (
	"context"
	"encoding/json"
	"sync/atomic"
	"testing"
	"time"
)

func dashboardTestFrame(t *testing.T, frames <-chan dashboardFrame) dashboardFrame {
	t.Helper()
	select {
	case frame := <-frames:
		return frame
	case <-time.After(time.Second):
		t.Fatal("dashboard snapshot did not arrive")
		return dashboardFrame{}
	}
}

func TestDashboardFeedSharesSamplingAndResyncsSlowClients(t *testing.T) {
	var calls atomic.Int32
	feed := newDashboardFeed(func(context.Context) map[string]interface{} {
		calls.Add(1)
		return map[string]interface{}{"server": "host", "mysql": 1}
	})
	first, closeFirst := feed.subscribe()
	second, closeSecond := feed.subscribe()
	defer closeFirst()
	defer closeSecond()
	if dashboardTestFrame(t, first).event != "snapshot" || dashboardTestFrame(t, second).event != "snapshot" || calls.Load() != 1 {
		t.Fatal("clients must share the initial sample")
	}
	feed.mu.Lock()
	ctx := feed.ctx
	feed.mu.Unlock()
	if err := feed.publish(ctx, map[string]interface{}{"server": "host", "mysql": 1}); err != nil {
		t.Fatal(err)
	}
	select {
	case <-first:
		t.Fatal("unchanged snapshots must not produce events")
	default:
	}
	if err := feed.publish(ctx, map[string]interface{}{"server": "host", "mysql": 2}); err != nil {
		t.Fatal(err)
	}
	patch := dashboardTestFrame(t, first)
	var values map[string]interface{}
	if err := json.Unmarshal(patch.data, &values); err != nil || patch.event != "patch" || len(values) != 1 || values["mysql"] != float64(2) {
		t.Fatalf("expected only the changed section: %s %v", patch.data, err)
	}
	if err := feed.publish(ctx, map[string]interface{}{"server": "changed", "mysql": 2}); err != nil {
		t.Fatal(err)
	}
	snapshot := dashboardTestFrame(t, second)
	if err := json.Unmarshal(snapshot.data, &values); err != nil || snapshot.event != "snapshot" || values["mysql"] != float64(2) || values["server"] != "changed" {
		t.Fatalf("slow clients must receive a complete resync: %s %v", snapshot.data, err)
	}
	closeFirst()
	closeSecond()
	if ctx.Err() == nil {
		t.Fatal("the last disconnect must stop sampling")
	}
}
