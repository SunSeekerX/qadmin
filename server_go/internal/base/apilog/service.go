package apilog

import (
	"errors"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/apilog/model"
)

// ApiLogService API 日志服务，对齐 NestJS ApiLogService
type ApiLogService struct{ DB *gorm.DB }

func NewApiLogService(db *gorm.DB) *ApiLogService { return &ApiLogService{DB: db} }

// AddAccessLog 写访问日志（热路径，调用方 fire-and-forget）
func (s *ApiLogService) AddAccessLog(log *model.ApiAccessLog) error {
	return s.DB.Create(log).Error
}

// AddErrorLog 写错误日志（热路径，调用方 fire-and-forget）
func (s *ApiLogService) AddErrorLog(log *model.ApiErrorLog) error {
	return s.DB.Create(log).Error
}

// AccessList 分页查询访问日志（requestUrl 模糊 + userId + 时间范围）
func (s *ApiLogService) AccessList(requestURL string, userID int, beginTime, endTime string, skip, take int) ([]model.ApiAccessLog, int64, error) {
	var rows []model.ApiAccessLog
	var total int64
	q := s.DB.Model(&model.ApiAccessLog{})
	if requestURL != "" {
		q = q.Where("request_url LIKE ?", "%"+requestURL+"%")
	}
	if userID > 0 {
		q = q.Where("user_id = ?", userID)
	}
	if beginTime != "" && endTime != "" {
		if b, err := time.Parse("2006-01-02 15:04:05", beginTime); err == nil {
			if e, err2 := time.Parse("2006-01-02 15:04:05", endTime); err2 == nil {
				q = q.Where("create_time BETWEEN ? AND ?", b.UTC(), e.UTC().Add(24*time.Hour))
			}
		}
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

// ErrorList 分页查询错误日志
func (s *ApiLogService) ErrorList(requestURL, processStatus string, skip, take int) ([]model.ApiErrorLog, int64, error) {
	var rows []model.ApiErrorLog
	var total int64
	q := s.DB.Model(&model.ApiErrorLog{})
	if requestURL != "" {
		q = q.Where("request_url LIKE ?", "%"+requestURL+"%")
	}
	if processStatus != "" {
		q = q.Where("process_status = ?", processStatus)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

// UpdateErrorProcess 更新错误日志处理状态（1已处理 2已忽略）
func (s *ApiLogService) UpdateErrorProcess(id int, processStatus string) error {
	var exist model.ApiErrorLog
	if err := s.DB.Where("id = ?", id).First(&exist).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return errors.New("错误日志不存在")
		}
		return err
	}
	return s.DB.Model(&model.ApiErrorLog{}).Where("id = ?", id).Update("process_status", processStatus).Error
}

// CleanAccess 清空访问日志
func (s *ApiLogService) CleanAccess() error {
	return s.DB.Exec("DELETE FROM api_access_log").Error
}

// CleanAccessBefore 删除某时间点之前的访问日志，分批 LIMIT 1000，返回删除条数
func (s *ApiLogService) CleanAccessBefore(cutoff time.Time) (int64, error) {
	return s.deleteBefore("api_access_log", cutoff)
}

// CleanErrorBefore 删除某时间点之前的错误日志，分批 LIMIT 1000
func (s *ApiLogService) CleanErrorBefore(cutoff time.Time) (int64, error) {
	return s.deleteBefore("api_error_log", cutoff)
}

// deleteBefore 分批删除过期日志：单批 1000，循环到无更多。table 为内部常量表名，非用户输入
func (s *ApiLogService) deleteBefore(table string, cutoff time.Time) (int64, error) {
	var total int64
	for {
		res := s.DB.Exec("DELETE FROM `"+table+"` WHERE create_time < ? LIMIT 1000", cutoff)
		if res.Error != nil {
			return total, res.Error
		}
		total += res.RowsAffected
		if res.RowsAffected < 1000 {
			break
		}
	}
	return total, nil
}
