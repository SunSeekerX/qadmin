package service

import (
	"regexp"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	goredis "github.com/go-redis/redis/v8"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
)

func setupDictServiceTest(t *testing.T) (*DictService, sqlmock.Sqlmock, *miniredis.Miniredis) {
	t.Helper()
	mr := miniredis.RunT(t)
	prevClient := rds.Client
	client := goredis.NewClient(&goredis.Options{Addr: mr.Addr()})
	rds.Client = client
	t.Cleanup(func() {
		rds.Client = prevClient
		_ = client.Close()
	})

	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { sqlDB.Close() })
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sqlDB, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	return NewDictService(db), mock, mr
}

func TestDictTypeDeleteChecksUsageAfterLock(t *testing.T) {
	svc, mock, mr := setupDictServiceTest(t)
	key := rediskey.SysDict("kind")
	_ = mr.Set(key, "[]")
	mock.ExpectBegin()
	mock.ExpectQuery("SELECT .*sys_dict_type.*ORDER BY dict_id FOR UPDATE").
		WillReturnRows(sqlmock.NewRows([]string{"dict_id", "dict_type", "dict_name"}).AddRow(9, "kind", "Kind"))
	mock.ExpectQuery("SELECT DISTINCT .*dict_type_dict_id.*sys_dict_data").
		WillReturnRows(sqlmock.NewRows([]string{"dict_type_dict_id"}).AddRow(9))
	mock.ExpectRollback()
	if err := svc.DeleteTypes([]int{9}); err == nil || !mr.Exists(key) {
		t.Fatal("referenced type must not be deleted or invalidated")
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestDictVersionResetDuringColdRead(t *testing.T) {
	svc, mock, mr := setupDictServiceTest(t)
	key := rediskey.SysDict("kind")
	mock.ExpectQuery("FROM sys_dict_data AS d").WithArgs("Kind ").
		WillReturnRows(sqlmock.NewRows([]string{"dict_data", "dict_label", "status"}).AddRow(1, "old", "0"))
	err := svc.DB.Callback().Query().After("gorm:query").Register("test:clear", func(*gorm.DB) {
		svc.invalidateDictCache("kind")
		mr.Del(rediskey.SysDictVersion)
		_ = mr.Set(key, `[{"dictLabel":"new"}]`)
	})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := svc.ListDataByType("Kind "); err != nil {
		t.Fatal(err)
	}
	if rediskey.SysDict("Kind ") != key {
		t.Fatal("alternate casing created an independent cache entry")
	}
	fresh, err := svc.ListDataByType("kind")
	if err != nil || len(fresh) != 1 || fresh[0].DictLabel != "new" {
		t.Fatalf("version reset allowed stale fill: %v %v", fresh, err)
	}
	svc.invalidateDictCache("KIND")
	if mr.Exists(key) {
		t.Fatal("case variant missed invalidation")
	}
}

func TestDictLateReadCannotOverwriteFreshCache(t *testing.T) {
	svc, mock, mr := setupDictServiceTest(t)
	key := rediskey.SysDict("kind")
	mock.ExpectQuery("FROM sys_dict_data AS d").WithArgs("kind").
		WillReturnRows(sqlmock.NewRows([]string{"dict_data", "dict_label", "status"}).AddRow(1, "old", "0"))
	err := svc.DB.Callback().Query().After("gorm:query").Register("test:invalidate", func(*gorm.DB) {
		svc.invalidateDictCache("kind")
		_ = mr.Set(key, `[{"dictLabel":"new"}]`)
	})
	if err != nil {
		t.Fatal(err)
	}
	old, err := svc.ListDataByType("kind")
	if err != nil || len(old) != 1 || old[0].DictLabel != "old" {
		t.Fatalf("expected stale DB snapshot: %v %v", old, err)
	}
	fresh, err := svc.ListDataByType("kind")
	if err != nil || len(fresh) != 1 || fresh[0].DictLabel != "new" {
		t.Fatalf("late cold read replaced fresh data: %v %v", fresh, err)
	}
}

func TestDictMutationsInvalidateCacheAndServeFreshValues(t *testing.T) {
	svc, mock, mr := setupDictServiceTest(t)

	// 1. 预热 sys_notice_type 与 unrelated_type 缓存
	noticeKey := rediskey.SysDict("sys_notice_type")
	otherKey := rediskey.SysDict("unrelated_type")
	_ = mr.Set(noticeKey, `[{"dictCode":1,"dictLabel":"旧通知","dictValue":"1","dictType":"sys_notice_type","status":"0"}]`)
	_ = mr.Set(otherKey, `[{"dictCode":9,"dictLabel":"保持缓存","dictValue":"9","dictType":"unrelated_type","status":"0"}]`)

	// 2. 更新字典项标签：自动失效 sys_notice_type，不影响其他字典
	mock.ExpectBegin()
	mock.ExpectQuery("SELECT .*dict_type_dict_id.*sys_dict_data.*FOR UPDATE").
		WithArgs(1, 1).
		WillReturnRows(sqlmock.NewRows([]string{"dict_type_dict_id"}).AddRow(10))
	mock.ExpectQuery("SELECT dict_type FROM .*sys_dict_type.*FOR SHARE").
		WithArgs(10, 1).
		WillReturnRows(sqlmock.NewRows([]string{"dict_type"}).AddRow("sys_notice_type"))
	mock.ExpectQuery(regexp.QuoteMeta("SELECT dict_id FROM `sys_dict_type` WHERE dict_type = ? LIMIT ? FOR SHARE")).
		WithArgs("sys_notice_type", 1).
		WillReturnRows(sqlmock.NewRows([]string{"dict_id"}).AddRow(10))
	mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM `sys_dict_data` WHERE dict_value = ? AND dict_type_dict_id = ? AND dict_data != ?")).
		WithArgs("1", 10, 1).
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(0))
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_dict_data` SET")).
		WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectCommit()

	if err := svc.UpdateData(&basemodel.SysDictData{
		DictCode:  1,
		DictType:  "sys_notice_type",
		DictLabel: "新通知",
		DictValue: "1",
		Status:    "0",
	}); err != nil {
		t.Fatalf("UpdateData failed: %v", err)
	}
	if mr.Exists(noticeKey) {
		t.Fatalf("expected %s invalidated after UpdateData", noticeKey)
	}
	if !mr.Exists(otherKey) {
		t.Fatalf("unrelated key %s must remain cached", otherKey)
	}

	// 3. 再次读取无需手动刷新，直接回源拿新值并回填
	mock.ExpectQuery(regexp.QuoteMeta("FROM sys_dict_data AS d INNER JOIN sys_dict_type AS t")).
		WithArgs("sys_notice_type").
		WillReturnRows(sqlmock.NewRows([]string{"dict_data", "dict_label", "dict_value", "status"}).
			AddRow(1, "新通知", "1", "0"))
	rows, err := svc.ListDataByType("sys_notice_type")
	if err != nil {
		t.Fatalf("ListDataByType failed: %v", err)
	}
	if len(rows) != 1 || rows[0].DictLabel != "新通知" {
		t.Fatalf("expected fresh label 新通知, got %+v", rows)
	}

	// 4. 删除字典项：按受影响类型失效缓存
	mock.ExpectBegin()
	mock.ExpectQuery(regexp.QuoteMeta("SELECT t.dict_type FROM sys_dict_data AS d INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id WHERE d.dict_data IN (?) FOR UPDATE")).
		WithArgs(1).
		WillReturnRows(sqlmock.NewRows([]string{"dict_type"}).AddRow("sys_notice_type"))
	mock.ExpectExec(regexp.QuoteMeta("DELETE FROM `sys_dict_data` WHERE dict_data IN (?)")).
		WithArgs(1).
		WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectCommit()

	if err := svc.DeleteData([]int{1}); err != nil {
		t.Fatalf("DeleteData failed: %v", err)
	}
	if mr.Exists(noticeKey) {
		t.Fatalf("expected %s invalidated after DeleteData", noticeKey)
	}

	// 5. 字典类型改名：新旧类型缓存同时失效
	renamedKey := rediskey.SysDict("sys_notice_kind")
	_ = mr.Set(noticeKey, `[{"dictLabel":"old"}]`)
	_ = mr.Set(renamedKey, `[]`)

	mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM `sys_dict_type` WHERE dict_type = ? AND dict_id != ?")).
		WithArgs("sys_notice_kind", 10).
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(0))
	mock.ExpectBegin()
	mock.ExpectQuery(regexp.QuoteMeta("SELECT `dict_type` FROM `sys_dict_type` WHERE dict_id = ? ORDER BY `sys_dict_type`.`dict_id` LIMIT ? FOR UPDATE")).
		WithArgs(10, 1).
		WillReturnRows(sqlmock.NewRows([]string{"dict_type"}).AddRow("sys_notice_type"))
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_dict_type` SET")).
		WillReturnResult(sqlmock.NewResult(0, 1))
	mock.ExpectCommit()

	if err := svc.UpdateType(&basemodel.SysDictType{
		DictID:   10,
		DictName: "公告分类",
		DictType: "sys_notice_kind",
		Status:   "0",
	}); err != nil {
		t.Fatalf("UpdateType rename failed: %v", err)
	}
	if mr.Exists(noticeKey) || mr.Exists(renamedKey) {
		t.Fatalf("expected both old (%v) and new (%v) keys invalidated on rename", mr.Exists(noticeKey), mr.Exists(renamedKey))
	}

	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
