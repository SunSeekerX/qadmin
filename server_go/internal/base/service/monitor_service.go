package service

import (
	"bufio"
	"context"
	"database/sql"
	"encoding/json"
	"fmt"
	"math"
	"net"
	"os"
	"runtime"
	"runtime/debug"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	_ "github.com/ClickHouse/clickhouse-go/v2"
	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/internal/base/dto"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
)

var monLog = logger.Named("MonitorService")

// MonitorService 系统监控服务
type MonitorService struct {
	GoMemory      *GoMemoryService
	profileCancel context.CancelFunc
	DB            *gorm.DB
	Redis         *redis.Client
	// ClickHouse 弱依赖连接(惰性建连, 仅用于 dashboard 概览); DSN 为空或查询失败时概览降级 connected:false
	chDB *sql.DB
	// 进程启动时间，用于计算 uptime
	startTime time.Time
	workerID  string
	hostname  string
	processID int

	trendMu            sync.RWMutex
	eventLoopHistory   []dto.WorkerEventLoopSample
	memoryHistory      []dto.WorkerMemorySample
	mysqlPoolHistory   []dto.WorkerMysqlPoolSample
	lastCPUUsageMicros int64
	lastCPUTime        time.Time
	schedLatMu         sync.Mutex
	schedLatBuf        [100]int64
	schedLatIdx        int
	schedLatLen        int
	lastNumGC          uint32
	cpuPctMu           sync.Mutex
	cpuPct             float64 // 最近一次采样的进程 CPU 占用%，供 governor 读取

	// 本地 slots 快照提供者（由业务层 WorkerSnapshotService 注入）
	localSlotsProvider func() map[string]interface{}
}

func NewMonitorService(db *gorm.DB, rds *redis.Client, chDSN string) *MonitorService {
	hostname, _ := os.Hostname()
	service := &MonitorService{
		DB: db, Redis: rds, startTime: time.Now(),
		workerID:           fmt.Sprintf("%d_go", os.Getpid()),
		hostname:           hostname,
		processID:          os.Getpid(),
		lastCPUUsageMicros: readProcessCPUUsageMicros(),
		lastCPUTime:        time.Now(),
	}
	service.initClickHouse(chDSN)
	service.startProfileBus()
	service.GoMemory = NewGoMemoryService(db, rds)
	service.registerWorker()
	service.recordWorkerSample()
	go service.scheduleLatencyProbe()
	go service.startWorkerSampler()
	return service
}

// initClickHouse 打开 ClickHouse 弱依赖连接(惰性建连, DSN 为空则跳过, 概览降级 connected:false)
func (s *MonitorService) initClickHouse(dsn string) {
	if dsn == "" {
		return
	}
	chDB, err := sql.Open("clickhouse", dsn)
	if err != nil {
		monLog.Warnw("ClickHouse 连接打开失败", "error", err)
		return
	}
	chDB.SetMaxOpenConns(2)
	chDB.SetMaxIdleConns(1)
	chDB.SetConnMaxLifetime(time.Hour)
	s.chDB = chDB
}

func (s *MonitorService) ClickHouseDB() *sql.DB { return s.chDB }

// ========== Dashboard 聚合 ==========

func (s *MonitorService) GetDashboard() dto.DashboardData {
	serverInfo := s.GetServerInfo()
	mysqlStatus := s.getMysqlStatus()
	redisInfo := s.getRedisInfo()
	clickhouseOverview := s.getClickhouseOverview()
	processInfo := s.getProcessInfo()
	return dto.DashboardData{
		Server:     serverInfo,
		Mysql:      mysqlStatus,
		Redis:      redisInfo,
		Clickhouse: clickhouseOverview,
		Process:    processInfo,
	}
}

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

// ========== ClickHouse Overview ==========

// getClickhouseOverview CH 弱依赖, 不可用时返回 connected:false 不报错(不阻塞 dashboard 其他卡片)
func (s *MonitorService) getClickhouseOverview() dto.ClickhouseOverview {
	empty := dto.ClickhouseOverview{Connected: false, TopTables: []dto.ChTopTable{}}
	if s.chDB == nil {
		return empty
	}
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()

	var version, uptimeStr, database string
	if err := s.chDB.QueryRowContext(ctx, `SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db`).Scan(&version, &uptimeStr, &database); err != nil {
		monLog.Warnw("获取 ClickHouse 概览失败", "error", err)
		return empty
	}

	rows, err := s.chDB.QueryContext(ctx, `
		SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
		FROM system.parts
		WHERE database = currentDatabase() AND active = 1
		GROUP BY table
		ORDER BY bytes DESC
	`)
	if err != nil {
		monLog.Warnw("获取 ClickHouse 表统计失败", "error", err)
		return empty
	}
	defer rows.Close()

	var totalRows, totalBytes int64
	tableCount := 0
	topTables := []dto.ChTopTable{}
	for rows.Next() {
		var tableName string
		var r, b uint64
		if err := rows.Scan(&tableName, &r, &b); err != nil {
			monLog.Warnw("扫描 ClickHouse 表统计失败", "error", err)
			continue
		}
		totalRows += int64(r)
		totalBytes += int64(b)
		tableCount++
		if len(topTables) < 5 {
			topTables = append(topTables, dto.ChTopTable{TableName: tableName, Rows: int64(r), Bytes: int64(b)})
		}
	}

	uptimeSeconds, _ := strconv.ParseInt(uptimeStr, 10, 64)
	days := uptimeSeconds / 86400
	hours := (uptimeSeconds % 86400) / 3600
	minutes := (uptimeSeconds % 3600) / 60

	return dto.ClickhouseOverview{
		Connected:  true,
		Version:    version,
		Database:   database,
		Uptime:     fmt.Sprintf("%d天%d小时%d分钟", days, hours, minutes),
		TableCount: tableCount,
		TotalRows:  totalRows,
		TotalBytes: totalBytes,
		TopTables:  topTables,
	}
}

