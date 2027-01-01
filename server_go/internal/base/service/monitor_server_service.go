package service

import (
	"bufio"
	"context"
	"fmt"
	"math"
	"net"
	"os"
	"runtime"
	"strconv"
	"strings"
	"time"

	"server_go/internal/base/dto"
)

// ========== Server Info ==========

func (s *MonitorService) GetServerInfo() dto.ServerInfo {
	disks := s.getDiskInfo()
	if disks == nil {
		disks = []dto.DiskInfo{}
	}
	return dto.ServerInfo{
		Cpu:      s.getCpuInfo(),
		Mem:      s.getMemInfo(),
		Sys:      s.getSysInfo(),
		SysFiles: disks,
		Node:     s.getGoRuntime(),
	}
}

// getCpuInfo 获取 CPU 信息（对齐 NestJS: 容器内优先 cgroup 配额视角, 降级整机; 含 used/sys/free 使用率）
func (s *MonitorService) getCpuInfo() dto.CpuInfo {
	brand := readCpuBrand()
	if cores, used, sys, ok := readCgroupCpuUsage(); ok {
		// 保留 1 位小数, 对齐 NestJS 真值源(Math.round(quotaCores*10)/10); 整数化会把 0.5/1.5 核误判为 1/2
		cores = math.Round(cores*10) / 10
		return dto.CpuInfo{
			Brand:         brand,
			CpuNum:        cores,
			PhysicalCores: cores,
			Used:          fmt.Sprintf("%.2f", used),
			Sys:           fmt.Sprintf("%.2f", sys),
			Free:          fmt.Sprintf("%.2f", math.Max(0, 100-used-sys)),
			Scope:         "container",
		}
	}
	user, sys, idle := readCpuUsagePercent()
	// 对齐 NestJS: cpuNum=逻辑核(线程), physicalCores=物理核; 超线程机器二者不同, 不能都用 NumCPU
	return dto.CpuInfo{
		Brand:         brand,
		CpuNum:        float64(runtime.NumCPU()),
		PhysicalCores: float64(readPhysicalCores()),
		Used:          fmt.Sprintf("%.2f", user),
		Sys:           fmt.Sprintf("%.2f", sys),
		Free:          fmt.Sprintf("%.2f", idle),
		Scope:         "host",
	}
}

// getMemInfo 获取内存信息（容器内优先 cgroup, 降级整机 /proc/meminfo）
func (s *MonitorService) getMemInfo() dto.MemInfo {
	toGB := func(bytes uint64) string {
		return fmt.Sprintf("%.2f", float64(bytes)/(1024*1024*1024))
	}

	if used, limit, ok := readCgroupMemory(); ok {
		var usage float64
		if limit > 0 {
			usage = float64(used) / float64(limit) * 100
		}
		var free uint64
		if limit > used {
			free = limit - used
		}
		return dto.MemInfo{
			Total: toGB(limit),
			Used:  toGB(used),
			Free:  toGB(free),
			Usage: fmt.Sprintf("%.2f", usage),
			Scope: "container",
		}
	}

	// 从 /proc/meminfo 读取系统内存
	total, free, available := readProcMeminfo()
	used := total - available
	var usage float64
	if total > 0 {
		usage = float64(used) / float64(total) * 100
	}

	return dto.MemInfo{
		Total: toGB(total),
		Used:  toGB(used),
		Free:  toGB(free),
		Usage: fmt.Sprintf("%.2f", usage),
		Scope: "host",
	}
}

// getSysInfo 获取系统信息
func (s *MonitorService) getSysInfo() dto.SysInfo {
	hostname, _ := os.Hostname()
	ip := getLocalIP()
	return dto.SysInfo{
		ComputerName: hostname,
		OsName:       runtime.GOOS,
		ComputerIp:   ip,
		OsArch:       runtime.GOARCH,
	}
}

// getDiskInfo 获取磁盘信息（平台特定实现在 monitor_service_*.go）

