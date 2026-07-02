package proxyhandler

import "server_go/pkg/types"

// CreateProxyReq 新增代理请求
type CreateProxyReq struct {
	Name                 string        `json:"name" binding:"required"`
	URL                  string        `json:"url" binding:"required"`
	Remark               string        `json:"remark"`
	BaseWeight           *int          `json:"baseWeight"`
	Tier                 *int          `json:"tier"`
	SoftConcurrencyLimit *int          `json:"softConcurrencyLimit"`
	HardConcurrencyLimit *int          `json:"hardConcurrencyLimit"`
	TransportConfig      types.JSONMap `json:"transportConfig"`
}

// BatchCreateReq 批量新增代理请求
type BatchCreateReq struct {
	Items []BatchCreateItem `json:"items"`
}

// BatchCreateItem 批量新增代理单项
type BatchCreateItem struct {
	Name string `json:"name"`
	URL  string `json:"url"`
}

// BatchCheckURLsReq 批量检查 URL 请求
type BatchCheckURLsReq struct {
	URLs []string `json:"urls"`
}

// CreateGroupReq 新增代理分组请求
type CreateGroupReq struct {
	Name            string        `json:"name" binding:"required"`
	Description     *string       `json:"description"`
	Status          *int          `json:"status"`
	Sort            *int          `json:"sort"`
	TransportConfig types.JSONMap `json:"transportConfig"`
}

// SetProxyGroupsReq 设置代理分组关联请求
type SetProxyGroupsReq struct {
	GroupIDs []int `json:"groupIds"`
}

// BatchGetProxyGroupsReq 批量获取代理分组关联请求
type BatchGetProxyGroupsReq struct {
	ProxyIDs []int `json:"proxyIds"`
}

// TestTlsProfileReq TLS 指纹测试请求
type TestTlsProfileReq struct {
	Host      string `json:"host"`
	Port      int    `json:"port"`
	ProfileID *int   `json:"profileId"`
}