// ========== Process Info ==========

func (s *MonitorService) getProcessInfo() dto.ProcessInfo {
	var m runtime.MemStats
	runtime.ReadMemStats(&m)

	return dto.ProcessInfo{
		MemoryRSS:    m.Sys,
		HeapUsed:     m.HeapAlloc,
		HeapTotal:    m.HeapSys,
		HeapSys:      m.Sys,
		NumGoroutine: runtime.NumGoroutine(),
		NumGC:        m.NumGC,
		GCPauseTotal: m.PauseTotalNs,
		Uptime:       int(time.Since(s.startTime).Seconds()),
	}
}

// ========== 资源监控 ==========

// tableStatusRow SHOW TABLE STATUS 部分列（Rows/Data_length 对视图/部分引擎可能为 NULL）
type tableStatusRow struct {
	Name        string `gorm:"column:Name"`
	Rows        *int64 `gorm:"column:Rows"`
	DataLength  *int64 `gorm:"column:Data_length"`
	IndexLength *int64 `gorm:"column:Index_length"`
}

// tableSizeSnapshotRow sys_table_size_snapshot 写入行
type tableSizeSnapshotRow struct {
	SnapshotAt  time.Time `gorm:"column:snapshot_at"`
	TableName   string    `gorm:"column:table_name"`
	TableRows   int64     `gorm:"column:table_rows"`
	DataSizeMb  string    `gorm:"column:data_size_mb"`
	IndexSizeMb string    `gorm:"column:index_size_mb"`
}

// CollectTableSizes 采集各表大小快照（对齐 NestJS MonResourceMonitorService._collectTableSizes，cron 调用）
func (s *MonitorService) CollectTableSizes() error {
	var rows []tableStatusRow
	if err := s.DB.Raw("SHOW TABLE STATUS").Scan(&rows).Error; err != nil {
		return err
	}
	now := time.Now().UTC()
	snaps := make([]tableSizeSnapshotRow, 0, len(rows))
	for _, r := range rows {
		var tr, dl, il int64
		if r.Rows != nil {
			tr = *r.Rows
		}
		if r.DataLength != nil {
			dl = *r.DataLength
		}
		if r.IndexLength != nil {
			il = *r.IndexLength
		}
		snaps = append(snaps, tableSizeSnapshotRow{
			SnapshotAt:  now,
			TableName:   r.Name,
			TableRows:   tr,
			DataSizeMb:  fmt.Sprintf("%.2f", float64(dl)/1024/1024),
			IndexSizeMb: fmt.Sprintf("%.2f", float64(il)/1024/1024),
		})
	}
	if len(snaps) > 0 {
		if err := s.DB.Table("sys_table_size_snapshot").Create(&snaps).Error; err != nil {
			return err
		}
	}
	// 清理 30 天前快照（对齐 NestJS）
	if err := s.DB.Exec("DELETE FROM sys_table_size_snapshot WHERE snapshot_at < ?", now.Add(-30*24*time.Hour)).Error; err != nil {
		return err
	}
	monLog.Debugf("[Monitor] 采集表大小快照 count=%d", len(snaps))
	return nil
}

// CollectRedisMemory 采集 Redis 内存快照（对齐 NestJS MonResourceMonitorService._collectRedisMemory，cron 调用）
func (s *MonitorService) CollectRedisMemory() error {
	_, err := s.sampleRedisMemorySnapshot()
	return err
}

func (s *MonitorService) GetLatestTableSizes() []map[string]interface{} {
	var snapshotAt *time.Time
	if err := s.DB.Raw("SELECT MAX(snapshot_at) AS snapshotAt FROM sys_table_size_snapshot").Scan(&snapshotAt).Error; err == nil && snapshotAt != nil {
		var snapshots []dto.ResourceTableSize
		if err := s.DB.Raw(`
			SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
			       data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
			FROM sys_table_size_snapshot
			WHERE snapshot_at = ?
			ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC
		`, *snapshotAt).Scan(&snapshots).Error; err == nil && len(snapshots) > 0 {
			result := make([]map[string]interface{}, 0, len(snapshots))
			for _, row := range snapshots {
				result = append(result, map[string]interface{}{
					"snapshotAt":  row.SnapshotAt,
					"tableName":   row.TableName,
					"tableRows":   row.TableRows,
					"dataSizeMb":  row.DataSizeMb,
					"indexSizeMb": row.IndexSizeMb,
				})
			}
			return result
		}
	} else if err != nil {
		logger.L.Errorf("[Monitor] 查询最新表大小快照时间失败: %v", err)
	}

	var tables []dto.TableInfo
	if err := s.DB.Raw(`
		SELECT
			TABLE_NAME as tableName,
			AUTO_INCREMENT as autoIncrement,
			UPDATE_TIME as updateTime,
			DATA_LENGTH as dataLength,
			INDEX_LENGTH as indexLength,
			ENGINE as engine,
			TABLE_ROWS as tableRows,
			TABLE_COMMENT as tableComment,
			CREATE_TIME as createTime
		FROM information_schema.TABLES
		WHERE TABLE_SCHEMA = DATABASE()
		ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC
	`).Scan(&tables).Error; err != nil {
		return []map[string]interface{}{}
	}

	result := make([]map[string]interface{}, 0, len(tables))
	for _, table := range tables {
		dataLen, _ := strconv.ParseFloat(table.DataLength, 64)
		indexLen, _ := strconv.ParseFloat(table.IndexLength, 64)
		result = append(result, map[string]interface{}{
			"tableName":   table.TableName,
			"tableRows":   strconv.FormatInt(table.TableRows, 10),
			"dataSizeMb":  fmt.Sprintf("%.2f", dataLen/(1024*1024)),
			"indexSizeMb": fmt.Sprintf("%.2f", indexLen/(1024*1024)),
		})
	}
	return result
}