// getGoRuntime 获取 Go 运行时信息
func (s *MonitorService) getGoRuntime() dto.GoRuntimeInfo {
	uptimeSecs := time.Since(s.startTime).Seconds()
	days := int(uptimeSecs) / 86400
	hours := (int(uptimeSecs) % 86400) / 3600
	minutes := (int(uptimeSecs) % 3600) / 60

	cwd, _ := os.Getwd()
	loadAvg := readLoadAvg()

	return dto.GoRuntimeInfo{
		Version: runtime.Version(),
		Uptime:  fmt.Sprintf("%d天%d小时%d分钟", days, hours, minutes),
		Cwd:     cwd,
		NumGR:   runtime.NumGoroutine(),
		LoadAvg: loadAvg,
	}
}

// ========== MySQL Status ==========

func (s *MonitorService) getMysqlStatus() dto.MysqlStatus {
	ctx := context.Background()
	_ = ctx

	result := dto.MysqlStatus{}

	// 版本
	var versionRow struct{ Version string }
	if err := s.DB.Raw("SELECT VERSION() as version").Scan(&versionRow).Error; err != nil {
		monLog.Warnw("获取 MySQL 版本失败", "error", err)
	} else {
		result.Version = versionRow.Version
	}

	// 批量查询状态变量
	type StatusRow struct {
		VariableName string `gorm:"column:Variable_name"`
		Value        string `gorm:"column:Value"`
	}
	var statusRows []StatusRow
	if err := s.DB.Raw("SHOW GLOBAL STATUS WHERE Variable_name IN ('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')").Scan(&statusRows).Error; err != nil {
		monLog.Warnw("获取 MySQL 状态变量失败", "error", err)
	} else {
		for _, row := range statusRows {
			val, _ := strconv.Atoi(row.Value)
			switch row.VariableName {
			case "Uptime":
				result.UptimeSeconds = val
				d := val / 86400
				h := (val % 86400) / 3600
				m := (val % 3600) / 60
				result.Uptime = fmt.Sprintf("%d天%d小时%d分钟", d, h, m)
			case "Threads_connected":
				result.Connections = val
			case "Threads_running":
				result.ThreadsRunning = val
			case "Questions":
				result.Queries = val
			case "Slow_queries":
				result.SlowQueries = val
			}
		}
	}

	// 最大连接数
	var maxConnRow StatusRow
	if err := s.DB.Raw("SHOW VARIABLES LIKE 'max_connections'").Scan(&maxConnRow).Error; err != nil {
		monLog.Warnw("获取 MySQL 最大连接数失败", "error", err)
	} else {
		result.MaxConnections, _ = strconv.Atoi(maxConnRow.Value)
	}

	// 表数量
	var tableCount int
	if err := s.DB.Raw("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()").Scan(&tableCount).Error; err != nil {
		monLog.Warnw("获取 MySQL 表数量失败", "error", err)
	} else {
		result.TableCount = tableCount
	}

	return result
}

// ========== Redis Info ==========

