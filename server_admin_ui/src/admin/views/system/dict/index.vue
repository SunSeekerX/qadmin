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
        v-model="queryParams.dictName"
        placeholder="字典名称"
        aria-label="字典名称"
        clearable
        class="!w-[180px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.dictType"
        placeholder="字典类型"
        aria-label="字典类型"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-date-picker
        v-model="dateRange"
        value-format="YYYY-MM-DD HH:mm:ss"
        type="daterange"
        :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        range-separator="-"
        start-placeholder="开始日期"
        end-placeholder="结束日期"
        class="!grow-0 max-w-full"
        @change="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:dict:add', 'system:dict:export', 'system:dict:remove'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button v-if="hasPermiOr(['system:dict:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:dict:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
          <el-button v-if="hasPermiOr(['system:dict:remove'])" type="danger" plain icon="Refresh" @click="handleRefreshCache">刷新缓存</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button v-if="hasPermiOr(['system:dict:edit'])" type="primary" plain icon="Edit" :disabled="single || loading" @click="handleUpdate()">修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:dict:remove'])" :title="`是否确认删除字典编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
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
      storage-key="system:dict"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="typeList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="dictId"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="字典编号" align="left" prop="dictId" width="90">
          <template #default="{ row }">
            <CopyText :value="row.dictId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="字典名称" align="left" prop="dictName" min-width="175">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="dictName"
              label="字典名称"
              text-class="font-medium"
              required
              :disabled="!canEditDict()"
              :save="(value) => saveDictField(row, { dictName: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="字典类型" align="left" prop="dictType" min-width="175">
          <template #default="scope">
            <button
              v-if="hasPermiOr(['system:dict:query'])"
              type="button"
              :class="btn({ type: 'primary', link: true })"
              class="border-0 bg-transparent p-0 text-[var(--el-color-primary)] cursor-pointer hover:underline text-left font-mono break-all"
              @click="handleData(scope.row)"
            >
              {{ scope.row.dictType }}
            </button>
            <CopyText v-else :value="scope.row.dictType" class="font-mono" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" prop="status" width="88">
          <template #default="{ row }">
            <el-switch
              :model-value="String(row.status)"
              active-value="0"
              inactive-value="1"
              :disabled="!canEditDict()"
              :loading="!!statusSaving[row.dictId]"
              aria-label="状态"
              @click.stop
              @change="(value) => handleStatusChange(row, value)"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="备注" align="left" prop="remark" min-width="175">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="remark"
              label="备注"
              :disabled="!canEditDict()"
              :save="(value) => saveDictField(row, { remark: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="left" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" min-width="215" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:dict:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:dict:query'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="data"><span>数据</span></button>
              <button v-if="hasPermiOr(['system:dict:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <el-dialog
      v-model="dataOpen"
      :title="'字典数据 - ' + (selectedDict?.dictName ?? '')"
      width="min(1360px, calc(100vw - 48px))"
      class="admin-dialog-table"
      append-to-body
      align-center
      destroy-on-close
    >
      <DictData v-if="dataOpen && selectedDict" :key="selectedDict.dictId" :dict-type="selectedDict.dictType" />
      <template #footer>
        <el-button @click="dataOpen = false">关闭</el-button>
      </template>
    </el-dialog>

    <!-- 添加或修改字典类型对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(720px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="dictRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="字典名称" prop="dictName">
            <el-input v-model="form.dictName" placeholder="请输入字典名称" />
          </el-form-item>
          <el-form-item label="字典类型" prop="dictType">
            <el-input v-model="form.dictType" placeholder="请输入字典类型" />
          </el-form-item>
          <el-form-item label="状态" prop="status" class="admin-form-span-2">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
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

<script setup name="Dict">
import { computed, getCurrentInstance, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as type from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import useDictStore from '@/admin/store/modules/dict.js'
import DictData from '@/admin/views/system/dict/data.vue'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditDict = () => hasPermiOr(['system:dict:edit'])
const statusSaving = reactive({})

const saveDictField = (row, patch) => queueEntitySave(`system:dict:${row.dictId}`, async (assertContext) => {
  const res = await type.getType(row.dictId)
  assertContext()
  if (!res?.data) return false
  const updated = await type.updateType({ ...res.data, ...patch })
  if (updated && (updated.code === undefined || updated.code === 200)) {
    useDictStore().removeDict(res.data.dictType)
    if (patch.dictType && patch.dictType !== res.data.dictType) useDictStore().removeDict(patch.dictType)
  }
  return updated
})

const handleStatusChange = async (row, nextStatus) => {
  if (!canEditDict() || statusSaving[row.dictId]) return
  statusSaving[row.dictId] = true
  try {
    const res = await saveDictField(row, { status: nextStatus })
    if (!res || (res.code !== undefined && res.code !== 200)) return
    row.status = nextStatus
    modal.msgSuccess('已保存')
  } finally {
    statusSaving[row.dictId] = false
  }
}

const { proxy } = getCurrentInstance()
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = computed(() => [
  { label: '全部', value: '' },
  ...(sys_normal_disable.value.length
    ? sys_normal_disable.value.map((item) => ({ label: item.label, value: item.value, dot: item.value === '0' ? 'success' : 'danger' }))
    : [{ label: '正常', value: '0', dot: 'success' }, { label: '停用', value: '1', dot: 'danger' }]),
])

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  data: (row) => handleData(row),
  delete: (row, el) => openConfirm(el, `是否确认删除字典编号为"${row.dictId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const typeList = ref([])
const open = ref(false)
const dataOpen = ref(false)
const selectedDict = ref(null)
const loading = ref(true)
const submitting = ref(false)
const ids = ref([])
const selectedRows = ref([])
const editingDictType = ref('')
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:dict', 10),
    dictName: undefined,
    dictType: undefined,
    status: undefined,
  },
  rules: {
    dictName: [{ required: true, message: '字典名称不能为空', trigger: 'blur' }],
    dictType: [{ required: true, message: '字典类型不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const handleData = (row) => {
  selectedDict.value = row
  dataOpen.value = true
}

const getList = async () => {
  loading.value = true
  const response = await type.listType(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  resetConfirm()
  typeList.value = response.data.rows
  total.value = response.data.total
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    dictId: undefined,
    dictName: undefined,
    dictType: undefined,
    status: '0',
    remark: undefined,
  }
  proxy.resetForm('dictRef')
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
  dateRange.value = []
  queryParams.value.dictName = undefined
  queryParams.value.dictType = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  selectedRows.value = selection
  ids.value = selection.map((item) => item.dictId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  selectedRows.value = []
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleAdd = () => {
  reset()
  editingDictType.value = ''
  open.value = true
  title.value = '添加字典类型'
}

const handleUpdate = async (row) => {
  reset()
  const dictId = row?.dictId ?? ids.value[0]
  if (dictId == null) return
  const response = await type.getType(dictId)
  if (!response) return
  editingDictType.value = response.data?.dictType || ''
  form.value = response.data
  open.value = true
  title.value = '修改字典类型'
}

const submitForm = () => {
  proxy.$refs.dictRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      const dictStore = useDictStore()
      if (form.value.dictId != undefined) {
        const res = await type.updateType(form.value)
        if (!res) return
        if (editingDictType.value) dictStore.removeDict(editingDictType.value)
        if (form.value.dictType) dictStore.removeDict(form.value.dictType)
        modal.msgSuccess('修改成功')
      } else {
        const res = await type.addType(form.value)
        if (!res) return
        if (form.value.dictType) dictStore.removeDict(form.value.dictType)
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
  const dictIds = row?.dictId ?? ids.value
  const affectedTypes = row?.dictType
    ? [row.dictType]
    : selectedRows.value.map((item) => item.dictType).filter(Boolean)
  const res = await type.delType(dictIds)
  if (!res) return
  const dictStore = useDictStore()
  affectedTypes.forEach((dt) => dictStore.removeDict(dt))
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

const exportLoading = ref(false)
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'system/dict/type/export',
      {
        ...queryParams.value,
      },
      `dict_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

const handleRefreshCache = async () => {
  const res = await type.refreshDictCache()
  if (!res) return
  modal.msgSuccess('刷新成功')
  useDictStore().cleanDict()
}

onBeforeUnmount(resetConfirm)
getList()
</script>
