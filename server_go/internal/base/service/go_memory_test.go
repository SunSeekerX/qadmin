package service

import (
	"context"
	"runtime/debug"
	"testing"

	"github.com/DATA-DOG/go-sqlmock"
	"go.uber.org/zap"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/pkg/logger"
)

func TestGoMemoryReloadAppliesPersistedLimitAndRestoresStartup(t *testing.T) {
	if logger.L == nil {
		logger.L = zap.NewNop().Sugar()
	}
	previous := debug.SetMemoryLimit(-1)
	t.Cleanup(func() { debug.SetMemoryLimit(previous) })
	connection, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = connection.Close() })
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: connection, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	service := &GoMemoryService{db: db, startupLimit: 3400 << 20}
	for _, value := range []string{"6144", "0"} {
		mock.ExpectQuery("SELECT .*sys_config").WithArgs(goMemoryConfigKey, 1).WillReturnRows(sqlmock.NewRows([]string{"config_value"}).AddRow(value))
		if err := service.refresh(context.Background()); err != nil {
			t.Fatal(err)
		}
		want := int64(6144 << 20)
		if value == "0" {
			want = 3400 << 20
		}
		if got := debug.SetMemoryLimit(-1); got != want {
			t.Fatalf("value=%s got=%d want=%d", value, got, want)
		}
	}
	// 外部参数页写入无效值时,保留正在生效的上限并报告错误.
	for _, value := range []string{"-1", "6GiB", "8589934592"} {
		mock.ExpectQuery("SELECT .*sys_config").WithArgs(goMemoryConfigKey, 1).WillReturnRows(sqlmock.NewRows([]string{"config_value"}).AddRow(value))
		if err := service.refresh(context.Background()); err == nil {
			t.Fatalf("accepted invalid config %q", value)
		}
		if got := debug.SetMemoryLimit(-1); got != 3400<<20 {
			t.Fatalf("invalid config changed runtime to %d", got)
		}
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
