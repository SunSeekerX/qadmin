<template>
  <div class="dialog-fill relative gap-2 min-w-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="状态"
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <template #headerRight>
        <span class="inline-flex items-center gap-1.5 text-[var(--el-text-color-secondary)]">
          <span>字典类型</span>
          <CopyText :value="dictType" class="font-mono font-medium text-[var(--el-text-color-primary)]" />
        </span>
      </template>

      <el-input
        v-model="queryParams.dictLabel"
        placeholder="字典标签"
        aria-label="字典标签"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:dict:add', 'system:dict:export'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button v-if="hasPermiOr(['system:dict:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:dict:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button v-if="hasPermiOr(['system:dict:edit'])" type="primary" plain icon="Edit" :disabled="single || loading" @click="handleUpdate()">修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:dict:remove'])" :title="`是否确认删除字典编码为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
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
      storage-key="system:dict_data"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="flex-1 min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        row-key="dictCode"
        :data="dataList"
        height="100%"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn width="90" label="字典编码" align="left" prop="dictCode">
          <template #default="{ row }">
            <CopyText :value="row.dictCode" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="字典标签" align="left" prop="dictLabel">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="dictLabel"
              label="字典标签"
              :text-class="row.listClass && row.listClass != 'default' ? tag({ type: row.listClass == 'primary' ? 'primary' : row.listClass }) : 'font-medium'"
              required
              :disabled="!canEditDict()"
              :save="(value) => saveDataField(row, { dictLabel: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="字典键值" align="left" prop="dictValue">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="dictValue"
              label="字典键值"
              mono
              required
              :disabled="!canEditDict()"
              :save="(value) => saveDataField(row, { dictValue: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="dictSort" label="字典排序" width="124">
          <template #default="{ row }">
            <InlineNumber
              :row="row"
              field="dictSort"
              label="字典排序"
              :min="0"
              :disabled="!canEditDict()"
              :save="(value) => saveDataField(row, { dictSort: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn width="88" label="状态" align="center" prop="status">
          <template #default="{ row }">
            <el-switch
              :model-value="String(row.status)"
              active-value="0"
              inactive-value="1"
              :disabled="!canEditDict()"
              :loading="!!statusSaving[row.dictCode]"
              aria-label="状态"
              @click.stop
              @change="(value) => handleStatusChange(row, value)"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="备注" align="left" prop="remark">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="remark"
              label="备注"
              :disabled="!canEditDict()"
              :save="(value) => saveDataField(row, { remark: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="left" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="155" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:dict:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:dict:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改字典数据对话框 -->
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
      <el-form ref="dataRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="字典类型">
            <el-input v-model="form.dictType" :disabled="true" />
          </el-form-item>
          <el-form-item label="数据标签" prop="dictLabel">
            <el-input v-model="form.dictLabel" placeholder="请输入数据标签" />
          </el-form-item>
          <el-form-item label="数据键值" prop="dictValue">
            <el-input v-model="form.dictValue" placeholder="请输入数据键值" />
          </el-form-item>
          <el-form-item label="样式属性" prop="cssClass">
            <el-input v-model="form.cssClass" placeholder="请输入样式属性" />
          </el-form-item>
          <el-form-item label="显示排序" prop="dictSort">
            <el-input-number v-model="form.dictSort" controls-position="right" :min="0" class="!w-full" />
          </el-form-item>
          <el-form-item label="回显样式" prop="listClass">
            <el-select v-model="form.listClass" filterable class="!w-full">
              <el-option
                v-for="item in listClassOptions"
                :key="item.value"
                :label="item.label + '(' + item.value + ')'"
                :value="item.value"
              />
            </el-select>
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

<script setup name="Data">
import { computed, getCurrentInstance, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as dictData from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import useDictStore from '@/admin/store/modules/dict.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditDict = () => hasPermiOr(['system:dict:edit'])
const statusSaving = reactive({})

const props = defineProps({
  dictType: { type: String, required: true },
})

const saveDataField = (row, patch) => queueEntitySave(`system:dict_data:${row.dictCode}`, async (assertContext) => {
  const res = await dictData.getData(row.dictCode)
  assertContext()
  if (!res?.data) return false
  const updated = await dictData.updateData({ ...res.data, ...patch })
  if (updated?.code === 200) useDictStore().removeDict(props.dictType)
  return updated
})

const handleStatusChange = async (row, nextStatus) => {
  if (!canEditDict() || statusSaving[row.dictCode]) return
  statusSaving[row.dictCode] = true
  try {
    const res = await saveDataField(row, { status: nextStatus })
    if (!res || (res.code !== undefined && res.code !== 200)) return
    row.status = nextStatus
    modal.msgSuccess('已保存')
  } finally {
    statusSaving[row.dictCode] = false
  }
}

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const timeColumnWidth = ref(220)
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = computed(() => [
  { label: '全部', value: '' },
  ...(sys_normal_disable.value.length
    ? sys_normal_disable.value.map((item) => ({ label: item.label, value: item.value, dot: item.value === '0' ? 'success' : 'danger' }))
    : [{ label: '正常', value: '0', dot: 'success' }, { label: '停用', value: '1', dot: 'danger' }]),
])

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除字典编码为"${row.dictCode}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const dataList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')

const listClassOptions = ref([
  { value: 'default', label: '默认' },
  { value: 'primary', label: '主要' },
  { value: 'success', label: '成功' },
  { value: 'info', label: '信息' },
  { value: 'warning', label: '警告' },
  { value: 'danger', label: '危险' },
])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:dict_data', 10),
    dictLabel: undefined,
    dictType: props.dictType,
    status: undefined,
  },
  rules: {
    dictLabel: [{ required: true, message: '数据标签不能为空', trigger: 'blur' }],
    dictValue: [{ required: true, message: '数据键值不能为空', trigger: 'blur' }],
    dictSort: [{ required: true, message: '数据顺序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const getList = async () => {
  loading.value = true
  const response = await dictData.listData(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  dataList.value = response.data.rows
  total.value = response.data.total
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    dictCode: undefined,
    dictLabel: undefined,
    dictValue: undefined,
    cssClass: undefined,
    listClass: 'default',
    dictSort: 0,
    status: '0',
    remark: undefined,
  }
  proxy.resetForm('dataRef')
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
  queryParams.value.dictLabel = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.dictCode)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '添加字典数据'
  form.value.dictType = queryParams.value.dictType
}

const handleUpdate = async (row) => {
  reset()
  const dictCode = row?.dictCode ?? ids.value[0]
  if (dictCode == null) return
  const response = await dictData.getData(dictCode)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改字典数据'
}

const submitForm = () => {
  proxy.$refs.dataRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.dictCode != undefined) {
        const res = await dictData.updateData(form.value)
        if (!res) return
        useDictStore().removeDict(queryParams.value.dictType)
        modal.msgSuccess('修改成功')
      } else {
        const res = await dictData.addData(form.value)
        if (!res) return
        useDictStore().removeDict(queryParams.value.dictType)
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
  const dictCodes = row?.dictCode ?? ids.value
  const res = await dictData.delData(dictCodes)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
  useDictStore().removeDict(queryParams.value.dictType)
}

const exportLoading = ref(false)
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'system/dict/data/export',
      {
        ...queryParams.value,
      },
      `dict_data_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

onBeforeUnmount(resetConfirm)
getList()
</script>
