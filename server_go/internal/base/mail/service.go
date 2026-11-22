package mail

import (
	"errors"
	"fmt"
	"regexp"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/mail/model"
	"server_go/pkg/types"
)

// MailService 邮件服务，对齐 NestJS MailService（账号/模板/日志 + 发信）
type MailService struct{ DB *gorm.DB }

func NewMailService(db *gorm.DB) *MailService { return &MailService{DB: db} }

var placeholderRe = regexp.MustCompile(`\{(\w+)\}`)

// render 模板占位替换（对齐 NestJS render）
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

// isMaskedOrEmpty 判断是否为掩码占位或空（编辑账号时不覆盖真实密码），对齐 NestJS isMaskedOrEmpty
func isMaskedOrEmpty(s string) bool {
	return s == "" || strings.Trim(s, "*") == ""
}

// Send 按模板编码发邮件，落发送日志，返回结果
func (s *MailService) Send(to, templateCode string, params map[string]any) (SendResult, error) {
	var tpl model.MailTemplate
	if err := s.DB.Where("code = ? AND status = '0'", templateCode).First(&tpl).Error; err != nil {
		return SendResult{}, errors.New("邮件模板不存在或已停用")
	}
	var account model.MailAccount
	if err := s.DB.Where("id = ? AND status = '0'", tpl.AccountID).First(&account).Error; err != nil {
		return SendResult{}, errors.New("邮箱账号不存在或已停用")
	}
	title := render(tpl.Title, params)
	content := render(tpl.Content, params)
	result := sendMail(&account, to, title, content, tpl.Nickname)
	log := model.MailLog{
		AccountID: account.ID, TemplateID: tpl.ID, TemplateCode: templateCode,
		ToMail: to, Title: title, Content: content,
		CreateTime: types.FlexTime{Time: time.Now().UTC()},
	}
	if result.Success {
		log.SendStatus = "1"
	} else {
		log.SendStatus = "2"
	}
	log.ErrorMsg = truncate(result.Error, 512)
	if err := s.DB.Create(&log).Error; err != nil {
		return result, err
	}
	return result, nil
}

// ========== 账号 ==========

func (s *MailService) AddAccount(a *model.MailAccount, operator string) error {
	now := time.Now().UTC()
	a.CreateBy, a.UpdateBy = operator, operator
	a.CreateTime = types.FlexTime{Time: now}
	a.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(a).Error
}

func (s *MailService) UpdateAccount(a *model.MailAccount, operator string) error {
	exist, err := s.FindAccountByID(a.ID)
	if err != nil {
		return err
	}
	if exist == nil {
		return errors.New("账号不存在")
	}
	password := a.Password
	if isMaskedOrEmpty(password) {
		password = exist.Password // 掩码占位：保留原密码
	}
	return s.DB.Model(&model.MailAccount{}).Where("id = ?", a.ID).Updates(map[string]any{
		"name": a.Name, "mail": a.Mail, "username": a.Username, "password": password,
		"host": a.Host, "port": a.Port, "ssl": a.SSL, "status": a.Status,
		"update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *MailService) DeleteAccount(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.MailAccount{}).Error
}

func (s *MailService) AccountList(mail, status string, skip, take int) ([]model.MailAccount, int64, error) {
	var rows []model.MailAccount
	var total int64
	q := s.DB.Model(&model.MailAccount{})
	if mail != "" {
		q = q.Where("mail LIKE ?", "%"+mail+"%")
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

func (s *MailService) AccountEnabledList() ([]map[string]any, error) {
	var rows []model.MailAccount
	if err := s.DB.Select("id", "name", "mail").Where("status = '0'").Order("create_time ASC").Find(&rows).Error; err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0, len(rows))
	for _, a := range rows {
		out = append(out, map[string]any{"id": a.ID, "name": a.Name, "mail": a.Mail})
	}
	return out, nil
}

func (s *MailService) FindAccountByID(id int) (*model.MailAccount, error) {
	var a model.MailAccount
	if err := s.DB.Where("id = ?", id).First(&a).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &a, nil
}

// ========== 模板 ==========

func (s *MailService) AddTemplate(t *model.MailTemplate, operator string) error {
	var exist model.MailTemplate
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

func (s *MailService) UpdateTemplate(t *model.MailTemplate, operator string) error {
	exist, err := s.FindTemplateByID(t.ID)
	if err != nil {
		return err
	}
	if exist == nil {
		return errors.New("模板不存在")
	}
	return s.DB.Model(&model.MailTemplate{}).Where("id = ?", t.ID).Updates(map[string]any{
		"code": t.Code, "name": t.Name, "nickname": t.Nickname, "title": t.Title,
		"content": t.Content, "account_id": t.AccountID, "status": t.Status,
		"update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *MailService) DeleteTemplate(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.MailTemplate{}).Error
}

func (s *MailService) TemplateList(code, status string, skip, take int) ([]model.MailTemplate, int64, error) {
	var rows []model.MailTemplate
	var total int64
	q := s.DB.Model(&model.MailTemplate{})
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

func (s *MailService) FindTemplateByID(id int) (*model.MailTemplate, error) {
	var t model.MailTemplate
	if err := s.DB.Where("id = ?", id).First(&t).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &t, nil
}

// ========== 日志 ==========

func (s *MailService) LogList(toMail, sendStatus string, skip, take int) ([]model.MailLog, int64, error) {
	var rows []model.MailLog
	var total int64
	q := s.DB.Model(&model.MailLog{})
	if toMail != "" {
		q = q.Where("to_mail LIKE ?", "%"+toMail+"%")
	}
	if sendStatus != "" {
		q = q.Where("send_status = ?", sendStatus)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func toStr(v any) string {
	if s, ok := v.(string); ok {
		return s
	}
	return fmt.Sprintf("%v", v)
}

func truncate(s string, n int) string {
	if len(s) <= n {
		return s
	}
	return s[:n]
}
