package service

import (
	"regexp"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"
)

func openMockGorm(t *testing.T) (*gorm.DB, sqlmock.Sqlmock, func()) {
	t.Helper()
	sqlDB, mock, err := sqlmock.New()
	if err != nil {
		t.Fatalf("sqlmock: %v", err)
	}
	gdb, err := gorm.Open(mysql.New(mysql.Config{
		Conn:                      sqlDB,
		SkipInitializeWithVersion: true,
	}), &gorm.Config{})
	if err != nil {
		_ = sqlDB.Close()
		t.Fatalf("gorm open: %v", err)
	}
	return gdb, mock, func() { _ = sqlDB.Close() }
}

func TestDeptService_UpdateUsesExactMpathPrefixRewrite(t *testing.T) {
	gdb, mock, cleanup := openMockGorm(t)
	defer cleanup()

	svc := NewDeptService(gdb)
	tid := 2

	// 1. 查新父部门 (dept_id = 9, mpath = "9.")
	mock.ExpectQuery(regexp.QuoteMeta("SELECT * FROM `sys_dept` WHERE dept_id = ? AND tenant_id = ?")).
		WithArgs(9, 2, 1).
		WillReturnRows(sqlmock.NewRows([]string{"dept_id", "mpath", "tenant_id"}).AddRow(9, "9.", 2))

	mock.ExpectBegin()
	// 2. 校验目标部门归属当前租户
	mock.ExpectQuery(regexp.QuoteMeta("SELECT count(*) FROM `sys_dept` WHERE dept_id = ? AND tenant_id = ?")).
		WithArgs(1, 2).
		WillReturnRows(sqlmock.NewRows([]string{"count"}).AddRow(1))
	// 3. 查旧 mpath = "1."
	mock.ExpectQuery(regexp.QuoteMeta("SELECT mpath FROM `sys_dept` WHERE dept_id = ? LIMIT ?")).
		WithArgs(1, 1).
		WillReturnRows(sqlmock.NewRows([]string{"mpath"}).AddRow("1."))
	// 4. 更新自身基础字段
	mock.ExpectExec("UPDATE `sys_dept` SET").
		WillReturnResult(sqlmock.NewResult(0, 1))
	// 5. 更新自身 mpath = "9.1."
	mock.ExpectExec(regexp.QuoteMeta("UPDATE `sys_dept` SET `mpath`=? WHERE dept_id = ?")).
		WithArgs("9.1.", 1).
		WillReturnResult(sqlmock.NewResult(0, 1))
	// 6. 关键断言：子部门必须使用 CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) 精确前缀替换，而非 REPLACE
	mock.ExpectExec(regexp.QuoteMeta("UPDATE sys_dept SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND dept_id != ?")).
		WithArgs("9.1.", "1.", "1.%", 1).
		WillReturnResult(sqlmock.NewResult(0, 2))
	mock.ExpectCommit()

	if err := svc.AddOrUpdate(9, 1, "总部", "Alice", "", "", "0", "", "admin", 1, &tid); err != nil {
		t.Fatalf("AddOrUpdate failed: %v", err)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatalf("unmet sqlmock expectations: %v", err)
	}
}

func TestDeptService_TenantIsolationInTreeAndExclude(t *testing.T) {
	gdb, mock, cleanup := openMockGorm(t)
	defer cleanup()

	svc := NewDeptService(gdb)
	tid := 7

	// ListExclude 必须带 tenant_id = 7
	mock.ExpectQuery("SELECT .* FROM `sys_dept` WHERE del_flag = '0' AND concat\\('\\.',mpath\\) NOT LIKE \\? AND tenant_id = \\?").
		WithArgs("%.1.%", 7).
		WillReturnRows(sqlmock.NewRows([]string{"deptId", "deptName"}).AddRow(2, "研发"))
	if _, err := svc.ListExclude(1, &tid); err != nil {
		t.Fatalf("ListExclude: %v", err)
	}

	// DeptTreeByRoleID 的树查询和 checkedKeys 查询都必须带 tenant_id = 7
	mock.ExpectQuery("SELECT dept\\.dept_id, dept\\.dept_name, dept\\.parent_dept_id FROM sys_dept AS dept .* WHERE dept\\.del_flag = '0' AND dept\\.tenant_id = \\?").
		WithArgs(7).
		WillReturnRows(sqlmock.NewRows([]string{"dept_id", "dept_name", "parent_dept_id"}).AddRow(2, "研发", 0))
	mock.ExpectQuery("SELECT d\\.dept_id FROM sys_dept AS d INNER JOIN sys_role_dept rd ON rd\\.dept_id = d\\.dept_id WHERE \\(rd\\.role_id = \\? AND d\\.del_flag = '0'\\) AND d\\.tenant_id = \\?").
		WithArgs(5, 7).
		WillReturnRows(sqlmock.NewRows([]string{"dept_id"}).AddRow(2))
	if _, err := svc.DeptTreeByRoleID(5, &tid); err != nil {
		t.Fatalf("DeptTreeByRoleID: %v", err)
	}

	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatalf("unmet sqlmock expectations: %v", err)
	}
}
