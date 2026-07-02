//go:build windows

package service

import (
	"fmt"
	"runtime"
	"unsafe"

	"golang.org/x/sys/windows"

	"server_go/internal/base/dto"
)

func (s *MonitorService) getDiskInfo() []dto.DiskInfo {
	kernel32 := windows.NewLazySystemDLL("kernel32.dll")
	getDiskFreeSpaceEx := kernel32.NewProc("GetDiskFreeSpaceExW")
	getLogicalDrives := kernel32.NewProc("GetLogicalDrives")

	bitmask, _, _ := getLogicalDrives.Call()
	if bitmask == 0 {
		return []dto.DiskInfo{}
	}

	toGB := func(b uint64) string {
		return fmt.Sprintf("%.2f", float64(b)/(1024*1024*1024))
	}

	var disks []dto.DiskInfo
	for i := 0; i < 26; i++ {
		if bitmask&(1<<uint(i)) == 0 {
			continue
		}
		drive := string(rune('A'+i)) + ":\\"
		root, _ := windows.UTF16PtrFromString(drive)

		var freeBytesAvailable, totalBytes, totalFreeBytes uint64
		ret, _, _ := getDiskFreeSpaceEx.Call(
			uintptr(unsafe.Pointer(root)),
			uintptr(unsafe.Pointer(&freeBytesAvailable)),
			uintptr(unsafe.Pointer(&totalBytes)),
			uintptr(unsafe.Pointer(&totalFreeBytes)),
		)
		if ret == 0 || totalBytes == 0 {
			continue
		}

		usedBytes := totalBytes - totalFreeBytes
		usage := float64(usedBytes) / float64(totalBytes) * 100

		disks = append(disks, dto.DiskInfo{
			DirName:     drive,
			SysTypeName: "NTFS",
			TypeName:    drive,
			Total:       toGB(totalBytes),
			Free:        toGB(totalFreeBytes),
			Used:        toGB(usedBytes),
			Usage:       fmt.Sprintf("%.2f", usage),
		})
	}

	if len(disks) == 0 {
		return []dto.DiskInfo{}
	}
	return disks
}

func readProcessCPUUsageMicros() int64 {
	handle := windows.CurrentProcess()
	var creationTime, exitTime, kernelTime, userTime windows.Filetime
	err := windows.GetProcessTimes(handle, &creationTime, &exitTime, &kernelTime, &userTime)
	if err != nil {
		return 0
	}
	// Filetime 单位是 100ns，转换为微秒
	kernel := int64(kernelTime.HighDateTime)<<32 | int64(kernelTime.LowDateTime)
	user := int64(userTime.HighDateTime)<<32 | int64(userTime.LowDateTime)
	return (kernel + user) / 10
}

func readProcessRSSBytes() uint64 {
	var memStats runtime.MemStats
	runtime.ReadMemStats(&memStats)
	return memStats.Sys
}
