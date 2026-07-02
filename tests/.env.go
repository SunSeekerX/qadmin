# ===== 测试 Go 后端 (server_go/) =====
BASE_URL=http://localhost:9711
API_PREFIX=/api-go
# 被测后端标识（按端隔离测试数据 qa_test_go_，三端并发写互不撞唯一键）
BACKEND=go

TENANT_ID=0
ADMIN_USERNAME=admin
ADMIN_PASSWORD=admin123

DB_HOST=localhost
DB_PORT=43306
DB_USER=root
DB_PASSWORD=
DB_DATABASE=qadmin_dev

REDIS_HOST=localhost
REDIS_PORT=46379
REDIS_DB=0
REDIS_PASSWORD=
