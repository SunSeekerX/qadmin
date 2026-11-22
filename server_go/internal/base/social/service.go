package social

import (
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/url"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/social/model"
	"server_go/pkg/types"
)

// SocialService 社交登录服务，对齐 NestJS SocialService（OAuth2 流程 + 客户端配置）
type SocialService struct{ DB *gorm.DB }

func NewSocialService(db *gorm.DB) *SocialService { return &SocialService{DB: db} }

var httpClient = &http.Client{Timeout: 10 * time.Second}

func (s *SocialService) getClient(typ string) (*model.SocialClient, error) {
	var c model.SocialClient
	if err := s.DB.Where("type = ? AND status = '0'", typ).First(&c).Error; err != nil {
		return nil, errors.New("社交平台[" + typ + "]未配置或已停用")
	}
	return &c, nil
}

// BuildAuthorizeURL 构建授权跳转地址
func (s *SocialService) BuildAuthorizeURL(typ, redirectURI, state string) (string, error) {
	c, err := s.getClient(typ)
	if err != nil {
		return "", err
	}
	params := url.Values{}
	params.Set("client_id", c.ClientID)
	params.Set("redirect_uri", redirectURI)
	params.Set("response_type", "code")
	params.Set("scope", c.Scope)
	params.Set("state", state)
	return c.AuthorizeURL + "?" + params.Encode(), nil
}

// ExchangeUser 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2）
func (s *SocialService) ExchangeUser(typ, code, redirectURI string) (*model.SocialUser, error) {
	c, err := s.getClient(typ)
	if err != nil {
		return nil, err
	}
	// 1. 换 token
	form := url.Values{}
	form.Set("client_id", c.ClientID)
	form.Set("client_secret", c.ClientSecret)
	form.Set("code", code)
	form.Set("grant_type", "authorization_code")
	form.Set("redirect_uri", redirectURI)
	tokenJSON, err := s.postForm(c.TokenURL, form)
	if err != nil {
		return nil, err
	}
	accessToken, _ := tokenJSON["access_token"].(string)
	if accessToken == "" {
		return nil, errors.New("获取访问令牌失败")
	}
	// 2. 取用户信息
	userInfo, err := s.getUserInfo(c.UserInfoURL, accessToken)
	if err != nil {
		return nil, err
	}
	openid := fieldStr(userInfo, c.OpenidField)
	if openid == "" {
		return nil, errors.New("获取社交用户标识失败")
	}
	nickname := fieldStr(userInfo, c.NicknameField)
	avatar := fieldStr(userInfo, c.AvatarField)
	rawBytes, _ := json.Marshal(userInfo)

	// 3. upsert social_user
	var social model.SocialUser
	err = s.DB.Where("client_type = ? AND openid = ?", typ, openid).First(&social).Error
	now := time.Now().UTC()
	if err == nil {
		s.DB.Model(&model.SocialUser{}).Where("id = ?", social.ID).Updates(map[string]any{
			"nickname": nickname, "avatar": avatar, "raw_info": string(rawBytes), "update_time": now,
		})
		social.Nickname = nickname
		social.Avatar = avatar
		return &social, nil
	}
	if !errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, err
	}
	social = model.SocialUser{ClientType: typ, Openid: openid, Nickname: nickname, Avatar: avatar, RawInfo: string(rawBytes)}
	social.CreateTime = types.FlexTime{Time: now}
	social.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(&social).Error; err != nil {
		return nil, err
	}
	return &social, nil
}

// ResolveLoginUser 社交登录：换社交用户并解析绑定的后台用户编号，未绑定返回 0
func (s *SocialService) ResolveLoginUser(typ, code, redirectURI string) (int, error) {
	social, err := s.ExchangeUser(typ, code, redirectURI)
	if err != nil {
		return 0, err
	}
	var bind model.SocialUserBind
	if err := s.DB.Where("client_type = ? AND social_user_id = ?", typ, social.ID).First(&bind).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return 0, nil
		}
		return 0, err
	}
	return bind.UserID, nil
}

