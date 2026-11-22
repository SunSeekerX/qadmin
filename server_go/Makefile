# server_go Makefile

APP_NAME := server
CMD_DIR := ./cmd/server
BIN_DIR := ./tmp
BIN := $(BIN_DIR)/$(APP_NAME)
.PHONY: build run dev test lint fmt vet tidy clean help schema

schema: ## 从 init.sql 生成跨端结构检查投影（不连接数据库）
	go run ./cmd/schema_baseline

build: ## 编译
	@mkdir -p $(BIN_DIR)
	go build -o $(BIN) $(CMD_DIR)

run: build ## 编译并运行
	$(BIN)

dev: ## 热重载 (需要 air); 分级落盘 server_data/shared/logs/go/ 用 `air -- --dev-log`
	air

test: ## 运行测试
	go test -race -count=1 ./...

lint: ## 静态检查 (需要 golangci-lint)
	golangci-lint run ./...

fmt: ## 格式化
	gofmt -s -w .
	goimports -w .

vet: ## go vet
	go vet ./...

tidy: ## 整理依赖
	go mod tidy

clean: ## 清理构建产物
	rm -rf $(BIN_DIR)

help: ## 显示帮助
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' $(MAKEFILE_LIST) | awk 'BEGIN {FS = ":.*?## "}; {printf "  \033[36m%-10s\033[0m %s\n", $$1, $$2}'

.DEFAULT_GOAL := help
