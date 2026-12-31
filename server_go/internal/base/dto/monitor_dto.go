package dto

import "time"

// ========== Worker 趋势采样 ==========

type WorkerEventLoopSample struct {
	Timestamp int64 `json:"timestamp"`
	Mean      int   `json:"mean"`
	P50       int   `json:"p50"`
	P99       int   `json:"p99"`
	Max       int   `json:"max"`
}

type WorkerMemorySample struct {
	Timestamp int64  `json:"timestamp"`
	RSS       uint64 `json:"rss"`
	HeapUsed  uint64 `json:"heapUsed"`
	HeapTotal uint64 `json:"heapTotal"`
}

type WorkerMysqlPoolSample struct {
	Timestamp           int64    `json:"timestamp"`
	Total               int      `json:"total"`
	Free                int      `json:"free"`
	Queued              int64    `json:"queued"`
	WaitCount           int64    `json:"waitCount"`
	WaitDurationMs      int64    `json:"waitDurationMs"`
	SampleIntervalMs    *int64   `json:"sampleIntervalMs,omitempty"`
	WaitCountDelta      *int64   `json:"waitCountDelta,omitempty"`
	WaitDurationDeltaMs *float64 `json:"waitDurationDeltaMs,omitempty"`
}

type WorkerTrendsData struct {
	EventLoop []WorkerEventLoopSample `json:"eventLoop"`
	Memory    []WorkerMemorySample    `json:"memory"`
	MysqlPool []WorkerMysqlPoolSample `json:"mysqlPool"`
}

// ========== Dashboard 聚合 ==========

type DashboardData struct {
	Server     ServerInfo         `json:"server"`
	Mysql      MysqlStatus        `json:"mysql"`
	Redis      RedisInfo          `json:"redis"`
	Clickhouse ClickhouseOverview `json:"clickhouse"`
	Process    ProcessInfo        `json:"process"`
}

// ========== Server Info ==========

type CpuInfo struct {
	Brand         string  `json:"brand"`
	CpuNum        float64 `json:"cpuNum"`
	PhysicalCores float64 `json:"physicalCores"`
	Used          string  `json:"used"`
	Sys           string  `json:"sys"`
	Free          string  `json:"free"`
	Scope         string  `json:"scope"`
}

type MemInfo struct {
	Total string `json:"total"`
	Used  string `json:"used"`
	Free  string `json:"free"`
	Usage string `json:"usage"`
	Scope string `json:"scope"`
}

type SysInfo struct {
	ComputerName string `json:"computerName"`
	OsName       string `json:"osName"`
	ComputerIp   string `json:"computerIp"`
	OsArch       string `json:"osArch"`
}

type DiskInfo struct {
	DirName     string `json:"dirName"`
	SysTypeName string `json:"sysTypeName"`
	TypeName    string `json:"typeName"`
	Total       string `json:"total"`
	Free        string `json:"free"`
	Used        string `json:"used"`
	Usage       string `json:"usage"`
}

type GoRuntimeInfo struct {
	Version string    `json:"version"`
	Uptime  string    `json:"uptime"`
	Cwd     string    `json:"cwd"`
	NumGR   int       `json:"numGoroutine"`
	LoadAvg []float64 `json:"loadAvg"`
}

type ServerInfo struct {
	Cpu      CpuInfo       `json:"cpu"`
	Mem      MemInfo       `json:"mem"`
	Sys      SysInfo       `json:"sys"`
	SysFiles []DiskInfo    `json:"sysFiles"`
	Node     GoRuntimeInfo `json:"node"`
}

// ========== MySQL Status ==========

type MysqlStatus struct {
	Version        string `json:"version"`
	Uptime         string `json:"uptime"`
	UptimeSeconds  int    `json:"uptimeSeconds"`
	Connections    int    `json:"connections"`
	MaxConnections int    `json:"maxConnections"`
	ThreadsRunning int    `json:"threadsRunning"`
	Queries        int    `json:"queries"`
	SlowQueries    int    `json:"slowQueries"`
	TableCount     int    `json:"tableCount"`
}

// ========== Redis Info ==========

type RedisCommandStat struct {
	Name  string `json:"name"`
	Value int    `json:"value"`
}

type RedisInfoDetail struct {
	RedisVersion            string `json:"redis_version"`
	RedisMode               string `json:"redis_mode"`
	TcpPort                 string `json:"tcp_port"`
	ConnectedClients        string `json:"connected_clients"`
	UptimeInDays            string `json:"uptime_in_days"`
	UsedMemoryHuman         string `json:"used_memory_human"`
	UsedCpuUserChildren     string `json:"used_cpu_user_children"`
	MaxmemoryHuman          string `json:"maxmemory_human"`
	AofEnabled              string `json:"aof_enabled"`
	RdbLastBgsaveStatus     string `json:"rdb_last_bgsave_status"`
	InstantaneousInputKbps  string `json:"instantaneous_input_kbps"`
	InstantaneousOutputKbps string `json:"instantaneous_output_kbps"`
}

type RedisInfo struct {
	DbSize       int64              `json:"dbSize"`
	CommandStats []RedisCommandStat `json:"commandStats"`
	Info         RedisInfoDetail    `json:"info"`
}

// ========== ClickHouse Overview ==========

type ChTopTable struct {
	TableName string `json:"tableName"`
	Rows      int64  `json:"rows"`
	Bytes     int64  `json:"bytes"`
}

