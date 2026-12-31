package handler

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"regexp"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/gin-gonic/gin"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/internal/base/tenant"
)

func newMockGormDB(t *testing.T) (*gorm.DB, sqlmock.Sqlmock) {
	t.Helper()
	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { sqlDB.Close() })
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	return db, mock
}

func invokeNoticeUpdate(h *NoticeHandler, body map[string]any, tenantID *int) (int, map[string]any) {
	gin.SetMode(gin.TestMode)
	raw, _ := json.Marshal(body)
	w := httptest.NewRecorder()
	c, _ := gin.CreateTestContext(w)
	c.Request = httptest.NewRequest(http.MethodPut, "/system/notice", bytes.NewReader(raw))
	c.Request.Header.Set("Content-Type", "application/json")
	if tenantID != nil {
		tenant.SetTenantID(c, *tenantID)
	}
	h.Update(c)
	var resp map[string]any
	_ = json.Unmarshal(w.Body.Bytes(), &resp)
	return w.Code, resp
}

func TestNoticeUpdateDeletedReturnsBusinessErrorWithoutRecreate(t *testing.T) {
	db, mock := newMockGormDB(t)
	h := NewNoticeHandler(db)

	tid := 7
	mock.ExpectBegin()
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_notice` SET")).
		WillReturnResult(sqlmock.NewResult(0, 0))
	mock.ExpectCommit()

	// 影响 0 行时按原租户与 notice_id 条件回查存在性，确认记录已被删除
	mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM `sys_notice` WHERE tenant_id = ? AND notice_id = ?")).
		WithArgs(7, 42).
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(0))

	status, resp := invokeNoticeUpdate(h, map[string]any{
		"noticeId":      42,
		"noticeTitle":   "已被另一窗口删除的公告",
		"noticeType":    "2",
		"noticeContent": "<p>尚未提交的新正文</p>",
		"status":        "0",
	}, &tid)

	if status != http.StatusOK {
		t.Fatalf("http status=%d want 200", status)
	}
	if resp["code"] != float64(500) {
		t.Fatalf("expected business error code=500, got %v", resp)
	}
	if resp["msg"] != "公告不存在或不属于当前租户" {
		t.Fatalf("unexpected error msg: %v", resp["msg"])
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestNoticeUpdateSameSecondUnchangedSucceeds(t *testing.T) {
	db, mock := newMockGormDB(t)
	h := NewNoticeHandler(db)

	tid := 7
	mock.ExpectBegin()
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_notice` SET")).
		WillReturnResult(sqlmock.NewResult(0, 0))
	mock.ExpectCommit()

	// 同秒原样提交：MySQL RowsAffected=0，但按原条件回查 count=1，不得误报已删除
	mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM `sys_notice` WHERE tenant_id = ? AND notice_id = ?")).
		WithArgs(7, 42).
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(1))

	status, resp := invokeNoticeUpdate(h, map[string]any{
		"noticeId":      42,
		"noticeTitle":   "未改动标题",
		"noticeType":    "1",
		"noticeContent": "<p>原样正文</p>",
		"status":        "0",
	}, &tid)

	if status != http.StatusOK || resp["code"] != float64(200) {
		t.Fatalf("expected unchanged existing notice update to succeed, status=%d resp=%v", status, resp)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestNoticeUpdateChangedRowSkipsExistenceRecheck(t *testing.T) {
	db, mock := newMockGormDB(t)
	h := NewNoticeHandler(db)

	mock.ExpectBegin()
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_notice` SET")).
		WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectCommit()

	status, resp := invokeNoticeUpdate(h, map[string]any{
		"noticeId":      9,
		"noticeTitle":   "更新后标题",
		"noticeType":    "2",
		"noticeContent": "<p>新正文</p>",
		"status":        "0",
	}, nil)

	if status != http.StatusOK || resp["code"] != float64(200) {
		t.Fatalf("expected changed notice update to succeed, status=%d resp=%v", status, resp)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