func (s *MonitorService) GetTableSizeTrend(tableName string, days int) []dto.ResourceTableSize {
	if days < 1 {
		days = 7
	}
	cutoff := time.Now().Add(-time.Duration(days) * 24 * time.Hour)
	var snapshots []dto.ResourceTableSize
	if err := s.DB.Raw(`
		SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
		       data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
		FROM sys_table_size_snapshot
		WHERE table_name = ? AND snapshot_at > ?
		ORDER BY snapshot_at ASC
	`, tableName, cutoff).Scan(&snapshots).Error; err != nil {
		logger.L.Errorf("[Monitor] 查询表大小趋势失败 table=%s err=%v", tableName, err)
		return []dto.ResourceTableSize{}
	}
	return snapshots
}

func (s *MonitorService) sampleRedisMemorySnapshot() (*dto.RedisMemorySnapshot, error) {
	ctx := context.Background()
	info, err := s.Redis.Info(ctx, "memory").Result()
	if err != nil {
		return nil, err
	}
	dbSize, err := s.Redis.DBSize(ctx).Result()
	if err != nil {
		return nil, err
	}

	infoMap := parseRedisInfo(info)
	usedMemory := int64(0)
	if infoMap["used_memory"] != "" {
		parsedUsedMemory, err := strconv.ParseInt(infoMap["used_memory"], 10, 64)
		if err != nil {
			return nil, err
		}
		usedMemory = parsedUsedMemory
	}
	usedMemoryHuman := infoMap["used_memory_human"]
	if usedMemoryHuman == "" {
		usedMemoryHuman = "0B"
	}

	// 对齐 NestJS mon_resource_monitor：采样 2000、topKeys 取 50、prefixStats 取 30
	const sampleSize = 2000
	const topN = 50
	const prefixStatsTopN = 30

	var keySizes []dto.RedisTopKey
	prefixTotals := map[string]*dto.RedisPrefixStat{}
	var cursor uint64
	for len(keySizes) < sampleSize {
		keys, next, err := s.Redis.Scan(ctx, cursor, "*", 100).Result()
		if err != nil {
			return nil, err
		}
		cursor = next
		if len(keys) == 0 && cursor == 0 {
			break
		}
		remaining := sampleSize - len(keySizes)
		if len(keys) > remaining {
			keys = keys[:remaining]
		}
		pipe := s.Redis.Pipeline()
		for _, key := range keys {
			pipe.MemoryUsage(ctx, key)
			pipe.Type(ctx, key)
			pipe.TTL(ctx, key)
		}
		results, err := pipe.Exec(ctx)
		if err != nil && err != redis.Nil {
			return nil, err
		}
		for index, key := range keys {
			bytes, err := results[index*3].(*redis.IntCmd).Result()
			if err != nil && err != redis.Nil {
				logger.L.Errorf("[Monitor] redis memory usage failed key=%s err=%v", key, err)
			}
			keyType, err := results[index*3+1].(*redis.StatusCmd).Result()
			if err != nil && err != redis.Nil {
				logger.L.Errorf("[Monitor] redis type failed key=%s err=%v", key, err)
			}
			ttl, err := results[index*3+2].(*redis.DurationCmd).Result()
			if err != nil && err != redis.Nil {
				logger.L.Errorf("[Monitor] redis ttl failed key=%s err=%v", key, err)
			}
			ttlSeconds := int64(ttl / time.Second)
			if ttl < 0 {
				ttlSeconds = int64(ttl.Seconds())
			}
			entry := dto.RedisTopKey{Key: key, Bytes: bytes, Type: keyType, TTL: ttlSeconds}
			keySizes = append(keySizes, entry)

			parts := strings.Split(key, ":")
			prefix := parts[0]
			if len(parts) >= 2 {
				prefix = parts[0] + ":" + parts[1]
			}
			stat := prefixTotals[prefix]
			if stat == nil {
				stat = &dto.RedisPrefixStat{Prefix: prefix}
				prefixTotals[prefix] = stat
			}
			stat.Count++
			stat.TotalBytes += bytes
		}
		if cursor == 0 {
			break
		}
	}

	// SampledKeys 取过滤前的实际采样总数（对齐 NestJS sampledKeys=scanned）
	sampledCount := len(keySizes)
	sort.Slice(keySizes, func(i, j int) bool { return keySizes[i].Bytes > keySizes[j].Bytes })
	if len(keySizes) > topN {
		keySizes = keySizes[:topN]
	}

	prefixStats := make([]dto.RedisPrefixStat, 0, len(prefixTotals))
	for _, stat := range prefixTotals {
		prefixStats = append(prefixStats, *stat)
	}
	sort.Slice(prefixStats, func(i, j int) bool { return prefixStats[i].TotalBytes > prefixStats[j].TotalBytes })
	if len(prefixStats) > prefixStatsTopN {
		prefixStats = prefixStats[:prefixStatsTopN]
	}

	snapshot := &dto.RedisMemorySnapshot{
		SnapshotAt:      time.Now().UTC().Format(time.RFC3339),
		TotalKeys:       dbSize,
		UsedMemory:      usedMemory,
		UsedMemoryHuman: usedMemoryHuman,
		SampledKeys:     sampledCount,
		TopKeys:         keySizes,
		PrefixStats:     prefixStats,
	}

	raw, err := json.Marshal(snapshot)
	if err != nil {
		logger.L.Errorf("[Monitor] marshal redis memory snapshot failed: %v", err)
		return snapshot, nil
	}
	pipe := s.Redis.Pipeline()
	pipe.LPush(ctx, rediskey.SysMemSnapshot, raw)
	pipe.LTrim(ctx, rediskey.SysMemSnapshot, 0, rediskey.SysRedisKeyLimitsMemSnapshotMax-1)
	if _, err := pipe.Exec(ctx); err != nil {
		logger.L.Errorf("[Monitor] persist redis memory snapshot failed: %v", err)
	}
	return snapshot, nil
}