func (s *MonitorService) getRedisInfo() dto.RedisInfo {
	ctx := context.Background()
	result := dto.RedisInfo{}

	// DBSIZE
	dbSize, err := s.Redis.DBSize(ctx).Result()
	if err != nil {
		monLog.Warnw("获取 Redis DBSIZE 失败", "error", err)
	}
	result.DbSize = dbSize

	// INFO
	infoStr, err := s.Redis.Info(ctx).Result()
	if err != nil {
		monLog.Warnw("获取 Redis INFO 失败", "error", err)
		return result
	}

	infoMap := parseRedisInfo(infoStr)

	hits := 0
	if infoMap["keyspace_hits"] != "" {
		parsedHits, err := strconv.Atoi(infoMap["keyspace_hits"])
		if err != nil {
			monLog.Warnw("解析 Redis keyspace_hits 失败", "error", err)
			return result
		}
		hits = parsedHits
	}
	misses := 0
	if infoMap["keyspace_misses"] != "" {
		parsedMisses, err := strconv.Atoi(infoMap["keyspace_misses"])
		if err != nil {
			monLog.Warnw("解析 Redis keyspace_misses 失败", "error", err)
			return result
		}
		misses = parsedMisses
	}
	result.CommandStats = []dto.RedisCommandStat{
		{Name: "命中成功", Value: hits},
		{Name: "命中失败", Value: misses},
	}

	maxMem := infoMap["maxmemory_human"]
	if maxMem == "" {
		maxMem = "0B"
	}

	result.Info = dto.RedisInfoDetail{
		RedisVersion:            infoMap["redis_version"],
		RedisMode:               infoMap["redis_mode"],
		TcpPort:                 infoMap["tcp_port"],
		ConnectedClients:        infoMap["connected_clients"],
		UptimeInDays:            infoMap["uptime_in_days"],
		UsedMemoryHuman:         infoMap["used_memory_human"],
		UsedCpuUserChildren:     infoMap["used_cpu_user_children"],
		MaxmemoryHuman:          maxMem,
		AofEnabled:              infoMap["aof_enabled"],
		RdbLastBgsaveStatus:     infoMap["rdb_last_bgsave_status"],
		InstantaneousInputKbps:  infoMap["instantaneous_input_kbps"],
		InstantaneousOutputKbps: infoMap["instantaneous_output_kbps"],
	}

	return result
}

func (s *MonitorService) GetRedisInfoPayload() map[string]interface{} {
	info := s.getRedisInfo()
	return map[string]interface{}{
		"dbSize":       info.DbSize,
		"commandStats": info.CommandStats,
		"info":         info.Info,
	}
}


// ========== 辅助函数 ==========

func appendCapped[T any](source []T, value T) []T {
	const maxSamples = 180
	source = append(source, value)
	if len(source) > maxSamples {
		source = source[len(source)-maxSamples:]
	}
	return source
}

// readProcessCPUUsageMicros 和 readProcessRSSBytes 平台特定实现在 monitor_service_*.go

func maxPauseNs(values []uint64) uint64 {
	var max uint64
	for _, value := range values {
		if value > max {
			max = value
		}
	}
	return max
}

func mathRound(value float64, precision int) float64 {
	factor := math.Pow10(precision)
	return math.Round(value*factor) / factor
}

// readCpuBrand 从 /proc/cpuinfo 读取 CPU 型号
func readCpuBrand() string {
	f, err := os.Open("/proc/cpuinfo")
	if err != nil {
		return "Unknown"
	}
	defer f.Close()

	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		line := scanner.Text()
		if strings.HasPrefix(line, "model name") {
			parts := strings.SplitN(line, ":", 2)
			if len(parts) == 2 {
				return strings.TrimSpace(parts[1])
			}
		}
	}
	return "Unknown"
}

// readPhysicalCores 从 /proc/cpuinfo 按 (physical id, core id) 去重统计物理核数; 无拓扑信息(VM/ARM)或非 Linux 退回逻辑核数
func readPhysicalCores() int {
	f, err := os.Open("/proc/cpuinfo")
	if err != nil {
		return runtime.NumCPU()
	}
	defer f.Close()

	seen := map[string]bool{}
	var physicalID, coreID string
	flush := func() {
		if physicalID != "" && coreID != "" {
			seen[physicalID+":"+coreID] = true
		}
		physicalID, coreID = "", ""
	}
	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		line := scanner.Text()
		if strings.TrimSpace(line) == "" {
			flush()
			continue
		}
		if strings.HasPrefix(line, "physical id") {
			if parts := strings.SplitN(line, ":", 2); len(parts) == 2 {
				physicalID = strings.TrimSpace(parts[1])
			}
		} else if strings.HasPrefix(line, "core id") {
			if parts := strings.SplitN(line, ":", 2); len(parts) == 2 {
				coreID = strings.TrimSpace(parts[1])
			}
		}
	}
	flush()
	if len(seen) == 0 {
		return runtime.NumCPU()
	}
	return len(seen)
}

