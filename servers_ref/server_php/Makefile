# server_php dev Makefile（Docker 容器开发，Workerman 常驻进程）
# 前置：先起 dev 栈 —— 仓库根 `npm run up`

COMPOSE := docker compose -f docker-compose.dev.yml
.PHONY: dev-build dev-up dev-down dev-rebuild dev-logs dev-restart dev-reload dev-sh dev-ps help

dev-build: ## 构建 dev 镜像
	$(COMPOSE) build

dev-up: ## 启动 dev 容器
	$(COMPOSE) up -d

dev-down: ## 停止 dev 容器
	$(COMPOSE) down

dev-rebuild: ## 重打镜像(no-cache) + 刷新匿名卷 + 重起
	$(COMPOSE) build --no-cache
	$(COMPOSE) up -d --force-recreate --renew-anon-volumes

dev-logs: ## 跟随日志
	$(COMPOSE) logs -f

dev-restart: ## 重启容器
	$(COMPOSE) restart

dev-reload: ## Workerman 热重载 PHP 代码（不重启容器）
	$(COMPOSE) exec server_php php start.php reload

dev-sh: ## 进容器 shell
	$(COMPOSE) exec server_php sh

dev-ps: ## 查看状态
	$(COMPOSE) ps

help: ## 显示帮助
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' $(MAKEFILE_LIST) | awk 'BEGIN {FS = ":.*?## "}; {printf "  \033[36m%-12s\033[0m %s\n", $$1, $$2}'

.DEFAULT_GOAL := help
