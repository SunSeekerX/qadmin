package nav

// CategoryBody 分类新增/编辑请求
type CategoryBody struct {
	Name   *string `json:"name"`
	Sort   *int    `json:"sort"`
	Remark *string `json:"remark"`
}

// WebsiteBody 网站新增/编辑请求
type WebsiteBody struct {
	Name        *string `json:"name"`
	Description *string `json:"description"`
	URL         *string `json:"url"`
	Color       *string `json:"color"`
	Sort        *int    `json:"sort"`
	CategoryID  *int    `json:"categoryId"`
	Remark      *string `json:"remark"`
}

// UpdateSortReq 更新排序请求
type UpdateSortReq struct {
	Sort *int `json:"sort"`
}
