package isay

import (
	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	isayhandler "server_go/internal/biz/isay/handler"
	isayservice "server_go/internal/biz/isay/service"
)

func RegisterRoutes(api, auth *gin.RouterGroup, db *gorm.DB) {
	svc := isayservice.NewIsayService(db)
	handler := isayhandler.NewIsayHandler(svc)
	handler.RegisterRoutes(api, auth)
}
