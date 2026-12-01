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
        v-model="queryParams.deptName"
        placeholder="部门名称"
        aria-label="部门名称"
        clearable
        class="!w-[200px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
        <el-button v-if="hasPermiOr(['system:dept:add'])" type="primary" plain icon="Plus" @click="handleAdd()">新增</el-button>
        <el-button type="info" plain icon="Sort" @click="toggleExpandAll">{{ isExpandAll ? '全部折叠' : '全部展开' }}</el-button>
      </template>
    </AdminFilterBar>

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        v-if="refreshTable"
        ref="tableRef"
        v-loading="loading"
        :height="isMobile ? '80dvh' : '100%'"
        :data="deptList"
        row-key="deptId"
        :default-expand-all="isExpandAll"
        :tree-props="{ children: 'children', hasChildren: 'hasChildren' }"
      >
        <VirtualTableColumn prop="deptName" label="部门名称" min-width="240">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="deptName"
              label="部门名称"
              text-class="font-medium text-[var(--el-text-color-primary)]"
              required
              :disabled="!canEditDept()"
              :save="(value) => saveDeptField(row, { deptName: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="orderNum" label="排序" width="124" sortable>
          <template #default="{ row }">
            <InlineNumber
              :row="row"
              field="orderNum"
              label="排序"
              :min="0"
              :disabled="!canEditDept()"
              :save="(value) => saveDeptField(row, { orderNum: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="status" label="状态" align="center" width="88">
          <template #default="{ row }">
            <el-switch
              :model-value="String(row.status)"
              active-value="0"
              inactive-value="1"
              :disabled="!canToggleDeptStatus(row)"
              :loading="!!statusSaving[row.deptId]"
              aria-label="状态"
              @click.stop
              @change="(value) => handleStatusChange(row, value)"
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
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:dept:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:dept:add'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="add"><el-icon><Plus /></el-icon><span>新增</span></button>
              <button v-if="scope.row.parentId != 0 && hasPermiOr(['system:dept:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改部门对话框 -->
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
      <el-form ref="deptRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item v-if="form.parentId !== 0" label="上级部门" prop="parentId" class="admin-form-span-2">
            <el-tree-select
              v-model="form.parentId"
              class="w-full"
              filterable
              :data="deptOptions"
              :props="{ value: 'deptId', label: 'deptName', children: 'children' }"
              value-key="deptId"
              placeholder="选择上级部门"
              check-strictly
            />
          </el-form-item>
          <el-form-item label="部门名称" prop="deptName">
            <el-input v-model="form.deptName" placeholder="请输入部门名称" />
          </el-form-item>
          <el-form-item label="显示排序" prop="orderNum">
            <el-input-number v-model="form.orderNum" controls-position="right" :min="0" class="!w-[180px]" />
          </el-form-item>
          <el-form-item label="负责人" prop="leader">
            <el-input v-model="form.leader" placeholder="请输入负责人" maxlength="20" />
          </el-form-item>
          <el-form-item label="联系电话" prop="phone">
            <el-input v-model="form.phone" placeholder="请输入联系电话" maxlength="11" />
          </el-form-item>
          <el-form-item label="邮箱" prop="email">
            <el-input v-model="form.email" placeholder="请输入邮箱" maxlength="50" />
          </el-form-item>
          <el-form-item label="部门状态">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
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

<script setup name="Dept">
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
import * as dept from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditDept = () => hasPermiOr(['system:dept:edit'])
const canToggleDeptStatus = (row) => Number(row.parentId) !== 0 && canEditDept()
const statusSaving = reactive({})

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const timeColumnWidth = ref(220)

const appStore = useAppStore()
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
  add: (row) => handleAdd(row),
  delete: (row, el) => openConfirm(el, `是否确认删除名称为"${row.deptName}"的数据项?`, () => handleDelete(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const deptList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const title = ref('')
const deptOptions = ref([])
const isExpandAll = ref(true)
const refreshTable = ref(true)

const data = reactive({
  form: {},
  queryParams: {
    deptName: undefined,
    status: undefined,
  },
  rules: {
    parentId: [{ required: true, message: '上级部门不能为空', trigger: 'blur' }],
    deptName: [{ required: true, message: '部门名称不能为空', trigger: 'blur' }],
    orderNum: [{ required: true, message: '显示排序不能为空', trigger: 'blur' }],
    email: [{ type: 'email', message: '请输入正确的邮箱地址', trigger: ['blur', 'change'] }],
    phone: [{ pattern: /^1[3|4|5|6|7|8|9][0-9]\d{8}$/, message: '请输入正确的手机号码', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const saveDeptField = (row, patch) => queueEntitySave(`system:dept:${row.deptId}`, async (assertContext) => {
  const res = await dept.getDept(row.deptId)
  assertContext()
  if (!res?.data) return false
  return dept.updateDept({ ...res.data, ...patch })
})

const handleStatusChange = async (row, nextStatus) => {
  if (!canToggleDeptStatus(row) || statusSaving[row.deptId]) return
  statusSaving[row.deptId] = true
  try {
    const res = await saveDeptField(row, { status: nextStatus })
    if (!res || (res.code !== undefined && res.code !== 200)) return
    row.status = nextStatus
    modal.msgSuccess('已保存')
  } finally {
    statusSaving[row.deptId] = false
  }
}

const getList = async () => {
  loading.value = true
  const response = await dept.listDept(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  deptList.value = proxy.handleTree(response.data, 'deptId')
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    deptId: undefined,
    parentId: undefined,
    deptName: undefined,
    orderNum: 0,
    leader: undefined,
    phone: undefined,
    email: undefined,
    status: '0',
  }
  proxy.resetForm('deptRef')
}

const handleStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const handleQuery = () => {
  getList()
}

const resetQuery = () => {
  queryParams.value.deptName = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = async (row) => {
  reset()
  const response = await dept.listDept()
  if (response) {
    deptOptions.value = proxy.handleTree(response.data, 'deptId')
  }
  if (row?.deptId != undefined) {
    form.value.parentId = row.deptId
  }
  open.value = true
  title.value = '添加部门'
}

const toggleExpandAll = () => {
  resetConfirm()
  refreshTable.value = false
  isExpandAll.value = !isExpandAll.value
  nextTick(() => {
    refreshTable.value = true
  })
}

const handleUpdate = async (row) => {
  reset()
  const [excludeResponse, response] = await Promise.all([dept.listDeptExcludeChild(row.deptId), dept.getDept(row.deptId)])
  if (excludeResponse) {
    deptOptions.value = proxy.handleTree(excludeResponse.data, 'deptId')
  }
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改部门'
}

const submitForm = () => {
  proxy.$refs.deptRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.deptId != undefined) {
        const res = await dept.updateDept(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await dept.addDept(form.value)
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
  const res = await dept.delDept(row.deptId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
