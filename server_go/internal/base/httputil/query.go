package httputil

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
)

// Page 解析 pageNum/pageSize 查询参数，返回 (skip, take)，保护 pageSize 在 [1, 1000] 范围内（<=0 回退 10）
func Page(c *gin.Context) (int, int) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	if pageSize <= 0 {
		pageSize = 10
	} else if pageSize > 1000 {
		pageSize = 1000
	}
	return (pageNum - 1) * pageSize, pageSize
}

// ParseIDs 将逗号分隔字符串解析为整数切片，逐项去空白并跳过解析失败项
func ParseIDs(raw string) []int {
	var out []int
	for _, p := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {
			out = append(out, n)
		}
	}
	return out
}
