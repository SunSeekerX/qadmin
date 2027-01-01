package config

import (
	"runtime"
	"testing"
)

func TestMemoryCapacityAppliesAllCgroupHeadroom(t *testing.T) {
	capacity := MemoryCapacity{Total: 12 << 30, Available: 8 << 30, AvailableKnown: true}
	applyMemoryCapacityLimit(&capacity, 8<<30, 7<<30, true)
	applyMemoryCapacityLimit(&capacity, 4<<30, 1<<30, true)
	if capacity.Total != 4<<30 || capacity.Limit != 4<<30 || capacity.Available != 1<<30 || !capacity.AvailableKnown {
		t.Fatalf("nested cgroup capacity = %+v", capacity)
	}
	applyMemoryCapacityLimit(&capacity, 4<<30, 5<<30, true)
	if capacity.Available != 0 {
		t.Fatalf("overcommitted cgroup available = %d", capacity.Available)
	}
	applyMemoryCapacityLimit(&capacity, 4<<30, 0, false)
	if capacity.AvailableKnown {
		t.Fatal("unreadable cgroup usage must not produce a recommendation")
	}
}

func TestMemoryCapacityReadsCurrentSystem(t *testing.T) {
	if runtime.GOOS != "windows" && runtime.GOOS != "linux" {
		t.Skip("system capacity is collected on Windows and Linux")
	}
	capacity := ReadMemoryCapacity()
	if capacity.Total == 0 || !capacity.AvailableKnown || capacity.Available > capacity.Total {
		t.Fatalf("invalid live system capacity: %+v", capacity)
	}
	t.Logf("effective total = %d MiB, available = %d MiB", capacity.Total>>20, capacity.Available>>20)
}

func TestIsPlaceholderSecret(t *testing.T) {
	for _, s := range []string{
		"CHANGE_ME_TO_RANDOM_SECRET",
		"  change_me_to_random_secret  ",
		"dev-only-please-change-to-random-secret",
		"qadmin-dev-shared-jwt-secret",
		"  QAdmin-Dev-Shared-JWT-Secret \n",
	} {
		if !isPlaceholderSecret(s) {
			t.Fatalf("expected placeholder secret %q to be blocked", s)
		}
	}
	if isPlaceholderSecret("prod-strong-random-secret-3f8a9c12b4e6") {
		t.Fatal("strong random secret must not be treated as placeholder")
	}
}
