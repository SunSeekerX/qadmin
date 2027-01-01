package service

import (
	"context"
	"database/sql"
	"fmt"
	"os"
	"runtime"
	"strconv"
	"sync"
	"time"

	_ "github.com/ClickHouse/clickhouse-go/v2"
	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/internal/base/dto"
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

