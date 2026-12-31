package websocket

import (
	"context"
	"encoding/json"
	"net/http"
	"sync"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/gorilla/websocket"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	"server_go/pkg/events"
)

// 原生 WebSocket 推送，对齐 NestJS WebsocketService。
// 握手用 JWT 认证（token 取 query ?token= 或 Sec-WebSocket-Protocol），维护 userId→连接集合做定向推送。
// 局限：userSockets 为单实例内存态，多实例定向推送需自行接 Redis 广播。
// 启用：config.yaml app.websocket_enable: true（默认关闭，对齐 NestJS 三步开关的运行时部分）。

var upgrader = websocket.Upgrader{
	CheckOrigin: func(r *http.Request) bool { return true },
}

// Hub 管理 userId→连接集合
type Hub struct {
	mu          sync.RWMutex
	userSockets map[int]map[*socketSession]bool
	validate    func(string, bool) (*middleware.AdminSession, error)
}

type socketSession struct {
	conn  *websocket.Conn
	token string
	mu    sync.Mutex
}

func newHub(validate func(string, bool) (*middleware.AdminSession, error)) *Hub {
	return &Hub{userSockets: map[int]map[*socketSession]bool{}, validate: validate}
}

func (h *Hub) add(userID int, conn *socketSession) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.userSockets[userID] == nil {
		h.userSockets[userID] = map[*socketSession]bool{}
	}
	h.userSockets[userID][conn] = true
}

func (h *Hub) remove(userID int, conn *socketSession) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if set := h.userSockets[userID]; set != nil {
		delete(set, conn)
		if len(set) == 0 {
			delete(h.userSockets, userID)
		}
	}
}

// SendToUser 推送给指定用户的所有连接
func (h *Hub) SendToUser(userID int, event string, data any) {
	h.mu.RLock()
	set := h.userSockets[userID]
	conns := make([]*socketSession, 0, len(set))
	for c := range set {
		conns = append(conns, c)
	}
	h.mu.RUnlock()
	if len(conns) == 0 {
		return
	}
	payload, err := json.Marshal(map[string]any{"event": event, "data": data})
	if err != nil {
		return
	}
	for _, c := range conns {
		h.send(c, payload)
	}
}

// Broadcast 广播给所有在线连接（对齐 NestJS WebsocketService.broadcast）
func (h *Hub) Broadcast(event string, data any) {
	h.mu.RLock()
	conns := make([]*socketSession, 0)
	for _, set := range h.userSockets {
		for c := range set {
			conns = append(conns, c)
		}
	}
	h.mu.RUnlock()
	if len(conns) == 0 {
		return
	}
	payload, err := json.Marshal(map[string]any{"event": event, "data": data})
	if err != nil {
		return
	}
	for _, c := range conns {
		h.send(c, payload)
	}
}

func (h *Hub) send(session *socketSession, payload []byte) {
	session.mu.Lock()
	defer session.mu.Unlock()
	if _, err := h.validate(session.token, false); err != nil {
		session.conn.Close()
		return
	}
	session.conn.SetWriteDeadline(time.Now().Add(5 * time.Second))
	if err := session.conn.WriteMessage(websocket.TextMessage, payload); err != nil {
		session.conn.Close()
	}
}

// OnlineUserCount 当前在线用户数
func (h *Hub) OnlineUserCount() int {
	h.mu.RLock()
	defer h.mu.RUnlock()
	return len(h.userSockets)
}

// handle WebSocket 握手 + 连接维护
func (h *Hub) handle(c *gin.Context) {
	token := c.Query("token")
	if token == "" {
		token = c.GetHeader("Sec-WebSocket-Protocol")
	}
	if token == "" {
		c.AbortWithStatus(http.StatusUnauthorized)
		return
	}
	claims, err := h.validate(token, true)
	if err != nil {
		c.AbortWithStatus(http.StatusUnauthorized)
		return
	}
	conn, err := upgrader.Upgrade(c.Writer, c.Request, nil)
	if err != nil {
		return
	}
	userID := claims.UserID
	session := &socketSession{conn: conn, token: token}
	h.add(userID, session)
	defer func() {
		h.remove(userID, session)
		conn.Close()
	}()
	conn.SetReadDeadline(claims.ExpiresAt.Time)
	done := make(chan struct{})
	defer close(done)
	go func() {
		ticker := time.NewTicker(claims.StreamTouchInterval())
		defer ticker.Stop()
		for {
			select {
			case <-done:
				return
			case <-ticker.C:
				if _, err := h.validate(token, true); err != nil {
					conn.Close()
					return
				}
			}
		}
	}()
	// 读循环：仅用于检测关闭（本服务只推送、不处理上行消息）
	for {
		if _, _, err := conn.ReadMessage(); err != nil {
			break
		}
	}
}

// RegisterRoutes 注册 /ws 路由并订阅 notify 事件（enable=true 时生效）。
// 挂在 api 根组（公开，握手内自行 JWT 认证）。
func RegisterRoutes(public *gin.RouterGroup, enable bool, db *gorm.DB) {
	if !enable {
		return
	}
	hub := newHub(func(token string, touch bool) (*middleware.AdminSession, error) {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		claims, err := middleware.ValidateSession(ctx, db, token, touch)
		if err != nil {
			return nil, err
		}
		if tenant.IsEnabled() {
			if err := tenant.NewTenantService(db.WithContext(ctx), nil).ValidTenant(claims.TenantID); err != nil {
				return nil, err
			}
		}
		return claims, nil
	})
	public.GET("/ws", hub.handle)
	// 订阅站内信事件 → 定向推送
	events.OnNotify(func(p events.NotifyPayload) {
		hub.SendToUser(p.UserID, "notify", map[string]any{"content": p.Content})
	})
}
