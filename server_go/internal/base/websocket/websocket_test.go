package websocket

import (
	"context"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	ws "github.com/gorilla/websocket"
	"gorm.io/driver/mysql"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/middleware"
	"server_go/internal/base/rediskey"
	"server_go/pkg/jwt"
	rds "server_go/pkg/redis"
)

func TestRevokedSessionRejectsHandshakeAndConnectedPush(t *testing.T) {
	store := miniredis.RunT(t)
	client := redis.NewClient(&redis.Options{Addr: store.Addr()})
	t.Cleanup(func() { client.Close() })
	previousRedis, previousPeriod := rds.Client, config.C.App.TokenPeriod
	rds.Client, config.C.App.TokenPeriod = client, 60
	t.Cleanup(func() { rds.Client, config.C.App.TokenPeriod = previousRedis, previousPeriod })
	jwt.Init("websocket-test-only-key")
	token, err := jwt.GenerateToken(7, 3, "ws-session", 0)
	if err != nil {
		t.Fatal(err)
	}
	store.Set(rediskey.AdminToken(7), token)
	store.Set(rediskey.AdminVersion(7), "3")
	sql, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { sql.Close() })
	db, err := gorm.Open(mysql.New(mysql.Config{Conn: sql, SkipInitializeWithVersion: true}), &gorm.Config{DisableAutomaticPing: true})
	if err != nil {
		t.Fatal(err)
	}
	// 握手及两次有效推送都必须重新查询用户当前状态。
	for i := 0; i < 3; i++ {
		mock.ExpectQuery("SELECT tenant_id, status, del_flag FROM `sys_user`").WithArgs(7, 1).
			WillReturnRows(sqlmock.NewRows([]string{"tenant_id", "status", "del_flag"}).AddRow(0, "0", "0"))
	}
	hub := newHub(func(value string, touch bool) (*middleware.AdminSession, error) {
		return middleware.ValidateSession(context.Background(), db, value, touch)
	})
	router := gin.New()
	router.GET("/ws", hub.handle)
	server := httptest.NewServer(router)
	t.Cleanup(server.Close)
	url := "ws" + strings.TrimPrefix(server.URL, "http") + "/ws?token=" + token
	conn, response, err := ws.DefaultDialer.Dial(url, nil)
	if err != nil {
		t.Fatalf("valid handshake: %v, response=%v", err, response)
	}
	t.Cleanup(func() { conn.Close() })
	deadline := time.Now().Add(time.Second)
	for hub.OnlineUserCount() == 0 && time.Now().Before(deadline) {
		time.Sleep(time.Millisecond)
	}
	for _, broadcast := range []bool{false, true} {
		if broadcast {
			hub.Broadcast("test", "valid")
		} else {
			hub.SendToUser(7, "test", "valid")
		}
		conn.SetReadDeadline(time.Now().Add(time.Second))
		if _, body, err := conn.ReadMessage(); err != nil || !strings.Contains(string(body), "valid") {
			t.Fatalf("valid session delivery: %s %v", body, err)
		}
	}
	store.Del(rediskey.AdminToken(7))
	hub.SendToUser(7, "test", "must-not-arrive")
	conn.SetReadDeadline(time.Now().Add(time.Second))
	if _, body, err := conn.ReadMessage(); err == nil {
		t.Fatalf("revoked connection received: %s", body)
	}
	denied, response, err := ws.DefaultDialer.Dial(url, nil)
	if denied != nil {
		denied.Close()
	}
	if response != nil {
		response.Body.Close()
	}
	if err == nil || response == nil || response.StatusCode != 401 {
		t.Fatalf("revoked handshake accepted: response=%v err=%v", response, err)
	}
	if err := mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}
