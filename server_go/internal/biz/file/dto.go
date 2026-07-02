package file

import "server_go/pkg/types"

// ConfigBody 存储配置新增/编辑请求
type ConfigBody struct {
	ID      int           `json:"id"`
	Name    string        `json:"name"`
	Storage string        `json:"storage"`
	Config  types.JSONMap `json:"config"`
	Master  string        `json:"master"`
}
