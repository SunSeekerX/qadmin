package model

import "server_go/pkg/types"

// SocialClient 社交登录客户端 social_client，对齐 NestJS SocialClient
type SocialClient struct {
	ID            int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name          string `gorm:"column:name;size:64;default:''" json:"name"`
	Type          string `gorm:"column:type;size:32" json:"type"`
	ClientID      string `gorm:"column:client_id;size:256;default:''" json:"clientId"`
	ClientSecret  string `gorm:"column:client_secret;size:256;default:''" json:"clientSecret"`
	AuthorizeURL  string `gorm:"column:authorize_url;size:512;default:''" json:"authorizeUrl"`
	TokenURL      string `gorm:"column:token_url;size:512;default:''" json:"tokenUrl"`
	UserInfoURL   string `gorm:"column:user_info_url;size:512;default:''" json:"userInfoUrl"`
	Scope         string `gorm:"column:scope;size:128;default:''" json:"scope"`
	OpenidField   string `gorm:"column:openid_field;size:64;default:id" json:"openidField"`
	NicknameField string `gorm:"column:nickname_field;size:64;default:name" json:"nicknameField"`
	AvatarField   string `gorm:"column:avatar_field;size:64;default:avatar_url" json:"avatarField"`
	Status        string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (SocialClient) TableName() string { return "social_client" }

// SocialUser 社交用户 social_user，对齐 NestJS SocialUser
type SocialUser struct {
	ID         int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	ClientType string `gorm:"column:client_type;size:32" json:"clientType"`
	Openid     string `gorm:"column:openid;size:256" json:"openid"`
	Nickname   string `gorm:"column:nickname;size:128;default:''" json:"nickname"`
	Avatar     string `gorm:"column:avatar;size:512;default:''" json:"avatar"`
	RawInfo    string `gorm:"column:raw_info;type:text" json:"rawInfo"`
	types.SysBaseEntity
}

func (SocialUser) TableName() string { return "social_user" }

// SocialUserBind 社交绑定 social_user_bind，对齐 NestJS SocialUserBind
type SocialUserBind struct {
	ID           int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	UserID       int    `gorm:"column:user_id;default:0" json:"userId"`
	ClientType   string `gorm:"column:client_type;size:32" json:"clientType"`
	SocialUserID int    `gorm:"column:social_user_id;default:0" json:"socialUserId"`
	types.SysBaseEntity
}

func (SocialUserBind) TableName() string { return "social_user_bind" }
