package service

import (
	"testing"

	"server_go/internal/base/dto"
)

func TestGetLocalTrendsReturnsCurrentWorkerHistory(t *testing.T) {
	monitor := &MonitorService{
		workerID: "go-local",
		eventLoopHistory: []dto.WorkerEventLoopSample{
			{Timestamp: 1, P99: 10},
			{Timestamp: 2, P99: 20},
		},
		memoryHistory: []dto.WorkerMemorySample{
			{Timestamp: 1, RSS: 100},
		},
		mysqlPoolHistory: []dto.WorkerMysqlPoolSample{
			{Timestamp: 1, Total: 5, Free: 2, Queued: 1},
		},
	}

	trends := monitor.GetLocalTrends()
	if len(trends.EventLoop) != 2 || trends.EventLoop[1].P99 != 20 {
		t.Fatalf("unexpected local event loop trends: %#v", trends.EventLoop)
	}
	if len(trends.Memory) != 1 || trends.Memory[0].RSS != 100 {
		t.Fatalf("unexpected local memory trends: %#v", trends.Memory)
	}
	if len(trends.MysqlPool) != 1 || trends.MysqlPool[0].Queued != 1 {
		t.Fatalf("unexpected local mysql pool trends: %#v", trends.MysqlPool)
	}
}

func TestGetWorkerTrendsWithLocalWorkerIDReturnsLocalOnly(t *testing.T) {
	monitor := &MonitorService{
		workerID: "go-local",
		eventLoopHistory: []dto.WorkerEventLoopSample{
			{Timestamp: 1, P99: 10},
		},
		memoryHistory: []dto.WorkerMemorySample{
			{Timestamp: 1, RSS: 100},
		},
		mysqlPoolHistory: []dto.WorkerMysqlPoolSample{
			{Timestamp: 1, Total: 5, Free: 2, Queued: 1},
		},
	}

	trends := monitor.GetWorkerTrends("go-local")
	if len(trends) != 1 {
		t.Fatalf("expected one local worker trends entry, got %#v", trends)
	}
	local := trends["go-local"]
	if len(local.EventLoop) != 1 || local.EventLoop[0].P99 != 10 {
		t.Fatalf("unexpected local event loop trends: %#v", local.EventLoop)
	}
}
