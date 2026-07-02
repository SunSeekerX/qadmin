package com.qadmin.modules.system.dept

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.qadmin.common.ApiException
import com.qadmin.common.UserContext
import com.qadmin.security.DataScopeContext
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import org.springframework.transaction.annotation.Transactional

// 部门服务。树用 mpath 物化路径维护；停用/删除时清子树下用户权限缓存（对齐 NestJS/Go）。
// 表名 sys_dept，父列 parent_dept_id，软删 del_flag('0'/'2') 由 MP 全局逻辑删除处理。
@Service
class DeptService(
    private val deptMapper: DeptMapper,
    private val deptQueryMapper: DeptQueryMapper,
    private val redis: StringRedisTemplate,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // 部门列表（树形展开前的扁平行，前端自行组装）
    fun list(dto: DeptListDto): List<Map<String, Any?>> =
        deptQueryMapper.selectDeptList(dto.deptName, dto.status)

    // 单部门详情
    fun getById(deptId: Int): Map<String, Any?>? = deptQueryMapper.selectDeptDetail(deptId)

    // 排除自身及子树的列表（编辑时父部门选择用）
    fun listExclude(deptId: Int): List<Map<String, Any?>> = deptQueryMapper.selectDeptListExclude(deptId)

    // 部门下拉树（带数据权限）。DataScopeContext 由 @DataScope 切面写入，可能为 null=全部。
    fun treeselect(): List<TreeNode> {
        val nodes = deptQueryMapper.selectTreeNodesScoped(DataScopeContext.get())
        return buildTree(nodes)
    }

    // 角色部门权限树：不带数据权限的全量树 + 角色已勾选的部门 id
    fun roleDeptTreeselect(roleId: Int): Map<String, Any?> {
        val tree = buildTree(deptQueryMapper.selectTreeNodes())
        val checkedKeys = deptMapper.selectCheckedDeptIdsByRole(roleId)
        return linkedMapOf("depts" to tree, "checkedKeys" to checkedKeys)
    }

    // 新增部门：校验父部门存在，插入后维护 mpath
    @Transactional
    fun create(dto: DeptSaveDto) {
        val parentId = dto.parentId ?: 0
        val parentMpath = parentMpathOf(parentId)
        // createBy/updateBy/审计列由 MetaObjectHandler 自动填充（取 UserContext.userName）
        val entity = DeptEntity().apply {
            deptId = null
            deptName = dto.deptName
            orderNum = dto.orderNum ?: 0
            leader = dto.leader
            phone = dto.phone
            email = dto.email
            status = dto.status ?: "0"
            parentDeptId = if (parentId > 0) parentId else null
            mpath = ""
            tenantId = UserContext.require().tenantId
        }
        deptMapper.insert(entity)
        val newId = entity.deptId ?: throw ApiException("新增部门失败")
        deptQueryMapper.updateMpath(newId, parentMpath + newId + ".")
    }

    // 编辑部门：禁止挂到自身或子部门下；更新字段并级联维护 mpath；停用则清子树用户缓存
    @Transactional
    fun update(dto: DeptSaveDto) {
        val deptId = dto.deptId ?: throw ApiException("部门 id 不能为空")
        val parentId = dto.parentId ?: 0
        val parentMpath = parentMpathOf(parentId)
        if (parentId > 0 && ("." + parentMpath).contains(".$deptId.")) {
            throw ApiException("不能将部门挂载到自身或其子部门下")
        }
        val exist = deptMapper.selectById(deptId) ?: throw ApiException("部门不存在")
        val oldMpath = deptQueryMapper.selectMpath(deptId) ?: ""
        // updateBy/updateTime 由 MetaObjectHandler 自动填充；version 需带上供乐观锁
        val entity = DeptEntity().apply {
            this.deptId = deptId
            deptName = dto.deptName
            orderNum = dto.orderNum ?: 0
            leader = dto.leader
            phone = dto.phone
            email = dto.email
            status = dto.status ?: "0"
            parentDeptId = if (parentId > 0) parentId else null
            tenantId = exist.tenantId
        }
        deptMapper.updateById(entity)
        val newMpath = parentMpath + deptId + "."
        if (oldMpath != newMpath) {
            deptQueryMapper.updateMpath(deptId, newMpath)
            if (oldMpath.isNotEmpty()) {
                deptQueryMapper.cascadeUpdateChildMpath(deptId, oldMpath, newMpath)
            }
        }
        // 停用部门：清子树下用户权限缓存，强制其重新登录
        if (dto.status == "1") clearDeptUserCache(deptId)
    }

    // 删除部门：存在子部门则拒绝；软删（deleteById 即软删）后清子树用户缓存
    fun delete(deptId: Int) {
        val childCount = deptMapper.selectCount(
            QueryWrapper<DeptEntity>().eq("parent_dept_id", deptId),
        )
        if (childCount > 0) throw ApiException("该部门下还存在其他部门，无法删除")
        deptMapper.deleteById(deptId)
        clearDeptUserCache(deptId)
    }

    // 父部门 mpath（parentId<=0 视为根，返回空串）
    private fun parentMpathOf(parentId: Int): String {
        if (parentId <= 0) return ""
        val parent = deptMapper.selectById(parentId) ?: throw ApiException("父部门不存在")
        return parent.mpath ?: ""
    }

    // 清除该部门及子部门下所有用户的权限缓存（对齐 Go clearDeptUserCache → clearAllUserCache）
    private fun clearDeptUserCache(deptId: Int) {
        val userIds = deptQueryMapper.selectUserIdsUnderDept(deptId)
        for (uid in userIds) {
            try {
                clearUserCache(uid)
            } catch (e: Exception) {
                log.error("[dept] 清用户缓存失败 userId=$uid", e)
            }
        }
    }

    // 清单个用户全部 admin 缓存 + 在线会话（对齐 Go clearAllUserCache + clearAdminOnlineSessions）
    private fun clearUserCache(uid: Int) {
        redis.delete(
            listOf(
                RedisKeys.adminToken(uid),
                RedisKeys.adminTokens(uid),
                RedisKeys.adminName(uid),
                RedisKeys.adminNickName(uid),
                RedisKeys.adminDeptId(uid),
                RedisKeys.adminDeptName(uid),
                RedisKeys.adminPermissions(uid),
                RedisKeys.adminRoleKeys(uid),
                RedisKeys.adminRoles(uid),
                "${RedisKeys.ADMIN_ONLINE_PREFIX}:$uid",
            ),
        )
        // SCAN 删多会话在线 key（禁用 KEYS，对齐 UserService.clearOnlineSessions）
        val options = ScanOptions.scanOptions().match(RedisKeys.adminOnlinePattern(uid)).count(50).build()
        redis.scan(options).use { cursor ->
            val keys = mutableListOf<String>()
            while (cursor.hasNext()) keys.add(cursor.next())
            if (keys.isNotEmpty()) redis.delete(keys)
        }
    }

    // ===== 树构建 =====

    // 前端树节点（对齐 Go TreeNode：id/label/parentId/children；叶子省略 children）
    class TreeNode(val id: Int, val label: String?, val parentId: Int?) {
        @get:com.fasterxml.jackson.annotation.JsonInclude(com.fasterxml.jackson.annotation.JsonInclude.Include.NON_NULL)
        var children: MutableList<TreeNode>? = null
    }

    // 扁平节点(原始 map: id/label/parentId，parentId=0 为根)构建成树
    private fun buildTree(rows: List<Map<String, Any?>>): List<TreeNode> {
        val nodes = rows.map {
            val pid = (it["parentId"] as? Number)?.toInt() ?: 0
            TreeNode((it["id"] as Number).toInt(), it["label"]?.toString(), if (pid == 0) null else pid)
        }
        val childMap = HashMap<Int, MutableList<TreeNode>>()
        for (n in nodes) childMap.getOrPut(n.parentId ?: 0) { ArrayList() }.add(n)
        fun build(parentKey: Int): MutableList<TreeNode> {
            val children = childMap[parentKey] ?: return ArrayList()
            for (c in children) {
                val sub = build(c.id)
                if (sub.isNotEmpty()) c.children = sub
            }
            return children
        }
        return build(0)
    }
}
