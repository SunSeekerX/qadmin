package notify

import (
	"errors"
	"fmt"
	"regexp"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/notify/model"
	"server_go/pkg/events"
	"server_go/pkg/types"
)

// NotifyService 站内信服务，对齐 NestJS NotifyService
type NotifyService struct{ DB *gorm.DB }

func NewNotifyService(db *gorm.DB) *NotifyService { return &NotifyService{DB: db} }

var placeholderRe = regexp.MustCompile(`\{(\w+)\}`)

// render 模板渲染，{key} 替换为 params[key]，缺失保留占位
func render(content string, params map[string]any) string {
	if params == nil {
		return content
	}
	return placeholderRe.ReplaceAllStringFunc(content, func(m string) string {
		key := m[1 : len(m)-1]
		if v, ok := params[key]; ok {
			return toStr(v)
		}
		return m
	})
}

// ========== 发送（供其他业务调用） ==========

// Send 按模板编码向单个用户发站内信
func (s *NotifyService) Send(code string, userID int, params map[string]any) error {
	var tpl model.NotifyTemplate
	if err := s.DB.Where("code = ? AND status = '0'", code).First(&tpl).Error; err != nil {
		return errors.New("通知模板[" + code + "]不存在或已停用")
	}
	content := render(tpl.Content, params)
	now := time.Now().UTC()
	msg := model.NotifyMessage{
		UserID: userID, TemplateID: tpl.ID, TemplateCode: code,
		TemplateNickname: tpl.Nickname, TemplateContent: content, TemplateType: tpl.Type,
		ReadStatus: "0",
	}
	msg.CreateTime = types.FlexTime{Time: now}
	msg.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(&msg).Error; err != nil {
		return err
	}
	events.EmitNotify(events.NotifyPayload{UserID: userID, Content: content})
	return nil
}

// SendBatch 批量向多个用户发同一模板
func (s *NotifyService) SendBatch(code string, userIDs []int, params map[string]any) error {
	var tpl model.NotifyTemplate
	if err := s.DB.Where("code = ? AND status = '0'", code).First(&tpl).Error; err != nil {
		return errors.New("通知模板[" + code + "]不存在或已停用")
	}
	content := render(tpl.Content, params)
	now := time.Now().UTC()
	msgs := make([]model.NotifyMessage, 0, len(userIDs))
	for _, uid := range userIDs {
		m := model.NotifyMessage{
			UserID: uid, TemplateID: tpl.ID, TemplateCode: code,
			TemplateNickname: tpl.Nickname, TemplateContent: content, TemplateType: tpl.Type, ReadStatus: "0",
		}
		m.CreateTime = types.FlexTime{Time: now}
		m.UpdateTime = types.FlexTime{Time: now}
		msgs = append(msgs, m)
	}
	if len(msgs) > 0 {
		if err := s.DB.Create(&msgs).Error; err != nil {
			return err
		}
	}
	for _, uid := range userIDs {
		events.EmitNotify(events.NotifyPayload{UserID: uid, Content: content})
	}
	return nil
}

// ========== 我的消息 ==========

func (s *NotifyService) MyList(userID int, readStatus string, skip, take int) ([]model.NotifyMessage, int64, error) {
	var rows []model.NotifyMessage
	var total int64
	q := s.DB.Model(&model.NotifyMessage{}).Where("user_id = ?", userID)
	if readStatus != "" {
		q = q.Where("read_status = ?", readStatus)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func (s *NotifyService) UnreadCount(userID int) (int64, error) {
	var n int64
	err := s.DB.Model(&model.NotifyMessage{}).Where("user_id = ? AND read_status = '0'", userID).Count(&n).Error
	return n, err
}

func (s *NotifyService) MarkRead(userID int, ids []int) error {
	return s.DB.Model(&model.NotifyMessage{}).
		Where("id IN ? AND user_id = ? AND read_status = '0'", ids, userID).
		Updates(map[string]any{"read_status": "1", "read_time": time.Now().UTC(), "update_time": time.Now().UTC()}).Error
}

func (s *NotifyService) MarkAllRead(userID int) error {
	return s.DB.Model(&model.NotifyMessage{}).
		Where("user_id = ? AND read_status = '0'", userID).
		Updates(map[string]any{"read_status": "1", "read_time": time.Now().UTC(), "update_time": time.Now().UTC()}).Error
}

func (s *NotifyService) DeleteMessage(userID int, ids []int) error {
	return s.DB.Where("id IN ? AND user_id = ?", ids, userID).Delete(&model.NotifyMessage{}).Error
}

// ========== 模板管理 ==========

func (s *NotifyService) AddTemplate(t *model.NotifyTemplate, operator string) error {
	var exist model.NotifyTemplate
	if err := s.DB.Where("code = ?", t.Code).First(&exist).Error; err == nil {
		return errors.New("模板编码已存在")
	} else if !errors.Is(err, gorm.ErrRecordNotFound) {
		return err
	}
	now := time.Now().UTC()
	t.CreateBy, t.UpdateBy = operator, operator
	t.CreateTime = types.FlexTime{Time: now}
	t.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(t).Error
}

func (s *NotifyService) UpdateTemplate(t *model.NotifyTemplate, operator string) error {
	var exist model.NotifyTemplate
	if err := s.DB.Where("id = ?", t.ID).First(&exist).Error; err != nil {
		return errors.New("模板不存在")
	}
	return s.DB.Model(&model.NotifyTemplate{}).Where("id = ?", t.ID).Updates(map[string]any{
		"name": t.Name, "code": t.Code, "nickname": t.Nickname, "content": t.Content,
		"type": t.Type, "status": t.Status, "update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *NotifyService) DeleteTemplate(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.NotifyTemplate{}).Error
}

func (s *NotifyService) TemplateList(name, code, status string, skip, take int) ([]model.NotifyTemplate, int64, error) {
	var rows []model.NotifyTemplate
	var total int64
	q := s.DB.Model(&model.NotifyTemplate{})
	if name != "" {
		q = q.Where("name LIKE ?", "%"+name+"%")
	}
	if code != "" {
		q = q.Where("code LIKE ?", "%"+code+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func (s *NotifyService) FindTemplateByID(id int) (*model.NotifyTemplate, error) {
	var t model.NotifyTemplate
	if err := s.DB.Where("id = ?", id).First(&t).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &t, nil
}

func toStr(v any) string {
	if s, ok := v.(string); ok {
		return s
	}
	return fmt.Sprintf("%v", v)
}
