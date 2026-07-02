//go:build linux

package service

import (
	"bufio"
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
	"syscall"

	"server_go/internal/base/dto"
)

var realFsTypes = map[string]bool{
	"ext4": true, "ext3": true, "ext2": true, "xfs": true, "btrfs": true,
	"ntfs": true, "vfat": true, "fat32": true, "apfs": true, "hfs": true,
	"hfsplus": true, "zfs": true, "ufs": true, "jfs": true, "reiserfs": true,
	"f2fs": true, "exfat": true,
}

// /proc/mounts 对挂载点/设备里的特殊字符做八进制转义（空格=\040 制表=\011 换行=\012 反斜杠=\134），还原成真实路径才能 stat
func unescapeMountField(s string) string {
	if !strings.Contains(s, `\`) {
		return s
	}
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] == '\\' && i+3 < len(s) {
			c0, c1, c2 := s[i+1], s[i+2], s[i+3]
			if c0 >= '0' && c0 <= '7' && c1 >= '0' && c1 <= '7' && c2 >= '0' && c2 <= '7' {
				b.WriteByte((c0-'0')<<6 | (c1-'0')<<3 | (c2 - '0'))
				i += 3
				continue
			}
		}
		b.WriteByte(s[i])
	}
	return b.String()
}

func (s *MonitorService) getDiskInfo() []dto.DiskInfo {
	f, err := os.Open("/proc/mounts")
	if err != nil {
		monLog.Warnw("读取 /proc/mounts 失败", "error", err)
		return nil
	}
	defer f.Close()

	toGB := func(b uint64) string {
		return fmt.Sprintf("%.2f", float64(b)/(1024*1024*1024))
	}
	// /proc/mounts 顺序不保证主挂载点在前，同一块盘可能 bind 到多处；按设备聚合，每盘取最贴近根的挂载点（段数最少，再按字典序）
	mountDepth := func(p string) int {
		depth := 0
		for seg := range strings.SplitSeq(p, "/") {
			if seg != "" {
				depth++
			}
		}
		return depth
	}
	preferMount := func(a, b string) bool {
		depthA, depthB := mountDepth(a), mountDepth(b)
		if depthA != depthB {
			return depthA < depthB
		}
		return a < b
	}

	type devMount struct {
		mountPoint string
		fsType     string
	}
	best := map[string]devMount{}
	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		fields := strings.Fields(scanner.Text())
		if len(fields) < 3 {
			continue
		}
		device := unescapeMountField(fields[0])
		mountPoint := unescapeMountField(fields[1])
		fsType := fields[2]

		if !realFsTypes[strings.ToLower(fsType)] {
			continue
		}
		// 单文件 bind mount（挂载点是文件而非目录）不是真实磁盘，排除
		if info, statErr := os.Stat(mountPoint); statErr != nil || !info.IsDir() {
			continue
		}
		if prev, ok := best[device]; !ok || preferMount(mountPoint, prev.mountPoint) {
			best[device] = devMount{mountPoint: mountPoint, fsType: fsType}
		}
	}
	if err := scanner.Err(); err != nil {
		monLog.Warnw("扫描 /proc/mounts 失败", "error", err)
	}

	devices := make([]string, 0, len(best))
	for device := range best {
		devices = append(devices, device)
	}
	sort.Strings(devices)

	var disks []dto.DiskInfo
	for _, device := range devices {
		m := best[device]
		var stat syscall.Statfs_t
		if err := syscall.Statfs(m.mountPoint, &stat); err != nil {
			continue
		}

		totalBytes := stat.Blocks * uint64(stat.Bsize)
		freeBytes := stat.Bfree * uint64(stat.Bsize)
		usedBytes := totalBytes - freeBytes
		var usage float64
		if totalBytes > 0 {
			usage = float64(usedBytes) / float64(totalBytes) * 100
		}

		disks = append(disks, dto.DiskInfo{
			DirName:     device,
			SysTypeName: m.fsType,
			TypeName:    m.mountPoint,
			Total:       toGB(totalBytes),
			Free:        toGB(freeBytes),
			Used:        toGB(usedBytes),
			Usage:       fmt.Sprintf("%.2f", usage),
		})
	}

	if len(disks) == 0 {
		var stat syscall.Statfs_t
		if err := syscall.Statfs("/", &stat); err == nil {
			totalBytes := stat.Blocks * uint64(stat.Bsize)
			freeBytes := stat.Bfree * uint64(stat.Bsize)
			usedBytes := totalBytes - freeBytes
			var usage float64
			if totalBytes > 0 {
				usage = float64(usedBytes) / float64(totalBytes) * 100
			}
			disks = append(disks, dto.DiskInfo{
				DirName:     "/",
				SysTypeName: "rootfs",
				TypeName:    "/",
				Total:       toGB(totalBytes),
				Free:        toGB(freeBytes),
				Used:        toGB(usedBytes),
				Usage:       fmt.Sprintf("%.2f", usage),
			})
		}
	}

	return disks
}

func readProcessCPUUsageMicros() int64 {
	var usage syscall.Rusage
	if err := syscall.Getrusage(syscall.RUSAGE_SELF, &usage); err != nil {
		return 0
	}
	return usage.Utime.Sec*1_000_000 + int64(usage.Utime.Usec) + usage.Stime.Sec*1_000_000 + int64(usage.Stime.Usec)
}

func readProcessRSSBytes() uint64 {
	data, err := os.ReadFile("/proc/self/status")
	if err != nil {
		return 0
	}
	for _, line := range strings.Split(string(data), "\n") {
		if !strings.HasPrefix(line, "VmRSS:") {
			continue
		}
		fields := strings.Fields(line)
		if len(fields) < 2 {
			continue
		}
		value, parseErr := strconv.ParseUint(fields[1], 10, 64)
		if parseErr == nil {
			return value * 1024
		}
	}
	return 0
}