type ClickhouseOverview struct {
	Connected  bool         `json:"connected"`
	Version    string       `json:"version"`
	Database   string       `json:"database"`
	Uptime     string       `json:"uptime"`
	TableCount int          `json:"tableCount"`
	TotalRows  int64        `json:"totalRows"`
	TotalBytes int64        `json:"totalBytes"`
	TopTables  []ChTopTable `json:"topTables"`
}

// ========== Process Info ==========

type ProcessInfo struct {
	MemoryRSS    uint64 `json:"memoryRss"`
	HeapUsed     uint64 `json:"heapUsed"`
	HeapTotal    uint64 `json:"heapTotal"`
	HeapSys      uint64 `json:"heapSys"`
	NumGoroutine int    `json:"numGoroutine"`
	NumGC        uint32 `json:"numGC"`
	GCPauseTotal uint64 `json:"gcPauseTotal"`
	Uptime       int    `json:"uptime"`
}

// ========== 资源监控 ==========

type ResourceTableSize struct {
	SnapshotAt  *time.Time `json:"snapshotAt,omitempty" gorm:"column:snapshotAt"`
	TableName   string     `json:"tableName" gorm:"column:tableName"`
	TableRows   string     `json:"tableRows" gorm:"column:tableRows"`
	DataSizeMb  string     `json:"dataSizeMb" gorm:"column:dataSizeMb"`
	IndexSizeMb string     `json:"indexSizeMb" gorm:"column:indexSizeMb"`
}

type RedisTopKey struct {
	Key   string `json:"key"`
	Bytes int64  `json:"bytes"`
	Type  string `json:"type"`
	TTL   int64  `json:"ttl"`
}

type RedisPrefixStat struct {
	Prefix     string `json:"prefix"`
	Count      int    `json:"count"`
	TotalBytes int64  `json:"totalBytes"`
}

type RedisMemorySnapshot struct {
	SnapshotAt      string            `json:"snapshotAt"`
	TotalKeys       int64             `json:"totalKeys"`
	UsedMemory      int64             `json:"usedMemory"`
	UsedMemoryHuman string            `json:"usedMemoryHuman"`
	SampledKeys     int               `json:"sampledKeys"`
	TopKeys         []RedisTopKey     `json:"topKeys"`
	PrefixStats     []RedisPrefixStat `json:"prefixStats"`
}

// ========== Worker 监控 ==========

type WorkerInfoEntry struct {
	ID            string `json:"id"`
	Lang          string `json:"lang"`
	PID           int    `json:"pid"`
	Hostname      string `json:"hostname"`
	StartedAt     string `json:"startedAt"`
	LastHeartbeat string `json:"lastHeartbeat"`
	IsOnline      bool   `json:"isOnline"`
}

type WorkerMetricSnapshot struct {
	Memory     map[string]uint64         `json:"memory"`
	CPU        map[string]float64        `json:"cpu"`
	Uptime     int64                     `json:"uptime"`
	Handles    int                       `json:"handles"`
	EventLoop  map[string]int            `json:"eventLoop"`
	Mysql      map[string]int            `json:"mysql"`
	MysqlPools map[string]map[string]int `json:"mysqlPools"`
	GC         map[string]float64        `json:"gc"`
}

// ========== 定时任务 ==========

type JobListOpts struct {
	JobName  string
	JobGroup string
	Status   string
	PageNum  int
	PageSize int
}

type JobLogListOpts struct {
	JobName   string
	JobGroup  string
	Status    string
	BeginTime string
	EndTime   string
	PageNum   int
	PageSize  int
}

// ========== 数据库浏览 ==========

type TableInfo struct {
	TableName     string  `json:"tableName" gorm:"column:tableName"`
	AutoIncrement *string `json:"autoIncrement" gorm:"column:autoIncrement"`
	UpdateTime    *string `json:"updateTime" gorm:"column:updateTime"`
	DataLength    string  `json:"dataLength" gorm:"column:dataLength"`
	IndexLength   string  `json:"indexLength" gorm:"column:indexLength"`
	Engine        string  `json:"engine" gorm:"column:engine"`
	TableRows     int64   `json:"tableRows" gorm:"column:tableRows"`
	TableComment  string  `json:"tableComment" gorm:"column:tableComment"`
	CreateTime    string  `json:"createTime" gorm:"column:createTime"`
}

type ColumnInfo struct {
	ColumnName      string  `json:"columnName" gorm:"column:columnName"`
	ColumnType      string  `json:"columnType" gorm:"column:columnType"`
	IsNullable      string  `json:"isNullable" gorm:"column:isNullable"`
	ColumnDefault   *string `json:"columnDefault" gorm:"column:columnDefault"`
	ColumnComment   string  `json:"columnComment" gorm:"column:columnComment"`
	ColumnKey       string  `json:"columnKey" gorm:"column:columnKey"`
	Extra           string  `json:"extra" gorm:"column:extra"`
	OrdinalPosition int     `json:"ordinalPosition" gorm:"column:ordinalPosition"`
}

type TableDataResult struct {
	Rows    []map[string]any `json:"rows"`
	Total   int64                    `json:"total"`
	Columns []string                 `json:"columns"`
}

type TableDataQuery struct {
	PageNum       int
	PageSize      int
	FilterColumn  string
	FilterValue   string
	FilterMode    string // "like" or "exact"
	OrderByColumn string
	IsAsc         string // "ascending" or other
}

type CreateSQLResult struct {
	TableName string `json:"tableName"`
	CreateSQL string `json:"createSql"`
}
