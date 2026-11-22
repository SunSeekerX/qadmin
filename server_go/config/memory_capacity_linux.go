package config

import (
	"os"
	"path"
	"strconv"
	"strings"

	"golang.org/x/sys/unix"
)

func ReadMemoryCapacity() MemoryCapacity {
	var info unix.Sysinfo_t
	var capacity MemoryCapacity
	if unix.Sysinfo(&info) == nil {
		capacity.Total = uint64(info.Totalram) * uint64(info.Unit)
	}
	if data, err := os.ReadFile("/proc/meminfo"); err == nil {
		for _, line := range strings.Split(string(data), "\n") {
			fields := strings.Fields(line)
			if len(fields) >= 2 && fields[0] == "MemAvailable:" {
				value, err := strconv.ParseUint(fields[1], 10, 64)
				if err == nil {
					capacity.Available = min(capacity.Total, value*1024)
					capacity.AvailableKnown = true
				}
				break
			}
		}
	}
	root, err := os.OpenRoot("/sys/fs/cgroup")
	if err != nil {
		return capacity
	}
	defer root.Close()
	check := func(name, usageName string) {
		data, err := root.ReadFile(name)
		if err != nil {
			return
		}
		value, err := strconv.ParseInt(strings.TrimSpace(string(data)), 10, 64)
		if err == nil && value > 0 {
			usage, readErr := root.ReadFile(usageName)
			current, parseErr := strconv.ParseUint(strings.TrimSpace(string(usage)), 10, 64)
			applyMemoryCapacityLimit(&capacity, uint64(value), current, readErr == nil && parseErr == nil)
		}
	}
	check("memory.max", "memory.current")
	check("memory/memory.limit_in_bytes", "memory/memory.usage_in_bytes")
	groups, _ := os.ReadFile("/proc/self/cgroup")
	for _, line := range strings.Split(string(groups), "\n") {
		parts := strings.SplitN(line, ":", 3)
		if len(parts) != 3 {
			continue
		}
		prefix, file, usage := "", "memory.max", "memory.current"
		if parts[1] != "" {
			if !strings.Contains(","+parts[1]+",", ",memory,") {
				continue
			}
			prefix, file, usage = "memory/", "memory.limit_in_bytes", "memory.usage_in_bytes"
		}
		group := strings.TrimPrefix(path.Clean("/"+parts[2]), "/")
		for group != "" && group != "." {
			check(prefix+group+"/"+file, prefix+group+"/"+usage)
			group = path.Dir(group)
		}
	}
	return capacity
}