// Bind 绑定第三方账号到当前用户
func (s *SocialService) Bind(userID int, typ, code, redirectURI string) error {
	social, err := s.ExchangeUser(typ, code, redirectURI)
	if err != nil {
		return err
	}
	var exist model.SocialUserBind
	err = s.DB.Where("client_type = ? AND social_user_id = ?", typ, social.ID).First(&exist).Error
	if err == nil {
		if exist.UserID != userID {
			return errors.New("该社交账号已绑定其他用户")
		}
		return nil
	}
	if !errors.Is(err, gorm.ErrRecordNotFound) {
		return err
	}
	now := time.Now().UTC()
	bind := model.SocialUserBind{UserID: userID, ClientType: typ, SocialUserID: social.ID}
	bind.CreateTime = types.FlexTime{Time: now}
	bind.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(&bind).Error
}

func (s *SocialService) Unbind(userID int, typ string) error {
	return s.DB.Where("user_id = ? AND client_type = ?", userID, typ).Delete(&model.SocialUserBind{}).Error
}

func (s *SocialService) MyBinds(userID int) ([]model.SocialUserBind, error) {
	var rows []model.SocialUserBind
	err := s.DB.Where("user_id = ?", userID).Find(&rows).Error
	return rows, err
}

// ========== 客户端配置 ==========

func (s *SocialService) AddClient(c *model.SocialClient, operator string) error {
	now := time.Now().UTC()
	c.CreateBy, c.UpdateBy = operator, operator
	c.CreateTime = types.FlexTime{Time: now}
	c.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(c).Error
}

func (s *SocialService) UpdateClient(c *model.SocialClient, operator string) error {
	exist, err := s.FindClientByID(c.ID)
	if err != nil {
		return err
	}
	if exist == nil {
		return errors.New("客户端配置不存在")
	}
	secret := c.ClientSecret
	if isMaskedOrEmpty(secret) {
		secret = exist.ClientSecret // 出参打码：留空/回传打码值时保持原值
	}
	return s.DB.Model(&model.SocialClient{}).Where("id = ?", c.ID).Updates(map[string]any{
		"name": c.Name, "type": c.Type, "client_id": c.ClientID, "client_secret": secret,
		"authorize_url": c.AuthorizeURL, "token_url": c.TokenURL, "user_info_url": c.UserInfoURL,
		"scope": c.Scope, "openid_field": c.OpenidField, "nickname_field": c.NicknameField,
		"avatar_field": c.AvatarField, "status": c.Status,
		"update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *SocialService) DeleteClient(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.SocialClient{}).Error
}

func (s *SocialService) ClientList(name, status string, skip, take int) ([]model.SocialClient, int64, error) {
	var rows []model.SocialClient
	var total int64
	q := s.DB.Model(&model.SocialClient{})
	if name != "" {
		q = q.Where("name LIKE ?", "%"+name+"%")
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

func (s *SocialService) FindClientByID(id int) (*model.SocialClient, error) {
	var c model.SocialClient
	if err := s.DB.Where("id = ?", id).First(&c).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &c, nil
}

// ========== HTTP 辅助 ==========

func (s *SocialService) postForm(endpoint string, form url.Values) (map[string]any, error) {
	req, err := http.NewRequest(http.MethodPost, endpoint, strings.NewReader(form.Encode()))
	if err != nil {
		return nil, err
	}
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("Accept", "application/json")
	return doJSON(req)
}

func (s *SocialService) getUserInfo(endpoint, accessToken string) (map[string]any, error) {
	req, err := http.NewRequest(http.MethodGet, endpoint, nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("Authorization", "Bearer "+accessToken)
	req.Header.Set("Accept", "application/json")
	return doJSON(req)
}

func doJSON(req *http.Request) (map[string]any, error) {
	resp, err := httpClient.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	body, err := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if err != nil {
		return nil, err
	}
	out := map[string]any{}
	_ = json.Unmarshal(body, &out)
	return out, nil
}

func fieldStr(m map[string]any, key string) string {
	v, ok := m[key]
	if !ok || v == nil {
		return ""
	}
	if s, ok := v.(string); ok {
		return s
	}
	b, _ := json.Marshal(v)
	return strings.Trim(string(b), "\"")
}

// isMaskedOrEmpty 掩码占位或空（编辑时不覆盖真实密钥），对齐 NestJS isMaskedOrEmpty
func isMaskedOrEmpty(str string) bool {
	return str == "" || strings.Trim(str, "*") == ""
}
