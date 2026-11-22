package proxyhandler

import (
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/gin-gonic/gin"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/tenant"
	svc "server_go/internal/biz/proxy_pool/service"
	rds "server_go/pkg/redis"
)

func TestProxyNotFoundEnvelope(t *testing.T) {
	response := httptest.NewRecorder()
	ctx, _ := gin.CreateTestContext(response)
	proxyFailure(ctx, fmt.Errorf("lookup: %w", gorm.ErrRecordNotFound), "查询失败")
	var body map[string]interface{}
	if err := json.Unmarshal(response.Body.Bytes(), &body); err != nil {
		t.Fatal(err)
	}
	if response.Code != 200 || body["code"] != float64(500) || body["errCode"] != "NOT_FOUND" {
		t.Fatalf("wrong not-found contract: HTTP %d %s", response.Code, response.Body.String())
	}
}

func TestTlsUpdateCannotMoveTenantOrUpdateForeignProfile(t *testing.T) {
	previousEnabled, previousRedis := config.C.App.TenantEnable, rds.Client
	config.C.App.TenantEnable, rds.Client = true, nil
	t.Cleanup(func() { config.C.App.TenantEnable, rds.Client = previousEnabled, previousRedis })
	for _, own := range []bool{true, false} {
		sql, mock, err := sqlmock.New()
		if err != nil {
			t.Fatal(err)
		}
		db, err := gorm.Open(mysql.New(mysql.Config{Conn: sql, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true, SkipDefaultTransaction: true})
		if err != nil {
			t.Fatal(err)
		}
		rows := sqlmock.NewRows([]string{"id", "tenant_id", "name"})
		if own {
			rows.AddRow(9, 1, "before")
		}
		mock.ExpectQuery("SELECT \\* FROM `biz_tls_fingerprint_profile` WHERE").WithArgs(1, 9, 1).WillReturnRows(rows)
		if own {
			mock.ExpectExec("UPDATE `biz_tls_fingerprint_profile` SET `name`=\\?,`update_time`=\\? WHERE `biz_tls_fingerprint_profile`.`tenant_id` = \\? AND id = \\?").
				WithArgs("after", sqlmock.AnyArg(), 1, 9).WillReturnResult(sqlmock.NewResult(0, 1))
		}
		response := httptest.NewRecorder()
		ctx, _ := gin.CreateTestContext(response)
		ctx.Request = httptest.NewRequest(http.MethodPut, "/proxy/tls-profiles/9", strings.NewReader(`{"name":"after","tenantId":2,"tenant_id":3}`))
		ctx.Request.Header.Set("Content-Type", "application/json")
		ctx.Params = gin.Params{{Key: "id", Value: "9"}}
		tenant.SetTenantID(ctx, 1)
		(&ProxyHandler{PoolSvc: svc.NewProxyPoolService(db)}).UpdateTlsProfile(ctx)
		var body map[string]interface{}
		if err := json.Unmarshal(response.Body.Bytes(), &body); err != nil {
			t.Fatal(err)
		}
		if own && body["code"] != float64(200) {
			t.Fatalf("owner update failed: %s", response.Body.String())
		}
		if !own && body["errCode"] != "NOT_FOUND" {
			t.Fatalf("foreign update result: %s", response.Body.String())
		}
		if err := mock.ExpectationsWereMet(); err != nil {
			t.Fatal(err)
		}
		sql.Close()
	}
}