// readProcMeminfo 从 /proc/meminfo 读取系统内存
func readProcMeminfo() (total, free, available uint64) {
	f, err := os.Open("/proc/meminfo")
	if err != nil {
		return 0, 0, 0
	}
	defer f.Close()

	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		line := scanner.Text()
		fields := strings.Fields(line)
		if len(fields) < 2 {
			continue
		}
		val, _ := strconv.ParseUint(fields[1], 10, 64)
		val *= 1024 // /proc/meminfo 单位是 kB
		switch fields[0] {
		case "MemTotal:":
			total = val
		case "MemFree:":
			free = val
		case "MemAvailable:":
			available = val
		}
	}
	return
}

// readLoadAvg 从 /proc/loadavg 读取负载
func readLoadAvg() []float64 {
	data, err := os.ReadFile("/proc/loadavg")
	if err != nil {
		return []float64{0, 0, 0}
	}
	fields := strings.Fields(string(data))
	if len(fields) < 3 {
		return []float64{0, 0, 0}
	}
	result := make([]float64, 3)
	for i := 0; i < 3; i++ {
		result[i], _ = strconv.ParseFloat(fields[i], 64)
	}
	return result
}

// getLocalIP 获取本机 IP（跳过 loopback 和 link-local）
func getLocalIP() string {
	addrs, err := net.InterfaceAddrs()
	if err != nil {
		return "127.0.0.1"
	}
	var fallback string
	for _, addr := range addrs {
		ipNet, ok := addr.(*net.IPNet)
		if !ok || ipNet.IP.IsLoopback() || ipNet.IP.To4() == nil {
			continue
		}
		if ipNet.IP.IsLinkLocalUnicast() {
			if fallback == "" {
				fallback = ipNet.IP.String()
			}
			continue
		}
		return ipNet.IP.String()
	}
	if fallback != "" {
		return fallback
	}
	return "127.0.0.1"
}

// readCpuUsagePercent 通过两次读 /proc/stat 计算 CPU 使用率百分比
func readCpuUsagePercent() (user, sys, idle float64) {
	read := func() (userT, systemT, idleT, totalT uint64) {
		data, err := os.ReadFile("/proc/stat")
		if err != nil {
			return 0, 0, 0, 1
		}
		line := strings.SplitN(string(data), "\n", 2)[0]
		fields := strings.Fields(line)
		if len(fields) < 5 || fields[0] != "cpu" {
			return 0, 0, 0, 1
		}
		vals := make([]uint64, len(fields)-1)
		for i := 1; i < len(fields); i++ {
			vals[i-1], _ = strconv.ParseUint(fields[i], 10, 64)
		}
		// user=0, nice=1, system=2, idle=3, iowait=4, ...
		for _, v := range vals {
			totalT += v
		}
		userT = vals[0] + vals[1]
		systemT = vals[2]
		idleT = vals[3]
		if len(vals) > 4 {
			idleT += vals[4]
		}
		return
	}
	u1, s1, i1, t1 := read()
	time.Sleep(200 * time.Millisecond)
	u2, s2, i2, t2 := read()
	dt := float64(t2 - t1)
	if dt == 0 {
		return 0, 0, 100
	}
	user = float64(u2-u1) / dt * 100
	sys = float64(s2-s1) / dt * 100
	idle = float64(i2-i1) / dt * 100
	return
}

