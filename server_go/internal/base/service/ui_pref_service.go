package service

import (
	"encoding/json"
	"strconv"
	"time"

	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/logger"
)

var uiPrefLog = logger.Named("UiPrefService")

// ParsePageSizes 解析分页挡位 JSON 数组（sys_config 全局配置或用户自定义列）
// DB 值是系统边界：解析失败/格式非法返回 nil，由前端用默认挡位兜底
func ParsePageSizes(configValue string) []int {
	var sizes []int
	if err := json.Unmarshal([]byte(configValue), &sizes); err != nil {
		return nil
	}
	if len(sizes) == 0 {
		return nil
	}
	for _, size := range sizes {
		if size <= 0 {
			return nil
		}
	}
	return sizes
}

// ParsePaginationMap 解析 {位置key: pageSize} JSON（解析失败打日志返回空映射）
func ParsePaginationMap(raw *string, owner string) map[string]int {
	prefMap := map[string]int{}
	if raw == nil || *raw == "" {
		return prefMap
	}
	if err := json.Unmarshal([]byte(*raw), &prefMap); err != nil {
		uiPrefLog.Errorf("分页偏好 JSON 解析失败 %s: %+v", owner, err)
	}
	return prefMap
}

// UiPrefService 后台用户界面偏好（sys_ui_pref）— 对应 NestJS SysUiPrefService
// [人工决策-2026-06-11 17:31:00] 仅服务后台 SysUser；其他业务用户偏好在各自业务域 service 实现
type UiPrefService struct {
	DB *gorm.DB
}

func NewUiPrefService(db *gorm.DB) *UiPrefService {
	return &UiPrefService{DB: db}
}

// GetPagination 读取用户分页偏好映射 {位置key: pageSize}
func (s *UiPrefService) GetPagination(userID int) (map[string]int, error) {
	var row basemodel.SysUiPref
	err := s.DB.Where("user_id = ?", userID).First(&row).Error
	if err == gorm.ErrRecordNotFound {
		return map[string]int{}, nil
	}
	if err != nil {
		return nil, err
	}
	return ParsePaginationMap(row.Pagination, "admin:"+strconv.Itoa(userID)), nil
}

// SetPagination 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射）
func (s *UiPrefService) SetPagination(userID int, key string, size int) error {
	var row basemodel.SysUiPref
	err := s.DB.Where("user_id = ?", userID).First(&row).Error
	if err == gorm.ErrRecordNotFound {
		payload, _ := json.Marshal(map[string]int{key: size})
		value := string(payload)
		row = basemodel.SysUiPref{UserID: userID, Pagination: &value}
		return s.DB.Create(&row).Error
	}
	if err != nil {
		return err
	}
	prefMap := ParsePaginationMap(row.Pagination, "admin:"+strconv.Itoa(userID))
	prefMap[key] = size
	payload, _ := json.Marshal(prefMap)
	return s.DB.Model(&basemodel.SysUiPref{}).Where("id = ?", row.ID).Updates(map[string]interface{}{
		"pagination":  string(payload),
		"update_time": time.Now().UTC(),
	}).Error
}
