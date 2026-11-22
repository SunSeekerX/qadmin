//go:build !windows && !linux

package config

func ReadMemoryCapacity() MemoryCapacity { return MemoryCapacity{} }
