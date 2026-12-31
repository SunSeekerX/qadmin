package handler

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	"server_go/pkg/jwt"
	"server_go/pkg/response"
)

func (h *MonitorHandler) StopDashboardStream() { h.dashboardFeed.stop(nil) }

func (h *MonitorHandler) DashboardStream(c *gin.Context) {
	h.streamDashboard(c, false)
}

func (h *MonitorHandler) WorkerStream(c *gin.Context) {
	h.streamDashboard(c, true)
}

func workerDashboardFrame(frame dashboardFrame) (dashboardFrame, error) {
	var fields map[string]json.RawMessage
	if err := json.Unmarshal(frame.data, &fields); err != nil {
		return dashboardFrame{}, err
	}
	cluster, exists := fields["cluster"]
	if !exists {
		frame.data = nil
		return frame, nil
	}
	value, err := json.Marshal(map[string]json.RawMessage{"cluster": cluster})
	frame.data = value
	return frame, err
}

func (h *MonitorHandler) streamDashboard(c *gin.Context, workerOnly bool) {
	ctx, cancel := context.WithCancel(c.Request.Context())
	defer cancel()
	token := c.GetString("token")
	claims, err := jwt.ParseToken(token)
	if err != nil {
		response.Unauthorized(c, "登录状态已过期")
		return
	}
	if claims.ExpiresAt != nil {
		expiry := time.AfterFunc(max(0, time.Until(claims.ExpiresAt.Time)), cancel)
		defer expiry.Stop()
	}
	touchInterval := claims.StreamTouchInterval()
	nextTouch := time.Now().Add(touchInterval)
	valid := func() bool {
		now := time.Now()
		touch := !now.Before(nextTouch)
		if _, err := middleware.ValidateSession(ctx, h.MonitorSvc.DB, token, touch); err != nil {
			return false
		}
		if touch {
			nextTouch = now.Add(touchInterval)
		}
		permission := "monitor:dashboard:query"
		if workerOnly {
			permission = "monitor:resource:list"
		}
		allowed, err := middleware.UserHasPermissions(ctx, claims.UserID, []string{permission}, "OR")
		return err == nil && allowed
	}
	frames, unsubscribe := h.dashboardFeed.subscribe()
	defer unsubscribe()
	c.Header("Content-Type", "text/event-stream")
	c.Header("Cache-Control", "no-cache, no-transform")
	c.Header("X-Accel-Buffering", "no")
	write := func(value string) bool {
		if !valid() {
			return false
		}
		if err := http.NewResponseController(c.Writer).SetWriteDeadline(time.Now().Add(30 * time.Second)); err != nil && !errors.Is(err, http.ErrNotSupported) {
			dashboardLog.Errorf("stream deadline: %+v", err)
			return false
		}
		if _, err := fmt.Fprint(c.Writer, value); err != nil {
			return false
		}
		c.Writer.Flush()
		return true
	}
	heartbeat := time.NewTicker(15 * time.Second)
	defer heartbeat.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case frame, ok := <-frames:
			if !ok {
				return
			}
			if workerOnly {
				frame, err = workerDashboardFrame(frame)
				if err != nil {
					dashboardLog.Errorf("worker stream frame: %+v", err)
					return
				}
				if frame.data == nil {
					continue
				}
			}
			if !write(fmt.Sprintf("event: %s\ndata: %s\n\n", frame.event, frame.data)) {
				return
			}
		case <-heartbeat.C:
			if !write(": heartbeat\n\n") {
				return
			}
		}
	}
}
