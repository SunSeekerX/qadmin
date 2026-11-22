package config

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

func ReadMemoryCapacity() MemoryCapacity {
	var status struct {
		Length                   uint32
		Load                     uint32
		TotalPhysical            uint64
		AvailablePhysical        uint64
		TotalPageFile            uint64
		AvailablePageFile        uint64
		TotalVirtual             uint64
		AvailableVirtual         uint64
		AvailableExtendedVirtual uint64
	}
	status.Length = uint32(unsafe.Sizeof(status))
	result, _, _ := windows.NewLazySystemDLL("kernel32.dll").NewProc("GlobalMemoryStatusEx").Call(uintptr(unsafe.Pointer(&status)))
	if result == 0 {
		return MemoryCapacity{}
	}
	return MemoryCapacity{Total: status.TotalPhysical, Available: status.AvailablePhysical, AvailableKnown: true}
}
