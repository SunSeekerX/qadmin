package handler

import (
	"encoding/json"
	"testing"
)

func TestWorkerDashboardFrameOnlyContainsAuthorizedCluster(t *testing.T) {
	frame, err := workerDashboardFrame(dashboardFrame{event: "snapshot", data: []byte(`{"server":{"secret":"hidden"},"mysql":{"connections":1},"cluster":{"workers":[{"id":"one"}],"metrics":{}}}`)})
	if err != nil {
		t.Fatal(err)
	}
	var fields map[string]json.RawMessage
	if err := json.Unmarshal(frame.data, &fields); err != nil {
		t.Fatal(err)
	}
	if len(fields) != 1 || fields["cluster"] == nil || frame.event != "snapshot" {
		t.Fatalf("unexpected worker frame %s", frame.data)
	}
	frame, err = workerDashboardFrame(dashboardFrame{event: "patch", data: []byte(`{"mysql":{"connections":2}}`)})
	if err != nil || frame.data != nil {
		t.Fatalf("unrelated patches must not escape worker stream: %s %v", frame.data, err)
	}
	frame, err = workerDashboardFrame(dashboardFrame{event: "patch", data: []byte(`{"cluster":{"workers":[],"metrics":{}}}`)})
	if err != nil || frame.event != "patch" || len(frame.data) == 0 {
		t.Fatalf("worker changes must be delivered: %s %v", frame.data, err)
	}
}
