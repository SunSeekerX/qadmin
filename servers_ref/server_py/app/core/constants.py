# 常量：对齐 NestJS src/common/constants.ts（元数据键 + Redis 前缀）

# ========== 装饰器/元数据键 ==========
KEEP_KEY = "common:keep"
PUBLIC_KEY = "common:publuc"  # 拼写对齐 NestJS 原值，勿改
PERMISSION_KEY = "common:permission"
ROLES_KEY = "common:roles"
LOG_KEY = "common:log"
DATASCOPE_KEY = "common:dataScope"
TENANT_IGNORE_KEY = "common:tenantIgnore"
REPEAT_SUBMIT_KEY = "common:repeatSubmit"

# ========== Redis 前缀（逐字对齐 NestJS sys_redis_keys.ts，全 qadmin: 前缀）==========
CAPTCHA_IMG_KEY = "qadmin:captcha"
USER_TOKEN_KEY = "qadmin:admin:token"
USER_VERSION_KEY = "qadmin:admin:version"

# ========== 操作日志 businessType（对齐 decorators.ts）==========
# 2新增 3修改 4删除 5授权 6导出 7导入 8强退 9清空
BIZ_INSERT = "2"
BIZ_UPDATE = "3"
BIZ_DELETE = "4"
BIZ_GRANT = "5"
BIZ_EXPORT = "6"
BIZ_IMPORT = "7"
BIZ_FORCE = "8"
BIZ_CLEAN = "9"
