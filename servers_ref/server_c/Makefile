# qadmin server_c —— libmicrohttpd 手搓后端（目录分层已对齐 NestJS / server_cpp）
# 生产交付原生二进制；本机编译困难故主走 Docker（见 Dockerfile.dev / make dev-up）
#
# 依赖（Debian/Ubuntu 包名）：
#   libmicrohttpd-dev libhiredis-dev libmysqlclient-dev|default-libmysqlclient-dev
#   libcjson-dev libjwt-dev  + libbcrypt（源码编译，见 Dockerfile.dev）
#
# 直接编译：make            产物 build/qadmin_c
# Docker 开发：make dev-up   make dev-logs   make dev-rebuild

CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11 -D_GNU_SOURCE -Isrc
LDFLAGS ?=
LIBS = -lmicrohttpd -lhiredis -lmysqlclient -lcjson -ljwt -ljansson -lbcrypt -lcrypto -lpthread -lcurl -lm

SRC = $(shell find src -name '*.c')
OBJ = $(SRC:.c=.o)
BIN = build/qadmin_c

COMPOSE := docker compose -f docker-compose.dev.yml

.PHONY: all clean dev-build dev-up dev-down dev-rebuild dev-logs dev-restart dev-sh dev-ps help

all: $(BIN)

$(BIN): $(OBJ)
	@mkdir -p build
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(BIN)

# ===== Docker 开发（本机零工具链，容器内编译+运行）=====
dev-build: ## 构建 dev 镜像
	$(COMPOSE) build

dev-up: ## 启动 dev 容器
	$(COMPOSE) up -d

dev-down: ## 停止 dev 容器
	$(COMPOSE) down

dev-rebuild: ## 重打镜像(no-cache) + 重起
	$(COMPOSE) build --no-cache
	$(COMPOSE) up -d --force-recreate

dev-logs: ## 跟随日志
	$(COMPOSE) logs -f

dev-restart: ## 重启容器
	$(COMPOSE) restart

dev-sh: ## 进容器 shell
	$(COMPOSE) exec server_c sh

dev-ps: ## 查看状态
	$(COMPOSE) ps

help: ## 显示帮助
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' $(MAKEFILE_LIST) | awk 'BEGIN {FS = ":.*?## "}; {printf "  \033[36m%-12s\033[0m %s\n", $$1, $$2}'

.DEFAULT_GOAL := help
