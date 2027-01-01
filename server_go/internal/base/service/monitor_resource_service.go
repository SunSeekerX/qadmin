package service

import (
	"context"
	"encoding/json"
	"fmt"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/go-redis/redis/v8"

	"server_go/internal/base/dto"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
)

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

