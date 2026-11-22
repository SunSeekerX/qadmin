package config

// MemoryCapacity 是当前进程可用的物理内存与 cgroup 约束,不使用 swap 作为推荐预算.
type MemoryCapacity struct {
	Total          uint64
	Available      uint64
	Limit          uint64
	AvailableKnown bool
}

func applyMemoryCapacityLimit(capacity *MemoryCapacity, limit, current uint64, currentKnown bool) {
	if capacity.Total == 0 || limit < capacity.Total {
		capacity.Total = limit
		capacity.Limit = limit
	}
	if !currentKnown {
		capacity.AvailableKnown = false
		return
	}
	remaining := uint64(0)
	if current < limit {
		remaining = limit - current
	}
	capacity.Available = min(capacity.Available, remaining)
}
