<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="系统内置"
      :quick-options="configTypeQuickOptions"
      :quick-value="queryParams.configType ?? ''"
      :disabled="loading"
      @quick-change="onConfigTypeQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.configName"
        placeholder="参数名称"
        aria-label="参数名称"
        clearable
        class="!w-[180px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.configKey"
        placeholder="参数键名"
        aria-label="参数键名"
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
        <template v-if="hasPermiOr(['system:config:add', 'system:config:export', 'system:config:remove'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button v-if="hasPermiOr(['system:config:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:config:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
          <el-button v-if="hasPermiOr(['system:config:remove'])" type="danger" plain icon="Refresh" @click="handleRefreshCache">刷新缓存</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button v-if="hasPermiOr(['system:config:edit'])" type="primary" plain icon="Edit" :disabled="single || loading" @click="handleUpdate()">修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:config:remove'])" :title="`是否确认删除参数编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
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
      storage-key="system:config"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="configList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="configId"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn width="104" label="参数主键" align="left" prop="configId">
          <template #default="{ row }">
            <CopyText :value="row.configId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="参数名称" align="left" prop="configName">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="configName"
              label="参数名称"
              text-class="font-medium"
              required
              :disabled="!canEditConfig()"
              :save="(value) => saveConfigField(row, { configName: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="145" label="参数键名" align="left" prop="configKey">
          <template #default="{ row }">
            <CopyText :value="row.configKey" class="font-mono" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="180" label="参数键值" align="left" prop="configValue">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="configValue"
              label="参数键值"
              mono
              required
              :disabled="!canEditConfig()"
              :save="(value) => saveConfigField(row, { configValue: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn width="88" label="系统内置" align="center" prop="configType">
          <template #default="scope">
            <AdminStatusDot
              :type="scope.row.configType === 'Y' ? 'primary' : 'info'"
              :label="dictLabel(sys_yes_no, scope.row.configType, scope.row.configType === 'Y' ? '是' : '否')"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="175" label="备注" align="left" prop="remark">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="remark"
              label="备注"
              :disabled="!canEditConfig()"
              :save="(value) => saveConfigField(row, { remark: value })"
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
              <button v-if="hasPermiOr(['system:config:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:config:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改参数配置对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(740px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="configRef" v-config-diff="formDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="参数名称" prop="configName">
            <el-input v-model="form.configName" placeholder="请输入参数名称" />
          </el-form-item>
          <el-form-item label="参数键名" prop="configKey">
            <el-input v-model="form.configKey" placeholder="请输入参数键名" />
          </el-form-item>
          <el-form-item label="参数键值" prop="configValue" class="admin-form-span-2" data-config-key="configValue">
            <el-input v-model="form.configValue" placeholder="请输入参数键值" />
          </el-form-item>
          <el-form-item label="系统内置" prop="configType" class="admin-form-span-2" data-config-key="configType">
            <el-switch v-model="form.configType" active-value="Y" inactive-value="N" active-text="是" inactive-text="否" />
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

<script setup name="Config">
import { computed, getCurrentInstance, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as config from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditConfig = () => hasPermiOr(['system:config:edit'])

const saveConfigField = (row, patch) => queueEntitySave(`system:config:${row.configId}`, async (assertContext) => {
  const res = await config.getConfig(row.configId)
  assertContext()
  if (!res?.data) return false
  return config.updateConfig({ ...res.data, ...patch })
})

const { proxy } = getCurrentInstance()
const { sys_yes_no } = proxy.useDict('sys_yes_no')
const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const dictLabel = (options, value, fallback) => options?.find((item) => String(item.value) === String(value))?.label ?? fallback
const configTypeQuickOptions = computed(() => [
  { label: '全部', value: '' },
  ...(sys_yes_no.value.length
    ? sys_yes_no.value.map((item) => ({ label: item.label, value: item.value, dot: item.value === 'Y' ? 'primary' : 'info' }))
    : [{ label: '是', value: 'Y', dot: 'primary' }, { label: '否', value: 'N', dot: 'info' }]),
])

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除参数编号为"${row.configId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const configList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:config', 10),
    configName: undefined,
    configKey: undefined,
    configType: undefined,
  },
  rules: {
    configName: [{ required: true, message: '参数名称不能为空', trigger: 'blur' }],
    configKey: [{ required: true, message: '参数键名不能为空', trigger: 'blur' }],
    configValue: [{ required: true, message: '参数键值不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const defaultConfigForm = () => ({
  configId: undefined,
  configName: undefined,
  configKey: undefined,
  configValue: undefined,
  configType: 'Y',
  remark: undefined,
})
const formDiff = useConfigDiff(form, defaultConfigForm(), {
  ignore: ['id', 'configId', 'configName', 'configKey', 'remark'],
  enabled: open,
})

const getList = async () => {
  loading.value = true
  const response = await config.listConfig(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  resetConfirm()
  configList.value = response.data.rows
  total.value = response.data.total
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    configId: undefined,
    configName: undefined,
    configKey: undefined,
    configValue: undefined,
    configType: 'Y',
    remark: undefined,
  }
  proxy.resetForm('configRef')
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onConfigTypeQuickChange = (value) => {
  queryParams.value.configType = value || undefined
  handleQuery()
}

const resetQuery = () => {
  dateRange.value = []
  queryParams.value.configName = undefined
  queryParams.value.configKey = undefined
  queryParams.value.configType = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.configId)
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
  title.value = '添加参数'
}

const handleUpdate = async (row) => {
  reset()
  const configId = row?.configId ?? ids.value[0]
  if (configId == null) return
  const response = await config.getConfig(configId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改参数'
}

const submitForm = () => {
  proxy.$refs.configRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.configId != undefined) {
        const res = await config.updateConfig(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await config.addConfig(form.value)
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
  const configIds = row?.configId ?? ids.value
  const res = await config.delConfig(configIds)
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
      'system/config/export',
      {
        ...queryParams.value,
      },
      `config_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

const handleRefreshCache = async () => {
  const res = await config.refreshConfigCache()
  if (!res) return
  modal.msgSuccess('刷新缓存成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