func (s *MonitorService) GetLatestRedisMemory() *dto.RedisMemorySnapshot {
	ctx := context.Background()
	if raw, err := s.Redis.LIndex(ctx, rediskey.SysMemSnapshot, 0).Result(); err == nil && raw != "" {
		var snapshot dto.RedisMemorySnapshot
		if err := json.Unmarshal([]byte(raw), &snapshot); err != nil {
			monLog.Warnw("解析 Redis 内存快照失败", "error", err)
		} else {
			return &snapshot
		}
	} else if err != nil && err != redis.Nil {
		monLog.Warnw("读取 Redis 内存快照失败", "error", err)
	}
	return nil
}

func (s *MonitorService) WarmRedisMemorySnapshot() {
	if s.GetLatestRedisMemory() == nil {
		if _, err := s.sampleRedisMemorySnapshot(); err != nil {
			monLog.Warnw("冷启动采集 Redis 内存快照失败", "error", err)
		}
	}
}

func (s *MonitorService) GetRedisMemoryHistory(limit int64) []dto.RedisMemorySnapshot {
	if limit < 1 {
		limit = 24
	}
	ctx := context.Background()
	items, err := s.Redis.LRange(ctx, rediskey.SysMemSnapshot, 0, limit-1).Result()
	if err != nil {
		if err != redis.Nil {
			monLog.Warnw("读取 Redis 内存历史失败", "error", err)
		}
		return []dto.RedisMemorySnapshot{}
	}
	if len(items) == 0 {
		return []dto.RedisMemorySnapshot{}
	}
	result := make([]dto.RedisMemorySnapshot, 0, len(items))
	for _, item := range items {
		var snapshot dto.RedisMemorySnapshot
		if err := json.Unmarshal([]byte(item), &snapshot); err != nil {
			monLog.Warnw("解析 Redis 内存历史项失败", "error", err)
			continue
		}
		snapshot.TopKeys = nil
		snapshot.PrefixStats = nil
		result = append(result, snapshot)
	}
	return result
}

// ========== Worker 监控 ==========

