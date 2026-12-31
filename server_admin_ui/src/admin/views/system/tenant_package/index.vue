<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="状态"
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.name"
        placeholder="套餐名"
        aria-label="套餐名"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:tenant:add'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:tenant_package"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="packageList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="packageId"
      >
        <VirtualTableColumn label="套餐编号" align="left" prop="packageId" width="92">
          <template #default="{ row }">
            <CopyText :value="row.packageId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="套餐名" align="left" prop="name" min-width="180">
          <template #default="{ row }">
            <CopyText :value="row.name" class="font-medium" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" prop="status" width="92">
          <template #default="scope">
            <AdminStatusDot
              :type="scope.row.status === '0' ? 'success' : 'danger'"
              :label="scope.row.status === '0' ? '正常' : '停用'"
              :pulse="scope.row.status === '0'"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="备注" align="left" prop="remark" min-width="200">
          <template #default="{ row }">
            <CopyText :value="row.remark" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="left" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="155">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:tenant:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:tenant:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 新增/编辑弹窗 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(760px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="packageRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="套餐名" prop="name">
            <el-input v-model="form.name" placeholder="请输入套餐名" />
          </el-form-item>
          <el-form-item label="状态" data-config-key="status">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
          <el-form-item label="菜单权限" class="admin-form-span-2">
            <div class="flex flex-wrap items-center gap-3 w-full">
              <el-checkbox v-model="menuExpand" @change="handleCheckedTreeExpand($event)">展开/折叠</el-checkbox>
              <el-checkbox v-model="menuNodeAll" @change="handleCheckedTreeNodeAll($event)">全选/全不选</el-checkbox>
            </div>
            <el-tree
              class="tree-border max-h-[300px] overflow-auto p-1"
              :data="menuOptions"
              show-checkbox
              ref="menuRef"
              node-key="id"
              empty-text="加载中，请稍候"
              :props="{ label: 'label', children: 'children' }"
            />
          </el-form-item>
          <el-form-item label="备注" prop="remark" class="admin-form-span-2">
            <el-input v-model="form.remark" type="textarea" :rows="3" placeholder="请输入内容" />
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

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="TenantPackage">
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as tenantApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'danger' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除套餐"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const packageList = ref([])
const menuOptions = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const total = ref(0)
const title = ref('')
const menuExpand = ref(false)
const menuNodeAll = ref(false)

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:tenant_package', 10),
    name: undefined,
    status: undefined,
  },
  rules: {
    name: [{ required: true, message: '套餐名不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const defaultTenantPackageForm = () => ({
  packageId: undefined,
  name: undefined,
  status: '0',
  menuIds: [],
  remark: undefined,
})
const formDiff = useConfigDiff(form, defaultTenantPackageForm(), {
  ignore: ['id', 'packageId', 'name', 'menuIds', 'remark'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await tenantApi.listPackage(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  packageList.value = response.data.rows
  total.value = response.data.total
}

const getMenuTreeselect = async () => {
  const response = await tenantApi.treeselect()
  if (!response) return
  menuOptions.value = response.data
}

const getMenuAllCheckedKeys = () => {
  const checkedKeys = proxy.$refs.menuRef.getCheckedKeys()
  const halfCheckedKeys = proxy.$refs.menuRef.getHalfCheckedKeys()
  return halfCheckedKeys.concat(checkedKeys)
}

const handleCheckedTreeExpand = (value) => {
  const treeList = menuOptions.value
  for (let i = 0; i < treeList.length; i++) {
    const node = proxy.$refs.menuRef?.store?.nodesMap?.[treeList[i].id]
    if (node) node.expanded = value
  }
}

const handleCheckedTreeNodeAll = (value) => {
  proxy.$refs.menuRef?.setCheckedNodes(value ? menuOptions.value : [])
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  if (proxy.$refs.menuRef !== undefined) {
    proxy.$refs.menuRef.setCheckedKeys([])
  }
  menuExpand.value = false
  menuNodeAll.value = false
  form.value = {
    packageId: undefined,
    name: undefined,
    status: '0',
    menuIds: [],
    remark: undefined,
  }
  proxy.resetForm('packageRef')
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.status = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.name = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = async () => {
  reset()
  await getMenuTreeselect()
  open.value = true
  title.value = '新增套餐'
}

const handleUpdate = async (row) => {
  reset()
  await getMenuTreeselect()
  const response = await tenantApi.getPackage(row.packageId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改套餐'
  nextTick(() => {
    const menuIds = response.data.menuIds || []
    menuIds.forEach((id) => {
      proxy.$refs.menuRef?.setChecked(id, true, false)
    })
  })
}

const submitForm = () => {
  proxy.$refs.packageRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      form.value.menuIds = getMenuAllCheckedKeys()
      if (form.value.packageId !== undefined) {
        const res = await tenantApi.updatePackage(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await tenantApi.addPackage(form.value)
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

const handleDelete = async (row) => {
  const res = await tenantApi.delPackage(row.packageId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
