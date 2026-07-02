# server_java（qadmin 第四套同构后端）

Spring Boot 3 + MyBatis-Plus，全量对齐 NestJS（../../server/src），作为全功能 API worker 与 NestJS/Go/Rust 共库(MySQL+Redis)共跑。权威语义看 NestJS，端点全集看 ../../server_go/internal/base/routes.go，DB schema 看 ../../server_data/shared/mysql/init.sql（发布即全新，只有 init.sql，无增量迁移）。

## 对齐口径（一律跟 NestJS，不跟 Go/Rust）

三端 Redis key 已分叉成两个会话组 {NestJS} 与 {Go,Rust}，本端跟 NestJS 以便与生产主力共享会话：
- 响应扁平：controller 返回值经 GlobalResponseAdvice 包成 {code,msg,...}。单实体/详情/树/getInfo/getRouters → return DataObj.create(x)（出 data 键）；分页 → return new PageTable(rows,total)（根层 rows+total）；登录 → return Map.of("token",jwt)（根层 token）；纯成功 → return null（{code,msg}）。成功 msg="Ok"。二进制/Excel 端点加 @Keep。
- Redis key：用 SysRedisKeys，全部 qadmin: 全前缀（鉴权 qadmin:admin:token:、配置 qadmin:sys:config:、字典 qadmin:sys:dict:、worker qadmin:workers），逐字对齐 NestJS sys_redis_keys.ts（[人工决策-2026-06-28 19:17:54]）。
- JWT：JwtUtil，claims {userId,pv,sid,tenantId}，HS256。密码 CryptoUtil（纯 bcrypt，salt 字段留空）。pv 改密 set=2（仅 key 存在时）。
- 错误：抛 ApiException(msg)(HTTP200/code500) 或 ApiException(msg,401)(会话/权限)；前端按 body.code 判。
- 时间：实体用 LocalDateTime（UTC 墙钟），Jackson 输出带 Z；DB 存 UTC，查询用 UTC_TIMESTAMP()，北京时间入参后端转 UTC。

## 编码约定

- 分层：modules/<域>/<模块>/，每模块 entity/ + mapper/ + dto/ + <X>Service.java + <X>Controller.java。biz 业务放 biz/。
- 实体继承 BaseEntity（或 TenantBaseEntity：user/role/dept/post/notice）。@TableName 必须显式，逐字对齐 init.sql：系统表 sys_ 前缀（sys_user/sys_role/sys_menu/sys_dept/sys_post/sys_config/sys_dict_type/sys_dict_data/sys_notice/sys_job）、监控表 mon_ 前缀（mon_oper_log/mon_logininfor/mon_job_log）、nav/proxy 用 biz_。主键 @TableId（列名逐表不同，字典数据主键列就叫 dict_data）。实体关联列（init.sql 里 sys_user.dept_dept_id/sys_dept.parent_dept_id/sys_menu.parent_menu_id/sys_dict_data.dict_type_dict_id，均 snake_case）必须 @TableField 显式指定列名；真驼峰列只有 biz_nav_website.categoryId/mon_oper_log.errorMsg（init.sql 本就驼峰）需显式。软删 @TableLogic 仅 user/role/dept/tenant/tenant_package（del_flag '0'/'2'），其余物理删。password/salt @JsonIgnore。
- 关联全程序化，不建外键、不用 ORM 关系；多对多查中间表（sys_user_role/sys_role_menu/sys_role_dept/sys_user_post，列 snake_case user_id/role_id/menu_id/dept_id/post_id）。
- Mapper 继承 BaseMapper<E>；复杂查询写 XML 或 QueryWrapper；批量 INSERT/DELETE 不逐条循环。
- Controller：薄壳，@RequiresPermissions("system:xxx:yyy") 注解权限（标识逐字对齐 sys_menu.perms）；批量删 @PathVariable String ids 再 split；分页参数 pageNum/pageSize/orderByColumn/isAsc，时间区间 params[beginTime]/params[endTime]。当前用户 AuthHolder.get()。
- 启动禁止 DDL/seed（表/种子由仓库根 npm run setup 灌）。
- 变量完整拼写，方法用 const 风格不过度封装，注释单行。
