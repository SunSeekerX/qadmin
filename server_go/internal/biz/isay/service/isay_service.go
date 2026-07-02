package isayservice

import (
	"time"

	"gorm.io/gorm"

	isaymodel "server_go/internal/biz/isay/model"
	"server_go/pkg/types"
)

type IsayService struct {
	DB *gorm.DB
}

func NewIsayService(db *gorm.DB) *IsayService {
	return &IsayService{DB: db}
}

func (s *IsayService) Add(content, status, operator string) error {
	now := time.Now().UTC()
	if status == "" {
		status = "0"
	}
	row := &isaymodel.BizIsay{
		Content: content,
		Status:  status,
	}
	row.CreateBy = operator
	row.UpdateBy = operator
	row.CreateTime = types.FlexTime{Time: now}
	row.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(row).Error
}

func (s *IsayService) Update(id int, content, status, operator string) error {
	now := time.Now().UTC()
	updates := map[string]interface{}{
		"content":     content,
		"update_by":   operator,
		"update_time": now,
	}
	if status != "" {
		updates["status"] = status
	}
	return s.DB.Model(&isaymodel.BizIsay{}).Where("id = ?", id).Updates(updates).Error
}

type ListOpts struct {
	PageNum  int
	PageSize int
	Status   string
	Keyword  string
}

func (s *IsayService) List(opts ListOpts) ([]isaymodel.BizIsay, int64, error) {
	if opts.PageNum <= 0 {
		opts.PageNum = 1
	}
	if opts.PageSize <= 0 {
		opts.PageSize = 20
	}
	q := s.DB.Model(&isaymodel.BizIsay{})
	if opts.Status != "" {
		q = q.Where("status = ?", opts.Status)
	}
	if opts.Keyword != "" {
		q = q.Where("content LIKE ?", "%"+opts.Keyword+"%")
	}
	var total int64
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	var rows []isaymodel.BizIsay
	err := q.Order("create_time DESC").Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&rows).Error
	return rows, total, err
}

type PublicItem struct {
	ID         int            `json:"id"`
	Content    string         `json:"content"`
	CreateTime types.FlexTime `json:"createTime"`
}

func (s *IsayService) PublicList(opts ListOpts) ([]PublicItem, int64, error) {
	if opts.PageNum <= 0 {
		opts.PageNum = 1
	}
	if opts.PageSize <= 0 {
		opts.PageSize = 20
	}
	q := s.DB.Model(&isaymodel.BizIsay{}).Where("status = '0'")
	if opts.Keyword != "" {
		q = q.Where("content LIKE ?", "%"+opts.Keyword+"%")
	}
	var total int64
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	var rows []PublicItem
	err := q.Select("id, content, create_time").Order("create_time DESC").Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&rows).Error
	return rows, total, err
}

func (s *IsayService) FindByID(id int) (*isaymodel.BizIsay, error) {
	var row isaymodel.BizIsay
	if err := s.DB.Where("id = ?", id).First(&row).Error; err != nil {
		if err == gorm.ErrRecordNotFound {
			return nil, nil
		}
		return nil, err
	}
	return &row, nil
}

func (s *IsayService) Delete(ids []string) error {
	return s.DB.Where("id IN ?", ids).Delete(&isaymodel.BizIsay{}).Error
}