// readCgroupMemory 读 cgroup v2 内存(used 扣可回收缓存, 与 docker stats 口径对齐); 非容器/无限制/非 Linux 返回 ok=false
func readCgroupMemory() (used, limit uint64, ok bool) {
	maxRaw, err := os.ReadFile("/sys/fs/cgroup/memory.max")
	if err != nil {
		return 0, 0, false
	}
	maxStr := strings.TrimSpace(string(maxRaw))
	if maxStr == "max" {
		return 0, 0, false
	}
	limit, err = strconv.ParseUint(maxStr, 10, 64)
	if err != nil || limit == 0 {
		return 0, 0, false
	}
	curRaw, err := os.ReadFile("/sys/fs/cgroup/memory.current")
	if err != nil {
		return 0, 0, false
	}
	current, err := strconv.ParseUint(strings.TrimSpace(string(curRaw)), 10, 64)
	if err != nil {
		return 0, 0, false
	}
	var inactiveFile uint64
	if statRaw, statErr := os.ReadFile("/sys/fs/cgroup/memory.stat"); statErr == nil {
		for _, line := range strings.Split(string(statRaw), "\n") {
			if strings.HasPrefix(line, "inactive_file ") {
				fields := strings.Fields(line)
				if len(fields) == 2 {
					inactiveFile, _ = strconv.ParseUint(fields[1], 10, 64)
				}
				break
			}
		}
	}
	if current > inactiveFile {
		used = current - inactiveFile
	}
	return used, limit, true
}

// readCgroupCpuQuota 读 cgroup v2 CPU 配额核数; cpu.max 不可读返回 ok=false(非容器/非 Linux 降级整机)
func readCgroupCpuQuota() (cores float64, ok bool) {
	raw, err := os.ReadFile("/sys/fs/cgroup/cpu.max")
	if err != nil {
		return 0, false
	}
	fields := strings.Fields(strings.TrimSpace(string(raw)))
	if len(fields) < 2 {
		return 0, false
	}
	if fields[0] == "max" {
		return float64(runtime.NumCPU()), true
	}
	quota, err1 := strconv.ParseFloat(fields[0], 64)
	period, err2 := strconv.ParseFloat(fields[1], 64)
	if err1 != nil || err2 != nil || period <= 0 {
		return 0, false
	}
	return quota / period, true
}

// readCgroupCpuStat 读 cgroup v2 累计 user/system CPU 时间(微秒)
func readCgroupCpuStat() (userUsec, systemUsec uint64, ok bool) {
	raw, err := os.ReadFile("/sys/fs/cgroup/cpu.stat")
	if err != nil {
		return 0, 0, false
	}
	var gotUser, gotSys bool
	for _, line := range strings.Split(string(raw), "\n") {
		fields := strings.Fields(line)
		if len(fields) != 2 {
			continue
		}
		switch fields[0] {
		case "user_usec":
			userUsec, _ = strconv.ParseUint(fields[1], 10, 64)
			gotUser = true
		case "system_usec":
			systemUsec, _ = strconv.ParseUint(fields[1], 10, 64)
			gotSys = true
		}
	}
	return userUsec, systemUsec, gotUser && gotSys
}

// readCgroupCpuUsage 两次采样 cgroup cpu.stat 算容器 CPU 使用率%; 非容器返回 ok=false
func readCgroupCpuUsage() (cores, used, sys float64, ok bool) {
	cores, ok = readCgroupCpuQuota()
	if !ok {
		return 0, 0, 0, false
	}
	u1, s1, ok1 := readCgroupCpuStat()
	if !ok1 {
		return 0, 0, 0, false
	}
	time.Sleep(200 * time.Millisecond)
	u2, s2, ok2 := readCgroupCpuStat()
	if !ok2 {
		return 0, 0, 0, false
	}
	// 200ms 窗口内可用 CPU 微秒数 = 窗口微秒(200000) × 配额核数
	windowUsec := 200000.0 * cores
	if windowUsec <= 0 {
		return cores, 0, 0, true
	}
	used = math.Max(0, math.Min(100, float64(u2-u1)/windowUsec*100))
	sys = math.Max(0, math.Min(100, float64(s2-s1)/windowUsec*100))
	return cores, used, sys, true
}

// parseRedisInfo 解析 Redis INFO 输出为 map
func parseRedisInfo(info string) map[string]string {
	result := make(map[string]string)
	scanner := bufio.NewScanner(strings.NewReader(info))
	for scanner.Scan() {
		line := strings.TrimSpace(scanner.Text())
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		parts := strings.SplitN(line, ":", 2)
		if len(parts) == 2 {
			result[parts[0]] = parts[1]
		}
	}
	return result
}
