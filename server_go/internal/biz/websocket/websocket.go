package websocket

import (
	"encoding/json"
	"net/http"
	"os"
	"sync"

	"github.com/gin-gonic/gin"
	"github.com/gorilla/websocket"

	"server_go/pkg/events"
	"server_go/pkg/jwt"
)

// 原生 WebSocket 推送，对齐 NestJS WebsocketService。
// 握手用 JWT 认证（token 取 query ?token= 或 Sec-WebSocket-Protocol），维护 userId→连接集合做定向推送。
// 局限：userSockets 为单实例内存态，多实例定向推送需自行接 Redis 广播。
// 启用：WEBSOCKET_ENABLE=true（默认关闭，对齐 NestJS 三步开关的运行时部分）。

var wsEnable = os.Getenv("WEBSOCKET_ENABLE") == "true"

var upgrader = websocket.Upgrader{
	CheckOrigin: func(r *http.Request) bool { return true },
}

// Hub 管理 userId→连接集合
type Hub struct {
	mu          sync.RWMutex
	userSockets map[int]map[*websocket.Conn]bool
}

func newHub() *Hub {
	return &Hub{userSockets: map[int]map[*websocket.Conn]bool{}}
}

func (h *Hub) add(userID int, conn *websocket.Conn) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.userSockets[userID] == nil {
		h.userSockets[userID] = map[*websocket.Conn]bool{}
	}
	h.userSockets[userID][conn] = true
}

func (h *Hub) remove(userID int, conn *websocket.Conn) {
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
	conns := make([]*websocket.Conn, 0, len(set))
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
		_ = c.WriteMessage(websocket.TextMessage, payload)
	}
}

// Broadcast 广播给所有在线连接（对齐 NestJS WebsocketService.broadcast）
func (h *Hub) Broadcast(event string, data any) {
	h.mu.RLock()
	conns := make([]*websocket.Conn, 0)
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
		_ = c.WriteMessage(websocket.TextMessage, payload)
	}
}

// OnlineUserCount 当前在线用户数
func (h *Hub) OnlineUserCount() int {
	h.mu.RLock()
	defer h.mu.RUnlock()
	return len(h.userSockets)
}

var hub = newHub()

// handle WebSocket 握手 + 连接维护
func handle(c *gin.Context) {
	token := c.Query("token")
	if token == "" {
		token = c.GetHeader("Sec-WebSocket-Protocol")
	}
	if token == "" {
		c.AbortWithStatus(http.StatusUnauthorized)
		return
	}
	claims, err := jwt.ParseToken(token)
	if err != nil {
		c.AbortWithStatus(http.StatusUnauthorized)
		return
	}
	conn, err := upgrader.Upgrade(c.Writer, c.Request, nil)
	if err != nil {
		return
	}
	userID := claims.UserID
	hub.add(userID, conn)
	defer func() {
		hub.remove(userID, conn)
		conn.Close()
	}()
	// 读循环：仅用于检测关闭（本服务只推送、不处理上行消息）
	for {
		if _, _, err := conn.ReadMessage(); err != nil {
			break
		}
	}
}

// RegisterRoutes 注册 /ws 路由并订阅 notify 事件（WEBSOCKET_ENABLE=true 时生效）。
// 挂在 api 根组（公开，握手内自行 JWT 认证）。
func RegisterRoutes(public *gin.RouterGroup) {
	if !wsEnable {
		return
	}
	public.GET("/ws", handle)
	// 订阅站内信事件 → 定向推送
	events.OnNotify(func(p events.NotifyPayload) {
		hub.SendToUser(p.UserID, "notify", map[string]any{"content": p.Content})
	})
}