// registerWorker 注册当前 worker 到 Redis
func (s *MonitorService) registerWorker() {
	ctx := context.Background()
	info := map[string]interface{}{
		"lang":          "go",
		"pid":           s.processID,
		"hostname":      s.hostname,
		"startedAt":     s.startTime.UTC().Format(time.RFC3339),
		"lastHeartbeat": time.Now().UTC().Format(time.RFC3339),
	}
	infoJSON, err := json.Marshal(info)
	if err != nil {
		monLog.Warnw("Worker 注册序列化失败", "workerID", s.workerID, "error", err)
		return
	}
	if err := s.Redis.HSet(ctx, rediskey.Workers, s.workerID, string(infoJSON)).Err(); err != nil {
		monLog.Warnw("Worker 注册写 workers 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Set(ctx, rediskey.WorkerHeartbeat(s.workerID), "1", rediskey.TTLHeartbeat).Err(); err != nil {
		monLog.Warnw("Worker 注册写 heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	monLog.Infow("Worker 注册完成", "workerID", s.workerID)
}

// refreshHeartbeat 刷新心跳
func (s *MonitorService) refreshHeartbeat() {
	ctx := context.Background()
	if err := s.Redis.Set(ctx, rediskey.WorkerHeartbeat(s.workerID), "1", rediskey.TTLHeartbeat).Err(); err != nil {
		monLog.Warnw("刷新 worker heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	// 更新 lastHeartbeat
	info := map[string]interface{}{
		"lang":          "go",
		"pid":           s.processID,
		"hostname":      s.hostname,
		"startedAt":     s.startTime.UTC().Format(time.RFC3339),
		"lastHeartbeat": time.Now().UTC().Format(time.RFC3339),
	}
	infoJSON, err := json.Marshal(info)
	if err != nil {
		monLog.Warnw("刷新 worker 信息序列化失败", "workerID", s.workerID, "error", err)
		return
	}
	if err := s.Redis.HSet(ctx, rediskey.Workers, s.workerID, string(infoJSON)).Err(); err != nil {
		monLog.Warnw("刷新 worker 信息失败", "workerID", s.workerID, "error", err)
	}
}

// DeregisterWorker 注销当前 worker（shutdown 时调用）
func (s *MonitorService) DeregisterWorker() {
	s.GoMemory.Shutdown()
	if s.profileCancel != nil {
		s.profileCancel()
	}
	if s.chDB != nil {
		if err := s.chDB.Close(); err != nil {
			monLog.Warnw("关闭 ClickHouse 连接失败", "error", err)
		}
	}
	ctx := context.Background()
	if err := s.Redis.HDel(ctx, rediskey.Workers, s.workerID).Err(); err != nil {
		monLog.Warnw("Worker 注销删 workers 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerHeartbeat(s.workerID)).Err(); err != nil {
		monLog.Warnw("Worker 注销删 heartbeat 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "trends")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 trends 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "process")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 process 失败", "workerID", s.workerID, "error", err)
	}
	if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(s.workerID, "slots")).Err(); err != nil {
		monLog.Warnw("Worker 注销删 slots 失败", "workerID", s.workerID, "error", err)
	}
	monLog.Infow("Worker 注销完成", "workerID", s.workerID)
}

// GetAllWorkers 获取所有在线 worker（从 Redis 读取，跨进程/跨语言）
func (s *MonitorService) GetAllWorkers() []dto.WorkerInfoEntry {
	ctx := context.Background()
	all, err := s.Redis.HGetAll(ctx, rediskey.Workers).Result()
	if err != nil {
		monLog.Warnw("获取 workers 失败", "error", err)
		return []dto.WorkerInfoEntry{}
	}

	result := make([]dto.WorkerInfoEntry, 0, len(all))
	for workerID, infoJSON := range all {
		exists, err := s.Redis.Exists(ctx, rediskey.WorkerHeartbeat(workerID)).Result()
		if err != nil {
			monLog.Warnw("读取 worker 心跳失败", "workerId", workerID, "error", err)
			continue
		}
		if exists == 0 {
			// 惰性清理：心跳过期的 worker
			if err := s.Redis.HDel(ctx, rediskey.Workers, workerID).Err(); err != nil {
				monLog.Warnw("清理离线 worker 索引失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "trends")).Err(); err != nil {
				monLog.Warnw("清理离线 worker trends 失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "process")).Err(); err != nil {
				monLog.Warnw("清理离线 worker process 失败", "workerId", workerID, "error", err)
			}
			if err := s.Redis.Del(ctx, rediskey.WorkerSnapshot(workerID, "slots")).Err(); err != nil {
				monLog.Warnw("清理离线 worker slots 失败", "workerId", workerID, "error", err)
			}
			continue
		}

		var info map[string]interface{}
		if err := json.Unmarshal([]byte(infoJSON), &info); err != nil {
			monLog.Warnw("解析 worker 信息失败", "workerId", workerID, "error", err)
			continue
		}

		pid := 0
		if pidVal, ok := info["pid"].(float64); ok {
			pid = int(pidVal)
		}

		result = append(result, dto.WorkerInfoEntry{
			ID:            workerID,
			Lang:          fmt.Sprintf("%v", info["lang"]),
			PID:           pid,
			Hostname:      fmt.Sprintf("%v", info["hostname"]),
			StartedAt:     fmt.Sprintf("%v", info["startedAt"]),
			LastHeartbeat: fmt.Sprintf("%v", info["lastHeartbeat"]),
			IsOnline:      true,
		})
	}
	return result
}

// GetOnlineWorkerIDs 返回所有在线 worker 的 ID 列表
func (s *MonitorService) GetOnlineWorkerIDs() []string {
	workers := s.GetAllWorkers()
	ids := make([]string, 0, len(workers))
	for _, w := range workers {
		ids = append(ids, w.ID)
	}
	return ids
}

// GetWorkerID 返回当前 worker ID
func (s *MonitorService) GetWorkerID() string { return s.workerID }

func (s *MonitorService) GetAllWorkersPayload() []map[string]interface{} {
	workers := s.GetAllWorkers()
	result := make([]map[string]interface{}, 0, len(workers))
	for _, worker := range workers {
		result = append(result, map[string]interface{}{
			"id":        worker.ID,
			"lang":      worker.Lang,
			"pid":       worker.PID,
			"hostname":  worker.Hostname,
			"startedAt": worker.StartedAt,
		})
	}
	return result
}

func (s *MonitorService) startWorkerSampler() {
	ticker := time.NewTicker(10 * time.Second)
	defer ticker.Stop()
	for range ticker.C {
		s.refreshHeartbeat()
		s.recordWorkerSample()
	}
}

func (s *MonitorService) scheduleLatencyProbe() {
	var warnThrottleAt time.Time
	for {
		start := time.Now()
		runtime.Gosched()
		latency := time.Since(start).Microseconds()
		s.schedLatMu.Lock()
		s.schedLatBuf[s.schedLatIdx%len(s.schedLatBuf)] = latency
		s.schedLatIdx++
		if s.schedLatLen < len(s.schedLatBuf) {
			s.schedLatLen++
		}
		s.schedLatMu.Unlock()
		// 调度延迟 > 5ms 打 warn（节流 10s）
		if latency > 5000 && time.Since(warnThrottleAt) > 10*time.Second {
			warnThrottleAt = time.Now()
			monLog.Warnf("[PerfTracer:SchedLatency] latency=%dus (%.1fms)", latency, float64(latency)/1000.0)
		}
		time.Sleep(100 * time.Millisecond)
	}
}

func (s *MonitorService) getSchedLatencyPercentiles() (mean, p50, p99, max int) {
	s.schedLatMu.Lock()
	n := s.schedLatLen
	buf := make([]int64, n)
	if n == len(s.schedLatBuf) {
		for i := 0; i < n; i++ {
			buf[i] = s.schedLatBuf[(s.schedLatIdx+i)%n]
		}
	} else {
		copy(buf, s.schedLatBuf[:n])
	}
	s.schedLatMu.Unlock()
	if n == 0 {
		return 0, 0, 0, 0
	}
	sort.Slice(buf, func(i, j int) bool { return buf[i] < buf[j] })
	sum := int64(0)
	for _, value := range buf {
		sum += value
	}
	mean = int(float64(sum)/float64(n)/1000.0 + 0.5)
	p50 = int(float64(buf[int(float64(n-1)*0.50)])/1000.0 + 0.5)
	p99 = int(float64(buf[int(float64(n-1)*0.99)])/1000.0 + 0.5)
	max = int(float64(buf[n-1])/1000.0 + 0.5)
	return
}

// EventLoopP99Ms 返回最近调度延迟 P99（毫秒），实现 governor 的 SystemMetricsProvider
// Go 无事件循环，用 goroutine 调度延迟 P99 等价
func (s *MonitorService) EventLoopP99Ms() float64 {
	_, _, p99, _ := s.getSchedLatencyPercentiles()
	return float64(p99)
}

// ProcessCPUPercent 返回最近一次采样（10s worker sampler）的进程 CPU 占用%，实现 governor 的 SystemMetricsProvider
func (s *MonitorService) ProcessCPUPercent() float64 {
	s.cpuPctMu.Lock()
	defer s.cpuPctMu.Unlock()
	return s.cpuPct
}

func (s *MonitorService) GetRealtimeStats() map[string]interface{} {
	cpuStart := readProcessCPUUsageMicros()
	timerStart := time.Now()
	time.Sleep(time.Second)
	elapsedMs := time.Since(timerStart).Milliseconds()
	cpuEnd := readProcessCPUUsageMicros()

	cpuPercent := 0.0
	if elapsedMs > 0 {
		cpuPercent = float64(cpuEnd-cpuStart) / 1000 / float64(elapsedMs) * 100
	}

	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)

	return map[string]interface{}{
		"workerId":             s.workerID,
		"pid":                  s.processID,
		"uptimeSec":            int64(time.Since(s.startTime).Seconds()),
		"cpuPercent":           mathRound(cpuPercent, 1),
		"eventLoopUtilization": nil,
		"memory": map[string]uint64{
			"rss":       readProcessRSSBytes(),
			"heapUsed":  mem.HeapAlloc,
			"heapTotal": mem.HeapSys,
			"external":  mem.MSpanSys + mem.MCacheSys,
		},
	}
}

func (s *MonitorService) GetAiReport() map[string]interface{} {
	return map[string]interface{}{
		"generatedAt":  time.Now().UTC().Format(time.RFC3339),
		"realtime":     s.GetRealtimeStats(),
		"metrics":      s.getWorkerMetricSnapshot(),
		"slowQueries":  logger.SlowQueries.GetAll(),
		"redisSlowLog": []interface{}{},
		"hint":         "cpuPercent/eventLoopUtilization 异常时，NestJS 可继续用 cpu-profile?seconds=10 采样定位函数级热点；Go 当前仅提供 report/realtime。",
	}
}

func (s *MonitorService) recordWorkerSample() {
	// GC 暂停检测：检查自上次采样以来的所有新 GC 暂停
	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)
	// PauseNs[(n+255)%256] 存的是第 n 次 GC 的暂停时间
	if s.lastNumGC > 0 && mem.NumGC > s.lastNumGC {
		newCycles := mem.NumGC - s.lastNumGC
		if newCycles > 256 {
			newCycles = 256
		}
		for i := uint32(0); i < newCycles; i++ {
			gcNum := s.lastNumGC + i + 1
			idx := (gcNum + 255) % 256
			pauseNs := mem.PauseNs[idx]
			pauseMs := float64(pauseNs) / 1e6
			if pauseMs > 50 {
				monLog.Warnf("[PerfTracer:GC] pause=%.1fms numGC=%d", pauseMs, gcNum)
			}
		}
	}
	s.lastNumGC = mem.NumGC

	metrics := s.getWorkerMetricSnapshot()
	now := time.Now().UnixMilli()
	sqlDB, _ := s.DB.DB()
	dbStats := sqlDB.Stats()

	s.trendMu.Lock()

	s.eventLoopHistory = appendCapped(s.eventLoopHistory, dto.WorkerEventLoopSample{
		Timestamp: now,
		Mean:      metrics.EventLoop["mean"],
		P50:       metrics.EventLoop["p50"],
		P99:       metrics.EventLoop["p99"],
		Max:       metrics.EventLoop["max"],
	})
	s.memoryHistory = appendCapped(s.memoryHistory, dto.WorkerMemorySample{
		Timestamp: now,
		RSS:       metrics.Memory["rss"],
		HeapUsed:  metrics.Memory["heapUsed"],
		HeapTotal: metrics.Memory["heapTotal"],
	})
	sample := dto.WorkerMysqlPoolSample{
		Timestamp:      now,
		Total:          dbStats.OpenConnections,
		Free:           dbStats.Idle,
		Queued:         -1,
		WaitCount:      dbStats.WaitCount,
		WaitDurationMs: dbStats.WaitDuration.Milliseconds(),
	}
	if n := len(s.mysqlPoolHistory); n > 0 {
		prev := s.mysqlPoolHistory[n-1]
		if now > prev.Timestamp && sample.WaitCount >= prev.WaitCount && sample.WaitDurationMs >= prev.WaitDurationMs {
			interval := now - prev.Timestamp
			countDelta := sample.WaitCount - prev.WaitCount
			durDelta := float64(sample.WaitDurationMs - prev.WaitDurationMs)
			sample.SampleIntervalMs = &interval
			sample.WaitCountDelta = &countDelta
			sample.WaitDurationDeltaMs = &durDelta
		}
	}
	s.mysqlPoolHistory = appendCapped(s.mysqlPoolHistory, sample)

	// 写 Redis 快照供跨实例聚合
	trendsSnapshot := map[string]interface{}{
		"eventLoop": s.eventLoopHistory,
		"memory":    s.memoryHistory,
		"mysqlPool": s.mysqlPoolHistory,
	}
	s.trendMu.Unlock()

	processSnapshot := map[string]interface{}{
		"memory":         metrics.Memory,
		"cpu":            metrics.CPU,
		"uptime":         metrics.Uptime,
		"handles":        metrics.Handles,
		"requests":       0,
		"nativeContexts": 0,
		"gc":             metrics.GC,
		"eventLoop":      metrics.EventLoop,
		"mysql":          metrics.MysqlPools["default"],
		"mysqlPools":     metrics.MysqlPools,
		"mysqlServer": map[string]interface{}{
			"threadsConnected":     0,
			"threadsRunning":       0,
			"questions":            0,
			"slowQueries":          0,
			"innodbRowLockWaits":   0,
			"innodbRowLockTimeAvg": 0,
			"abortedConnects":      0,
			"abortedClients":       0,
		},
		"redis": map[string]interface{}{},
	}

	ctx := context.Background()
	if data, err := json.Marshal(trendsSnapshot); err == nil {
		if err := s.Redis.Set(ctx, rediskey.WorkerSnapshot(s.workerID, "trends"), string(data), rediskey.TTLSnapshot).Err(); err != nil {
			monLog.Warnw("写入 worker trends 快照失败", "workerID", s.workerID, "error", err)
		}
	} else {
		monLog.Warnw("序列化 worker trends 快照失败", "workerID", s.workerID, "error", err)
	}
	if data, err := json.Marshal(processSnapshot); err == nil {
		if err := s.Redis.Set(ctx, rediskey.WorkerSnapshot(s.workerID, "process"), string(data), rediskey.TTLSnapshot).Err(); err != nil {
			monLog.Warnw("写入 worker process 快照失败", "workerID", s.workerID, "error", err)
		}
	} else {
		monLog.Warnw("序列化 worker process 快照失败", "workerID", s.workerID, "error", err)
	}
}

func (s *MonitorService) getWorkerMetricSnapshot() dto.WorkerMetricSnapshot {
	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)

	now := time.Now()
	currentCPUUsage := readProcessCPUUsageMicros()
	elapsedMs := now.Sub(s.lastCPUTime).Milliseconds()
	cpuPercent := 0.0
	if elapsedMs > 0 {
		cpuPercent = float64(currentCPUUsage-s.lastCPUUsageMicros) / 1000 / float64(elapsedMs) * 100
	}
	s.lastCPUUsageMicros = currentCPUUsage
	s.lastCPUTime = now
	s.cpuPctMu.Lock()
	s.cpuPct = cpuPercent
	s.cpuPctMu.Unlock()

	sqlDB, _ := s.DB.DB()
	dbStats := sqlDB.Stats()
	eventLoopMean, eventLoopP50, eventLoopP99, eventLoopMax := s.getSchedLatencyPercentiles()

	snapshot := dto.WorkerMetricSnapshot{
		Memory: map[string]uint64{
			"rss":                readProcessRSSBytes(),
			"goSoftLimit":        goMemoryLimitBytes(debug.SetMemoryLimit(-1)),
			"goStartupSoftLimit": goMemoryLimitBytes(s.GoMemory.startupLimit),
			"goManaged":          mem.Sys - mem.HeapReleased,
			"heapUsed":           mem.HeapAlloc,
			"heapTotal":          mem.HeapSys,
			"heapSizeLimit":      mem.Sys,
			"external":           mem.MSpanSys + mem.MCacheSys,
			"arrayBuffers":       uint64(0),
		},
		CPU: map[string]float64{
			"percent": mathRound(cpuPercent, 2),
		},
		Uptime:  int64(time.Since(s.startTime).Seconds()),
		Handles: runtime.NumGoroutine(),
		EventLoop: map[string]int{
			"mean": eventLoopMean,
			"p50":  eventLoopP50,
			"p99":  eventLoopP99,
			"max":  eventLoopMax,
		},
		Mysql: map[string]int{
			"total":          dbStats.OpenConnections,
			"free":           dbStats.Idle,
			"queued":         -1,
			"limit":          dbStats.MaxOpenConnections,
			"waitCount":      int(dbStats.WaitCount),
			"waitDurationMs": int(dbStats.WaitDuration.Milliseconds()),
		},
		MysqlPools: map[string]map[string]int{
			"default": {
				"total":          dbStats.OpenConnections,
				"free":           dbStats.Idle,
				"queued":         -1,
				"limit":          dbStats.MaxOpenConnections,
				"waitCount":      int(dbStats.WaitCount),
				"waitDurationMs": int(dbStats.WaitDuration.Milliseconds()),
			},
		},
		GC: map[string]float64{
			"majorCount":   float64(mem.NumGC),
			"minorCount":   0,
			"lastPauseMs":  float64(mem.PauseNs[(mem.NumGC+255)%256]) / 1e6,
			"maxPauseMs":   float64(maxPauseNs(mem.PauseNs[:])) / 1e6,
			"totalPauseMs": float64(mem.PauseTotalNs) / 1e6,
		},
	}
	appendGoMemoryCapacity(snapshot.Memory)
	return snapshot
}

func (s *MonitorService) GetWorkerList() []dto.WorkerInfoEntry {
	return s.GetAllWorkers()
}

// SetLocalSlotsProvider 注入本地 slots 快照提供者（由业务层 WorkerSnapshotService.GetLocalSnapshot 实现）
func (s *MonitorService) SetLocalSlotsProvider(fn func() map[string]interface{}) {
	s.localSlotsProvider = fn
}

func (s *MonitorService) GetAllWorkerMetrics() map[string]interface{} {
	workerList := s.GetAllWorkers()
	ctx := context.Background()
	metrics := map[string]interface{}{
		s.workerID: s.getWorkerMetricSnapshot(),
	}
	slots := map[string]interface{}{}

	// 本 worker 的 slots 直接从内存读取
	if s.localSlotsProvider != nil {
		slots[s.workerID] = s.localSlotsProvider()
	}

	// 从 Redis 读取远端 worker 的 process 快照和 slots
	for _, worker := range workerList {
		if worker.ID == s.workerID {
			continue
		}
		raw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(worker.ID, "process")).Result()
		if err == nil && raw != "" {
			var snapshot map[string]interface{}
			if err := json.Unmarshal([]byte(raw), &snapshot); err == nil {
				metrics[worker.ID] = snapshot
			} else {
				monLog.Warnw("解析远端 worker process 快照失败", "workerID", worker.ID, "error", err)
			}
		}
		slotsRaw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(worker.ID, "slots")).Result()
		if err == nil && slotsRaw != "" {
			var slotData map[string]interface{}
			if err := json.Unmarshal([]byte(slotsRaw), &slotData); err == nil {
				// 兼容两种格式：Go 版直接存 {totalConcurrent, totalWaiting}
				// NestJS 版存 {slots:[{k,c}], waiting:[{k,w}], activeUserKeyIds}
				if _, ok := slotData["totalConcurrent"]; ok {
					slots[worker.ID] = slotData
				} else if rawSlots, ok := slotData["slots"]; ok {
					totalConc := 0
					if arr, ok := rawSlots.([]interface{}); ok {
						for _, item := range arr {
							if m, ok := item.(map[string]interface{}); ok {
								if c, ok := m["c"].(float64); ok {
									totalConc += int(c)
								}
							}
						}
					}
					totalWait := 0
					if rawWaiting, ok := slotData["waiting"]; ok {
						if arr, ok := rawWaiting.([]interface{}); ok {
							for _, item := range arr {
								if m, ok := item.(map[string]interface{}); ok {
									if w, ok := m["w"].(float64); ok {
										totalWait += int(w)
									}
								}
							}
						}
					}
					slots[worker.ID] = map[string]interface{}{
						"totalConcurrent": totalConc,
						"totalWaiting":    totalWait,
					}
				}
			} else {
				monLog.Warnw("解析远端 worker slots 快照失败", "workerID", worker.ID, "error", err)
			}
		}
	}

	workers := make([]map[string]interface{}, 0, len(workerList))
	for _, worker := range workerList {
		_, hasMetrics := metrics[worker.ID]
		_, hasSlots := slots[worker.ID]
		workers = append(workers, map[string]interface{}{
			"id":         worker.ID,
			"lang":       worker.Lang,
			"pid":        worker.PID,
			"hostname":   worker.Hostname,
			"startedAt":  worker.StartedAt,
			"hasMetrics": hasMetrics,
			"hasSlots":   hasSlots,
		})
	}

	return map[string]interface{}{
		"workers": workers,
		"metrics": metrics,
		"slots":   slots,
	}
}

func (s *MonitorService) GetWorkerTrends(workerID string) map[string]dto.WorkerTrendsData {
	result := map[string]dto.WorkerTrendsData{}

	// 本地 worker 趋势
	if workerID == "" || workerID == "all" || workerID == s.workerID {
		s.trendMu.RLock()
		result[s.workerID] = dto.WorkerTrendsData{
			EventLoop: append([]dto.WorkerEventLoopSample(nil), s.eventLoopHistory...),
			Memory:    append([]dto.WorkerMemorySample(nil), s.memoryHistory...),
			MysqlPool: append([]dto.WorkerMysqlPoolSample(nil), s.mysqlPoolHistory...),
		}
		s.trendMu.RUnlock()
	}

	// 远端 worker 趋势（从 Redis 读取）
	if workerID == "" || workerID == "all" || (workerID != s.workerID) {
		ctx := context.Background()
		targetIDs := []string{}
		if workerID != "" && workerID != "all" {
			targetIDs = append(targetIDs, workerID)
		} else {
			for _, w := range s.GetAllWorkers() {
				if w.ID != s.workerID {
					targetIDs = append(targetIDs, w.ID)
				}
			}
		}
		for _, wid := range targetIDs {
			raw, err := s.Redis.Get(ctx, rediskey.WorkerSnapshot(wid, "trends")).Result()
			if err != nil || raw == "" {
				continue
			}
			var data dto.WorkerTrendsData
			if err := json.Unmarshal([]byte(raw), &data); err == nil {
				result[wid] = data
			} else {
				monLog.Warnw("解析远端 worker trends 快照失败", "workerID", wid, "error", err)
			}
		}
	}

	return result
}

func (s *MonitorService) GetLocalTrends() dto.WorkerTrendsData {
	s.trendMu.RLock()
	defer s.trendMu.RUnlock()
	return dto.WorkerTrendsData{
		EventLoop: append([]dto.WorkerEventLoopSample(nil), s.eventLoopHistory...),
		Memory:    append([]dto.WorkerMemorySample(nil), s.memoryHistory...),
		MysqlPool: append([]dto.WorkerMysqlPoolSample(nil), s.mysqlPoolHistory...),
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
