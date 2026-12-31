<template>
  <div class="app-container relative md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0 flex flex-col gap-2">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      quick-label="状态"
      :disabled="loading"
      @quick-change="handleStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.roleName"
        placeholder="角色名称"
        aria-label="角色名称"
        clearable
        class="!w-[175px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.roleKey"
        placeholder="权限字符"
        aria-label="权限字符"
        clearable
        class="!w-[175px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-date-picker
        v-model="dateRange"
        value-format="YYYY-MM-DD HH:mm:ss"
        type="daterange"
        :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        range-separator="-"
        start-placeholder="创建起"
        end-placeholder="创建止"
        @change="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:role:add', 'system:role:export'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button v-if="hasPermiOr(['system:role:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:role:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button
        v-if="hasPermiOr(['system:role:edit'])"
        type="success"
        plain
        icon="Edit"
        :disabled="single || loading"
        @click="handleUpdate()"
      >修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:role:remove'])" :title="`是否确认删除角色编号为&quot;${ids}&quot;的数据项?`" width="320" @confirm="handleDelete()">
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:role"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="roleList"
        row-key="roleId"
        :height="isMobile ? '80dvh' : '100%'"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="角色编号" prop="roleId" align="center" width="92">
          <template #default="{ row }">
            <CopyText :value="row.roleId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="角色名称" prop="roleName" min-width="175">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="roleName"
              label="角色名称"
              text-class="font-medium text-[var(--el-text-color-primary)]"
              required
              :disabled="!canEditRole(row)"
              :save="(value) => saveRoleField(row, { roleName: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="权限字符" prop="roleKey" min-width="175">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="roleKey"
              label="权限字符"
              mono
              required
              :disabled="!canEditRole(row)"
              :save="(value) => saveRoleField(row, { roleKey: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="显示顺序" prop="roleSort" align="center" width="124">
          <template #default="{ row }">
            <InlineNumber
              :row="row"
              field="roleSort"
              label="显示顺序"
              :min="0"
              :disabled="!canEditRole(row)"
              :save="(value) => saveRoleField(row, { roleSort: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="88">
          <template #default="scope">
            <el-switch
              v-model="scope.row.status"
              active-value="0"
              inactive-value="1"
              :disabled="!canEditRole(scope.row)"
              aria-label="状态"
              @click.stop
              @change="handleStatusChange(scope.row)"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="center" prop="createTime" :width="timeColumnWidth">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="240">
          <template #default="scope">
            <div class="table-action-stack" @click="onActionClick($event, scope.row)">
              <div v-if="!isProtectedRole(scope.row) && hasPermiOr(['system:role:edit', 'system:role:remove'])" class="table-action-row">
                <button v-if="hasPermiOr(['system:role:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
                <button v-if="hasPermiOr(['system:role:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
                <button v-if="hasPermiOr(['system:role:edit'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="dataScope"><el-icon><CircleCheck /></el-icon><span>数据权限</span></button>
              </div>
              <div v-if="!isProtectedRole(scope.row) && hasPermiOr(['system:role:edit'])" class="table-action-row">
                <button type="button" :class="btn({ plain: true, type: 'info' })" data-act="authUser"><el-icon><User /></el-icon><span>分配用户</span></button>
              </div>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改角色配置对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(720px, calc(100vw - 24px))"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="roleRef" v-config-diff="roleFormDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="角色名称" prop="roleName">
            <el-input v-model="form.roleName" placeholder="请输入角色名称" />
          </el-form-item>
          <el-form-item prop="roleKey">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <span>权限字符</span>
                <el-tooltip content="控制器中定义的权限字符，如：@PreAuthorize(`@ss.hasRole('admin')`)" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
              </span>
            </template>
            <el-input v-model="form.roleKey" placeholder="请输入权限字符" />
          </el-form-item>
          <el-form-item label="角色顺序" prop="roleSort" data-config-key="roleSort">
            <el-input-number v-model="form.roleSort" controls-position="right" :min="0" class="!w-[180px]" />
          </el-form-item>
          <el-form-item label="状态" data-config-key="status">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
          <el-form-item label="菜单权限" class="admin-form-span-2">
            <div class="w-full">
              <div class="mb-1.5 flex flex-wrap items-center gap-3">
                <el-checkbox v-model="menuExpand" @change="handleCheckedTreeExpand($event, 'menu')">展开/折叠</el-checkbox>
                <el-checkbox v-model="menuNodeAll" @change="handleCheckedTreeNodeAll($event, 'menu')">全选/全不选</el-checkbox>
                <el-checkbox v-model="form.menuCheckStrictly" data-config-key="menuCheckStrictly" @change="handleCheckedTreeConnect($event, 'menu')">父子联动</el-checkbox>
              </div>
              <div class="tree-border max-h-[260px] overflow-auto p-1">
                <el-tree
                  ref="menuRef"
                  :data="menuOptions"
                  show-checkbox
                  node-key="id"
                  :check-strictly="!form.menuCheckStrictly"
                  empty-text="加载中，请稍候"
                  :props="{ label: 'label', children: 'children' }"
                />
              </div>
            </div>
          </el-form-item>
          <el-form-item label="备注" class="admin-form-span-2">
            <el-input v-model="form.remark" type="textarea" :rows="2" placeholder="请输入内容" />
          </el-form-item>
        </div>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="submitting" @click="submitForm">确 定</el-button>
          <el-button :disabled="submitting" @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 分配角色数据权限对话框 -->
    <el-dialog
      :title="title"
      v-model="openDataScope"
      :width="form.dataScope == 2 ? 'min(640px, calc(100vw - 24px))' : 'min(480px, calc(100vw - 24px))'"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!submittingScope"
      :show-close="!submittingScope"
    >
      <el-form v-config-diff="dataScopeDiff" :model="form" :disabled="submittingScope" label-position="top">
        <el-form-item label="角色名称">
          <el-input v-model="form.roleName" :disabled="true" />
        </el-form-item>
        <el-form-item label="权限字符">
          <el-input v-model="form.roleKey" :disabled="true" />
        </el-form-item>
        <el-form-item label="权限范围" data-config-key="dataScope">
          <el-select v-model="form.dataScope" filterable class="w-full" @change="dataScopeSelectChange">
            <el-option
              v-for="item in dataScopeOptions"
              :key="item.value"
              :label="item.label"
              :value="item.value"
            />
          </el-select>
        </el-form-item>
        <el-form-item label="数据权限" v-show="form.dataScope == 2">
          <div class="w-full">
            <div class="mb-1.5 flex flex-wrap items-center gap-3">
              <el-checkbox v-model="deptExpand" @change="handleCheckedTreeExpand($event, 'dept')">展开/折叠</el-checkbox>
              <el-checkbox v-model="deptNodeAll" @change="handleCheckedTreeNodeAll($event, 'dept')">全选/全不选</el-checkbox>
              <el-checkbox v-model="form.deptCheckStrictly" data-config-key="deptCheckStrictly" @change="handleCheckedTreeConnect($event, 'dept')">父子联动</el-checkbox>
            </div>
            <div class="tree-border max-h-[260px] overflow-auto p-1">
              <el-tree
                ref="deptRef"
                :data="deptOptions"
                show-checkbox
                default-expand-all
                node-key="id"
                :check-strictly="!form.deptCheckStrictly"
                empty-text="加载中，请稍候"
                :props="{ label: 'label', children: 'children' }"
              />
            </div>
          </div>
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="submittingScope" @click="submitDataScope">确 定</el-button>
          <el-button :disabled="submittingScope" @click="cancelDataScope">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 分配用户含表格弹窗 -->
    <el-dialog
      v-model="assignmentOpen"
      :title="assignmentRole ? `分配用户：${assignmentRole.roleName}` : '分配用户'"
      width="min(1360px, calc(100vw - 48px))"
      class="admin-dialog-table"
      align-center
      append-to-body
      destroy-on-close
      :close-on-click-modal="!assignmentBusy"
      :close-on-press-escape="!assignmentBusy"
      :show-close="!assignmentBusy"
    >
      <RoleUsersPanel v-if="assignmentOpen && assignmentRole" :role-id="assignmentRole.roleId" :role-name="assignmentRole.roleName" :show-heading="false" @busy="assignmentBusy = $event" @close="assignmentOpen = false" />
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Role">
import { computed, getCurrentInstance, nextTick, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as role from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import RoleUsersPanel from './role_users_panel.vue'

const isProtectedRole = (row) => Number(row?.roleId) === 1 || row?.roleKey === 'admin'
const canEditRole = (row) => !isProtectedRole(row) && hasPermiOr(['system:role:edit'])

const saveRoleField = (row, patch) => queueEntitySave(`system:role:${row.roleId}`, async (assertContext) => {
  if (isProtectedRole(row)) return false
  const res = await role.getRole(row.roleId)
  assertContext()
  if (!res?.data) return false
  const payload = { ...res.data, roleSort: Number(res.data.roleSort ?? 0), ...patch }
  delete payload.menuIds
  return role.updateRole(payload)
})

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const assignmentOpen = ref(false)
const assignmentBusy = ref(false)
const assignmentRole = ref(null)
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'warning' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  dataScope: (row) => handleDataScope(row),
  authUser: (row) => handleAuthUser(row),
  delete: (row, el) => openConfirm(el, `是否确认删除角色编号为"${row.roleId}"的数据项?`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const roleList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const submittingScope = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])
const menuOptions = ref([])
const menuExpand = ref(false)
const menuNodeAll = ref(false)
const deptExpand = ref(true)
const deptNodeAll = ref(false)
const deptOptions = ref([])
const openDataScope = ref(false)
const menuRef = ref(null)
const deptRef = ref(null)

const dataScopeOptions = ref([
  { value: '1', label: '全部数据权限' },
  { value: '2', label: '自定数据权限' },
  { value: '3', label: '本部门数据权限' },
  { value: '4', label: '本部门及以下数据权限' },
  { value: '5', label: '仅本人数据权限' },
])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:role', 10),
    roleName: undefined,
    roleKey: undefined,
    status: undefined,
  },
  rules: {
    roleName: [{ required: true, message: '角色名称不能为空', trigger: 'blur' }],
    roleKey: [{ required: true, message: '权限字符不能为空', trigger: 'blur' }],
    roleSort: [{ required: true, message: '角色顺序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const defaultRoleForm = () => ({
  roleId: undefined,
  roleName: undefined,
  roleKey: undefined,
  roleSort: 0,
  status: '0',
  menuIds: [],
  deptIds: [],
  menuCheckStrictly: true,
  deptCheckStrictly: true,
  remark: undefined,
})
const roleFormDiff = useConfigDiff(form, defaultRoleForm(), {
  ignore: ['id', 'roleId', 'roleName', 'roleKey', 'remark', 'menuIds', 'deptIds', 'deptCheckStrictly'],
  enabled: open,
})
const dataScopeDiff = useConfigDiff(
  form,
  { dataScope: '1', deptCheckStrictly: true },
  { enabled: openDataScope },
)

const getList = async () => {
  loading.value = true
  const response = await role.listRole(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  resetConfirm()
  roleList.value = response.data.rows
  total.value = response.data.total
}

const handleStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const resetQuery = () => {
  dateRange.value = []
  queryParams.value.roleName = undefined
  queryParams.value.roleKey = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.roleId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleDelete = async (row) => {
  const roleIds = row?.roleId ?? ids.value
  const res = await role.delRole(roleIds)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

const exportLoading = ref(false)
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'system/role/export',
      {
        ...queryParams.value,
      },
      `role_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

const handleStatusChange = async (row) => {
  if (!canEditRole(row)) {
    row.status = row.status === '0' ? '1' : '0'
    return
  }
  const nextStatus = row.status
  const text = nextStatus === '0' ? '启用' : '停用'
  try { await modal.confirm('确认要"' + text + '""' + row.roleName + '"角色吗?') } catch { row.status = row.status === '0' ? '1' : '0'; return }
  const res = await queueEntitySave(`system:role:${row.roleId}`, () => role.changeRoleStatus(row.roleId, nextStatus))
  if (!res) { row.status = row.status === '0' ? '1' : '0'; return }
  modal.msgSuccess(text + '成功')
}

const handleAuthUser = (row) => {
  assignmentRole.value = { roleId: row.roleId, roleName: row.roleName }
  assignmentBusy.value = false
  assignmentOpen.value = true
}

const getMenuTreeselect = async () => {
  const response = await role.treeselect()
  if (!response) return
  menuOptions.value = response.data
}

const getDeptAllCheckedKeys = () => {
  const checkedKeys = deptRef.value.getCheckedKeys()
  const halfCheckedKeys = deptRef.value.getHalfCheckedKeys()
  checkedKeys.unshift.apply(checkedKeys, halfCheckedKeys)
  return checkedKeys
}

const reset = () => {
  if (menuRef.value != undefined) {
    menuRef.value.setCheckedKeys([])
  }
  menuExpand.value = false
  menuNodeAll.value = false
  deptExpand.value = true
  deptNodeAll.value = false
  form.value = {
    roleId: undefined,
    roleName: undefined,
    roleKey: undefined,
    roleSort: 0,
    status: '0',
    menuIds: [],
    deptIds: [],
    menuCheckStrictly: true,
    deptCheckStrictly: true,
    remark: undefined,
  }
  proxy.resetForm('roleRef')
}

const handleAdd = () => {
  reset()
  getMenuTreeselect()
  open.value = true
  title.value = '添加角色'
}

const handleUpdate = async (row) => {
  reset()
  const roleId = row?.roleId ?? ids.value[0]
  if (roleId == null) return
  const roleMenu = getRoleMenuTreeselect(roleId)
  const response = await role.getRole(roleId)
  if (!response) return
  form.value = response.data
  form.value.roleSort = Number(form.value.roleSort)
  open.value = true
  nextTick(async () => {
    const res = await roleMenu
    if (!res) return
    const checkedKeys = res.data.checkedKeys
    checkedKeys.forEach((v) => {
      nextTick(() => {
        menuRef.value?.setChecked(v, true, false)
      })
    })
  })
  title.value = '修改角色'
}

const getRoleMenuTreeselect = async (roleId) => {
  const response = await role.roleMenuTreeselect(roleId)
  if (!response) return null
  menuOptions.value = response.data.menus
  return response
}

const getDeptTree = async (roleId) => {
  const response = await role.deptTreeSelect(roleId)
  if (!response) return null
  deptOptions.value = response.data.depts
  return response
}

const handleCheckedTreeExpand = (value, type) => {
  if (type === 'menu') {
    const treeList = menuOptions.value
    for (let index = 0; index < treeList.length; index++) {
      const node = menuRef.value?.store?.nodesMap?.[treeList[index].id]
      if (node) node.expanded = value
    }
  } else if (type === 'dept') {
    const treeList = deptOptions.value
    for (let index = 0; index < treeList.length; index++) {
      const node = deptRef.value?.store?.nodesMap?.[treeList[index].id]
      if (node) node.expanded = value
    }
  }
}

const handleCheckedTreeNodeAll = (value, type) => {
  if (type === 'menu') {
    menuRef.value?.setCheckedNodes(value ? menuOptions.value : [])
  } else if (type === 'dept') {
    deptRef.value?.setCheckedNodes(value ? deptOptions.value : [])
  }
}

const handleCheckedTreeConnect = (value, type) => {
  if (type === 'menu') {
    form.value.menuCheckStrictly = Boolean(value)
  } else if (type === 'dept') {
    form.value.deptCheckStrictly = Boolean(value)
  }
}

const getMenuAllCheckedKeys = () => {
  const checkedKeys = menuRef.value.getCheckedKeys()
  const halfCheckedKeys = menuRef.value.getHalfCheckedKeys()
  checkedKeys.unshift.apply(checkedKeys, halfCheckedKeys)
  return checkedKeys
}

const submitForm = () => {
  proxy.$refs.roleRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      form.value.menuIds = getMenuAllCheckedKeys()
      if (form.value.roleId != undefined) {
        const res = await role.updateRole(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await role.addRole(form.value)
        if (!res) return
        modal.msgSuccess('新增成功')
      }
      open.value = false
      getList()
    } finally {
      submitting.value = false
    }
  })
}

const cancel = () => {
  open.value = false
  reset()
}

const dataScopeSelectChange = (value) => {
  if (value !== '2') {
    deptRef.value?.setCheckedKeys([])
  }
}

const handleDataScope = async (row) => {
  reset()
  const deptTreePromise = getDeptTree(row.roleId)
  const response = await role.getRole(row.roleId)
  if (!response) return
  form.value = response.data
  openDataScope.value = true
  nextTick(async () => {
    const res = await deptTreePromise
    if (!res) return
    nextTick(() => {
      deptRef.value?.setCheckedKeys(res.data.checkedKeys)
    })
  })
  title.value = '分配数据权限'
}

const submitDataScope = async () => {
  if (form.value.roleId == undefined || submittingScope.value) return
  submittingScope.value = true
  try {
    form.value.deptIds = getDeptAllCheckedKeys()
    const res = await role.dataScope(form.value)
    if (!res) return
    modal.msgSuccess('修改成功')
    openDataScope.value = false
    getList()
  } finally {
    submittingScope.value = false
  }
}

const cancelDataScope = () => {
  openDataScope.value = false
  reset()
}

onBeforeUnmount(resetConfirm)
getList()
</script>
