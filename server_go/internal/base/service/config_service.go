package service

import (
	"context"
	"fmt"
	"strconv"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/dto"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

// ========== ConfigService ==========

type ConfigService struct {
	DB *gorm.DB
}

func NewConfigService(db *gorm.DB) *ConfigService {
	return &ConfigService{DB: db}
}

func (s *ConfigService) List(opts dto.ConfigListOpts) ([]basemodel.SysConfig, int64, error) {
	var list []basemodel.SysConfig
	var total int64
	q := s.DB.Model(&basemodel.SysConfig{})
	if opts.ConfigName != "" {
		q = q.Where("config_name LIKE ?", "%"+opts.ConfigName+"%")
	}
	if opts.ConfigKey != "" {
		q = q.Where("config_key LIKE ?", "%"+opts.ConfigKey+"%")
	}
	if opts.ConfigType != "" {
		q = q.Where("config_type = ?", opts.ConfigType)
	}
	if b, ok := utils.BizBeginToUtc(opts.BeginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(opts.EndTime); ok {
		q = q.Where("create_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&list).Error
	return list, total, err
}

func (s *ConfigService) GetByKey(configKey string) (string, error) {
	var cfg basemodel.SysConfig
	err := s.DB.Where("config_key = ?", configKey).First(&cfg).Error
	if err != nil {
		if err == gorm.ErrRecordNotFound {
			return "", nil
		}
		return "", err
	}
	return cfg.ConfigValue, nil
}

// GetByID 根据 ID 获取配置
func (s *ConfigService) GetByID(configID int) (*basemodel.SysConfig, error) {
	var cfg basemodel.SysConfig
	err := s.DB.Where("config_id = ?", configID).First(&cfg).Error
	return &cfg, err
}

// Create 创建配置
func (s *ConfigService) Create(cfg *basemodel.SysConfig) error {
	var count int64
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_key = ?", cfg.ConfigKey).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("参数键值已存在，请更换")
	}
	now := time.Now().UTC()
	cfg.CreateTime = types.FlexTime{now}
	cfg.UpdateTime = types.FlexTime{now}
	if err := s.DB.Create(cfg).Error; err != nil {
		return err
	}
	rds.Client.Del(context.Background(), rediskey.SysConfig(cfg.ConfigKey))
	return s.broadcastConfigChange()
}

// Update 更新配置
func (s *ConfigService) Update(cfg *basemodel.SysConfig) error {
	var count int64
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_key = ? AND config_id != ?", cfg.ConfigKey, cfg.ConfigID).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("参数键值已存在，请更换")
	}
	var existing basemodel.SysConfig
	if err := s.DB.Select("config_key").Where("config_id = ?", cfg.ConfigID).First(&existing).Error; err != nil {
		return err
	}
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_id = ?", cfg.ConfigID).Updates(map[string]interface{}{
		"config_name":  cfg.ConfigName,
		"config_key":   cfg.ConfigKey,
		"config_value": cfg.ConfigValue,
		"config_type":  cfg.ConfigType,
		"remark":       cfg.Remark,
		"update_by":    cfg.UpdateBy,
		"update_time":  time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	if existing.ConfigKey != "" && existing.ConfigKey != cfg.ConfigKey {
		rds.Client.Del(context.Background(), rediskey.SysConfig(existing.ConfigKey))
	}
	rds.Client.Del(context.Background(), rediskey.SysConfig(cfg.ConfigKey))
	return s.broadcastConfigChange()
}

// DeleteConfigs 删除配置
func (s *ConfigService) DeleteConfigs(configIDs []int) error {
	var configs []basemodel.SysConfig
	s.DB.Where("config_id IN ?", configIDs).Select("config_key").Find(&configs)
	if err := s.DB.Where("config_id IN ?", configIDs).Delete(&basemodel.SysConfig{}).Error; err != nil {
		return err
	}
	ctx := context.Background()
	for _, c := range configs {
		rds.Client.Del(ctx, rediskey.SysConfig(c.ConfigKey))
	}
	return s.broadcastConfigChange()
}

// broadcastConfigChange 通知所有进程刷新配置（对齐 Rust incr+publish 链路）
func (s *ConfigService) broadcastConfigChange() error {
	ctx := context.Background()
	version, err := rds.Client.Incr(ctx, rediskey.ConfigVersion).Result()
	if err != nil {
		return err
	}
	if err := rds.Client.Publish(ctx, rediskey.ConfigRefreshChannel, strconv.FormatInt(version, 10)).Err(); err != nil {
		return err
	}
	return nil
}

// RefreshCache 清理跨后端共享 Redis 参数缓存（qadmin:sys:config:*）
func (s *ConfigService) RefreshCache() {
	scanDelKeys(rediskey.SysConfigPattern)
}
