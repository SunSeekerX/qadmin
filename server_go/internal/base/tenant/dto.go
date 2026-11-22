package tenant

// TenantBody 租户新增/编辑请求
type TenantBody struct {
	TenantID      int     `json:"tenantId"`
	Name          string  `json:"name"`
	ContactName   string  `json:"contactName"`
	ContactMobile string  `json:"contactMobile"`
	Website       string  `json:"website"`
	Status        string  `json:"status"`
	PackageID     int     `json:"packageId"`
	ExpireTime    *string `json:"expireTime"`
	AccountCount  int     `json:"accountCount"`
	Username      string  `json:"username"`
	Password      string  `json:"password"`
}

// PackageBody 套餐新增/编辑请求
type PackageBody struct {
	PackageID int    `json:"packageId"`
	Name      string `json:"name"`
	Status    string `json:"status"`
	MenuIDs   []int  `json:"menuIds"`
}

// TenantRegisterReq 租户注册请求
type TenantRegisterReq struct {
	Name          string `json:"name"`
	ContactName   string `json:"contactName"`
	ContactMobile string `json:"contactMobile"`
	Username      string `json:"username"`
	Password      string `json:"password"`
	Code          string `json:"code"`
	UUID          string `json:"uuid"`
}
