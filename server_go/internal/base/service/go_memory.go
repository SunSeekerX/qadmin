package service

import (
	"context"
	"encoding/json"
	"fmt"
	"math"
	"runtime/debug"
	"strconv"
	"sync"
	"time"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/config"
	model "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
)

const goMemoryConfigKey = "monitor_go_memory_limit_mib"

// MiB 转字节后仍须可由管理端 JSON number 精确表达.
const maxGoMemoryLimitMiB int64 = (1<<53 - 1) / (1 << 20)

type GoMemoryConfig struct {
	LimitMiB int64 `json:"limitMiB"`
}

func ValidateGoMemoryLimit(limitMiB int64) error {
	if limitMiB < 0 || limitMiB > maxGoMemoryLimitMiB {
		return fmt.Errorf("Go 内存软上限必须为 0 到 %d 的整数 MiB,0 表示跟随启动配置", maxGoMemoryLimitMiB)
	}
	return nil
}

func resolveGoMemoryLimit(limitMiB, startupLimit int64) int64 {
	if limitMiB == 0 {
		return startupLimit
	}
	return limitMiB << 20
}

func goMemoryLimitBytes(limit int64) uint64 {
	if limit == math.MaxInt64 {
		return 0 // 监控 JSON 用 0 表示未设上限,避免 MaxInt64 超出 JS 整数精度.
	}
	return uint64(limit)
}

func appendGoMemoryCapacity(memory map[string]uint64) {
	capacity := config.ReadMemoryCapacity()
	if capacity.Total == 0 || !capacity.AvailableKnown {
		return
	}
	memory["systemTotal"] = capacity.Total
	memory["systemAvailable"] = capacity.Available
	memory["systemMemoryLimit"] = capacity.Limit
	memory["systemSampledAt"] = uint64(time.Now().UnixMilli())
}

// GoMemoryService 只调整 Go runtime 软上限,不重新计算已初始化的请求体准入预算.
type GoMemoryService struct {
	db           *gorm.DB
	redis        *redis.Client
	startupLimit int64
	mu           sync.Mutex
	cancel       context.CancelFunc
	done         chan struct{}
}

func NewGoMemoryService(db *gorm.DB, client *redis.Client) *GoMemoryService {
	ctx, cancel := context.WithCancel(context.Background())
	s := &GoMemoryService{db: db, redis: client, startupLimit: debug.SetMemoryLimit(-1), cancel: cancel, done: make(chan struct{})}
	if err := s.refresh(ctx); err != nil {
		monLog.Errorf("Go 内存配置加载失败: %+v", err)
	}
	go s.run(ctx)
	return s
}

func (s *GoMemoryService) GetConfig(ctx context.Context) (GoMemoryConfig, error) {
	var row model.SysConfig
	result := s.db.WithContext(ctx).Where("`config_key` = ?", goMemoryConfigKey).Limit(1).Find(&row)
	if result.Error != nil {
		return GoMemoryConfig{}, result.Error
	}
	if result.RowsAffected == 0 {
		return GoMemoryConfig{}, nil
	}
	limit, err := strconv.ParseInt(row.ConfigValue, 10, 64)
	if err != nil {
		return GoMemoryConfig{}, fmt.Errorf("Go 内存软上限配置无效: %w", err)
	}
	if err := ValidateGoMemoryLimit(limit); err != nil {
		return GoMemoryConfig{}, err
	}
	return GoMemoryConfig{LimitMiB: limit}, nil
}

func (s *GoMemoryService) apply(cfg GoMemoryConfig) {
	limit := resolveGoMemoryLimit(cfg.LimitMiB, s.startupLimit)
	if previous := debug.SetMemoryLimit(limit); previous != limit {
		monLog.Infow("Go 内存软上限已生效", "previousBytes", previous, "limitBytes", limit, "configuredMiB", cfg.LimitMiB)
	}
}

func (s *GoMemoryService) refresh(ctx context.Context) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	cfg, err := s.GetConfig(ctx)
	if err != nil {
		return err
	}
	s.apply(cfg)
	return nil
}

func (s *GoMemoryService) SaveConfig(ctx context.Context, cfg GoMemoryConfig, operator string) error {
	if err := ValidateGoMemoryLimit(cfg.LimitMiB); err != nil {
		return err
	}
	// 保存共用分布式锁,保持跨进程的读取、写入和通知顺序.
	return rds.WithLock(ctx, s.redis, rediskey.GoMemoryConfigLock, rediskey.GoMemoryRedisKeyTTL, func(ctx context.Context) error {
		s.mu.Lock()
		defer s.mu.Unlock()
		ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
		defer cancel()
		now := time.Now().UTC()
		var row model.SysConfig
		result := s.db.WithContext(ctx).Where("`config_key` = ?", goMemoryConfigKey).Limit(1).Find(&row)
		if result.Error != nil {
			return result.Error
		}
		if result.RowsAffected == 0 {
			row = model.SysConfig{ConfigKey: goMemoryConfigKey, ConfigName: "Go 内存软上限(MiB)", ConfigValue: strconv.FormatInt(cfg.LimitMiB, 10), ConfigType: "N"}
			row.CreateTime, row.UpdateTime = types.FlexTime{Time: now}, types.FlexTime{Time: now}
			row.CreateBy, row.UpdateBy = operator, operator
			if err := s.db.WithContext(ctx).Create(&row).Error; err != nil {
				return err
			}
		} else if err := s.db.WithContext(ctx).Model(&model.SysConfig{}).Where("`config_id` = ?", row.ConfigID).Updates(map[string]any{
			"config_value": strconv.FormatInt(cfg.LimitMiB, 10), "update_time": now, "update_by": operator,
		}).Error; err != nil {
			return err
		}
		s.apply(cfg)
		if err := s.redis.Del(ctx, rediskey.SysConfig(goMemoryConfigKey)).Err(); err != nil {
			return fmt.Errorf("配置已保存并在当前进程生效,参数缓存刷新失败: %w", err)
		}
		if err := s.redis.Publish(ctx, rediskey.GoMemoryConfigChannel, `{"entity":"go_memory_config","action":"reload"}`).Err(); err != nil {
			return fmt.Errorf("配置已保存并在当前进程生效,其他进程通知失败: %w", err)
		}
		return nil
	})
}

func (s *GoMemoryService) run(ctx context.Context) {
	defer close(s.done)
	sub := s.redis.Subscribe(ctx, rediskey.GoMemoryConfigChannel)
	defer sub.Close()
	messages := sub.Channel()
	// 广播即时刷新;定期读权威配置收敛断连期间遗漏的通知及通用参数页的修改.
	ticker := time.NewTicker(10 * time.Second)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case message, ok := <-messages:
			if !ok {
				messages = nil
				continue
			}
			var event struct{ Entity, Action string }
			if err := json.Unmarshal([]byte(message.Payload), &event); err != nil {
				monLog.Errorf("Go 内存配置广播解析失败: %+v", err)
				continue
			}
			if event.Entity != "go_memory_config" || event.Action != "reload" {
				continue
			}
		case <-ticker.C:
		}
		if err := s.refresh(ctx); err != nil && ctx.Err() == nil {
			monLog.Warnw("Go 内存配置刷新失败", "error", err)
		}
	}
}

func (s *GoMemoryService) Shutdown() {
	s.cancel()
	<-s.done
}
